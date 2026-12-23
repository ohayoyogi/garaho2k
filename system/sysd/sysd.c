/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "operations.h"

#include "wifi.h"
#include "client.h"

#define MAX_CLIENTS 16

enum lock { CALL, BATTERY, FEEDBACK, SMS, RECORD, LOCK_COUNT };
static const char *const lock_names[] = { "bananui-call", "bananui-low-battery", "feedbackd-vibra", "bananui-sms", "bananui-record" };
static bool kernel_held[LOCK_COUNT];
static volatile sig_atomic_t stopping;
const char *root = "";
gid_t ui_gid;

struct client {
	int fd;
	bool held[LOCK_COUNT];
	int64_t feedback_until, sms_until;
	struct wifi wifi;
	bool dhcp_waiting;
};

static struct client clients[MAX_CLIENTS];
static char wifi_dir[sizeof(((struct sockaddr_un *)0)->sun_path)];
static int64_t dhcp_at[2];
static bool dhcp_ok;

static int64_t now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void stop(int signo)
{
	(void)signo;
	stopping = 1;
}

static bool sync_lock(enum lock lock)
{
	bool held = false;
	for (size_t i = 0; i < MAX_CLIENTS; i++)
		held |= clients[i].held[lock];
	if (held == kernel_held[lock]) return true;
	if (!wake_write(lock_names[lock], held)) {
		fprintf(stderr, "Cannot %s wake lock %s: %s\n",
		        held ? "acquire" : "release", lock_names[lock], strerror(errno));
		return false;
	}
	kernel_held[lock] = held;
	return true;
}

static void close_client(struct client *c)
{
	close(c->fd);
	c->fd = -1;
	if (!wifi_mutating(&c->wifi)) wifi_clear(&c->wifi);
	c->feedback_until = c->sms_until = 0;
	c->dhcp_waiting = false;
	for (enum lock lock = CALL; lock < LOCK_COUNT; lock++) {
		c->held[lock] = false;
		sync_lock(lock);
	}
}

static void reply(struct client *c, const char *message)
{
	size_t size = strlen(message);
	/* A client that stops reading cannot hold up any other client. */
	if (send(c->fd, message, size, MSG_NOSIGNAL) != (ssize_t)size)
		close_client(c);
}

static bool apn_valid(const char *value)
{
	return strlen(value) <= 100 && strspn(value,
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-") == strlen(value);
}

static const char *set_lock(struct client *c, enum lock lock, bool hold)
{
	bool old = c->held[lock];
	c->held[lock] = hold;
	if (sync_lock(lock)) return "ok";
	c->held[lock] = old;
	return "error wakelock";
}

static const char *set_sms(struct client *c, bool hold)
{
	if (hold) {
		/* Refresh the kernel timeout even while another client holds the lock. */
		if (!wake_write("bananui-sms 30000000000", true)) return "error wakelock";
		kernel_held[SMS] = c->held[SMS] = true;
		c->sms_until = now_ms() + 30000;
		return "ok";
	}
	const char *result = set_lock(c, SMS, false);
	if (!strcmp(result, "ok")) c->sms_until = 0;
	return result;
}

static const char *set_feedback(struct client *c, const char *value)
{
	if (!*value || value[strspn(value, "0123456789")]) return "error invalid";
	long ms = strtol(value, NULL, 10);
	if (ms < 1 || ms > 60000) return "error invalid";
	bool already_held = c->held[FEEDBACK];
	c->held[FEEDBACK] = true;
	if (!sync_lock(FEEDBACK)) {
		c->held[FEEDBACK] = already_held;
		return "error wakelock";
	}
	int64_t until = now_ms() + ms;
	if (until > c->feedback_until) c->feedback_until = until;
	return "ok";
}

static void dhcp_complete(const char *result)
{
	for (size_t i = 0; i < MAX_CLIENTS; i++) {
		struct client *c = &clients[i];
		if (!c->dhcp_waiting) continue;
		c->dhcp_waiting = false;
		reply(c, result);
	}
}

static void dhcp_tick(int64_t now)
{
	for (size_t i = 0; i < 2; i++) {
		if (!dhcp_at[i] || now < dhcp_at[i]) continue;
		dhcp_at[i] = 0;
		dhcp_ok |= dhcp_renew();
	}
	if (!dhcp_at[0] && !dhcp_at[1])
		dhcp_complete(dhcp_ok ? "ok" : "error dhcp-renew");
}

static const char *dispatch(struct client *c, const char *request, char *message)
{
	if (!strcmp(request, "wakelock call on")) return set_lock(c, CALL, true);
	if (!strcmp(request, "wakelock call off")) return set_lock(c, CALL, false);
	if (!strcmp(request, "wakelock record on")) return set_lock(c, RECORD, true);
	if (!strcmp(request, "wakelock record off")) return set_lock(c, RECORD, false);
	if (!strcmp(request, "wakelock low-battery on")) return set_lock(c, BATTERY, true);
	if (!strcmp(request, "wakelock low-battery off")) return set_lock(c, BATTERY, false);
	if (!strcmp(request, "wakelock sms on")) return set_sms(c, true);
	if (!strcmp(request, "wakelock sms off")) return set_sms(c, false);
	if (!strncmp(request, "wakelock feedback ", 18)) return set_feedback(c, request + 18);
	if (!strcmp(request, "touchpad 0")) return touchpad_set(false);
	if (!strcmp(request, "touchpad 1")) return touchpad_set(true);
	if (!strcmp(request, "led-grant")) return led_grant() ? "ok" : "error led-grant";
	if (!strncmp(request, "wifi-", 5)) {
		char path[sizeof c->wifi.path];
		int n = snprintf(path, sizeof path, "%s/%td", wifi_dir, c - clients);
		if (n < 0 || (size_t)n >= sizeof path) return "error wifi-unavailable";
		bool busy = false;
		for (size_t i = 0; i < MAX_CLIENTS; i++)
			busy |= wifi_mutating(&clients[i].wifi);
		return wifi_request(&c->wifi, request, path, busy, now_ms(), message);
	}
	if (!strncmp(request, "apn ", 4)) {
		if (!apn_valid(request + 4)) return "error invalid";
		return apn_set(request + 4) ? "ok" : "error apn-save";
	}
	if (!strcmp(request, "airplane 0")) {
		bool applied = airplane_set(false);
		if (!dhcp_at[1]) {
			int64_t now = now_ms();
			dhcp_ok = false;
			dhcp_at[0] = now + 10000;
			dhcp_at[1] = now + 30000;
		}
		if (!applied) return "error rfkill";
		/* Reply after the renewals, so their failure can reach the caller too. */
		c->dhcp_waiting = true;
		return NULL;
	}
	if (!strcmp(request, "airplane 1")) {
		dhcp_at[0] = dhcp_at[1] = 0;
		dhcp_complete("error cancelled");
		return airplane_set(true) ? "ok" : "error rfkill";
	}
	return "error invalid";
}

static void read_client(struct client *c)
{
	char data[SYSD_REQUEST_MAX + 1], message[SYSD_REPLY_MAX + 1];
	ssize_t n = recv(c->fd, data, SYSD_REQUEST_MAX, MSG_TRUNC);
	if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
	if (n <= 0) {
		if (n == 0) reply(c, "error invalid");
		if (c->fd >= 0) close_client(c);
		return;
	}
	if (n > SYSD_REQUEST_MAX) {
		explicit_bzero(data, sizeof data);
		reply(c, "error too-long");
		return;
	}
	for (ssize_t i = 0; i < n; i++) {
		if ((unsigned char)data[i] < ' ' || (unsigned char)data[i] > '~') {
			explicit_bzero(data, sizeof data);
			reply(c, "error invalid");
			return;
		}
	}
	data[n] = '\0';
	const char *response = dispatch(c, data, message);
	explicit_bzero(data, sizeof data);
	if (response) reply(c, response);
}

static void accept_client(int listener, uid_t uid)
{
	int fd = accept4(listener, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
	if (fd < 0) return;
	struct ucred cred;
	socklen_t size = sizeof cred;
	const char *error = "error denied";
	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &size) == 0 &&
	    (cred.uid == 0 || cred.uid == uid)) {
		error = "error busy";
		for (size_t i = 0; i < MAX_CLIENTS; i++) {
			if (clients[i].fd >= 0 || clients[i].wifi.fd >= 0) continue;
			clients[i].fd = fd;
			return;
		}
	}
	send(fd, error, strlen(error), MSG_NOSIGNAL);
	close(fd);
}

static void loop(int listener, uid_t uid)
{
	while (!stopping) {
		struct pollfd fds[1 + 2 * MAX_CLIENTS] = { { .fd = listener, .events = POLLIN } };
		int64_t now = now_ms(), deadline = now + 1000;
		if (dhcp_at[0] && dhcp_at[0] < deadline) deadline = dhcp_at[0];
		if (dhcp_at[1] && dhcp_at[1] < deadline) deadline = dhcp_at[1];
		for (size_t i = 0; i < MAX_CLIENTS; i++) {
			struct client *c = &clients[i];
			bool waiting = c->wifi.fd >= 0 || c->dhcp_waiting;
			fds[1 + 2*i] = (struct pollfd){ .fd = c->fd, .events = waiting ? 0 : POLLIN };
			fds[2 + 2*i] = (struct pollfd){ .fd = c->wifi.fd, .events = POLLIN };
			if (c->wifi.deadline && c->wifi.deadline < deadline) deadline = c->wifi.deadline;
			if (c->feedback_until && c->feedback_until < deadline) deadline = c->feedback_until;
			if (c->sms_until && c->sms_until < deadline) deadline = c->sms_until;
		}
		if (poll(fds, 1 + 2 * MAX_CLIENTS, deadline > now ? deadline - now : 0) < 0) {
			if (errno == EINTR) continue;
			perror("poll");
			break;
		}
		now = now_ms();
		for (size_t i = 0; i < MAX_CLIENTS; i++) {
			struct client *c = &clients[i];
			if (c->fd < 0 && c->wifi.fd < 0) continue;
			short events = fds[1 + 2*i].revents;
			if (events & (POLLHUP | POLLERR | POLLNVAL)) {
				close_client(c);
				if (c->wifi.fd < 0) continue;
			}
			if (c->feedback_until && now >= c->feedback_until) {
				c->feedback_until = 0;
				c->held[FEEDBACK] = false;
				sync_lock(FEEDBACK);
			}
			if (c->sms_until && now >= c->sms_until) {
				c->sms_until = 0;
				c->held[SMS] = false;
				sync_lock(SMS);
			}
			char message[SYSD_REPLY_MAX + 1];
			const char *response = NULL;
			if (c->wifi.deadline && now >= c->wifi.deadline)
				response = wifi_expire(&c->wifi, now);
			else if (fds[2 + 2*i].revents)
				response = wifi_read(&c->wifi, now, message);
			if (response) {
				if (c->fd >= 0) reply(c, response);
				else wifi_clear(&c->wifi);
			}
			if (c->fd >= 0 && (events & POLLIN)) read_client(c);
		}
		dhcp_tick(now);
		if (fds[0].revents & POLLIN) accept_client(listener, uid);
	}
}

static int socket_lock(const char *path)
{
	char name[sizeof(((struct sockaddr_un *)0)->sun_path) + sizeof ".lock"];
	snprintf(name, sizeof name, "%s.lock", path);
	int fd = open(name, O_CREAT | O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW, 0600);
	struct stat st;
	if (fd >= 0 && (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || flock(fd, LOCK_EX | LOCK_NB) < 0)) {
		close(fd);
		fd = -1;
	}
	return fd;
}

static bool prepare_socket(int fd, struct sockaddr_un *addr)
{
	struct stat st;
	if (lstat(addr->sun_path, &st) == 0) {
		if (!S_ISSOCK(st.st_mode) || unlink(addr->sun_path) < 0) return false;
	} else if (errno != ENOENT) return false;
	if (bind(fd, (struct sockaddr *)addr, sizeof *addr) < 0) return false;
	if (chown(addr->sun_path, geteuid(), ui_gid) == 0 && chmod(addr->sun_path, 0660) == 0 &&
	    listen(fd, MAX_CLIENTS) == 0) return true;
	unlink(addr->sun_path);
	return false;
}

int main(int argc, char **argv)
{
	const char *socket_path = CONTROL_SOCKET;
	uid_t uid = (uid_t)-1;
	for (int i = 1; i + 1 < argc; i += 2) {
		if (!strcmp(argv[i], "--uid")) {
			const char *value = argv[i + 1];
			unsigned long n = strtoul(value, NULL, 10);
			if (!*value || value[strspn(value, "0123456789")] || n >= (uid_t)-1) {
				uid = (uid_t)-1;
				break;
			}
			uid = n;
		} else if (!strcmp(argv[i], "--socket") && argv[i + 1][0] == '/') {
			socket_path = argv[i + 1];
		} else if (!strcmp(argv[i], "--root") && argv[i + 1][0] == '/'
		           && argv[i + 1][1]) {
			root = argv[i + 1];
		} else {
			uid = (uid_t)-1;
			break;
		}
	}
	if (!(argc % 2) || uid == (uid_t)-1) {
		fprintf(stderr, "Usage: %s --uid UID [--socket PATH] [--root DIR]\n", argv[0]);
		return 2;
	}
	if (*root) ui_gid = getegid();
	else {
		struct passwd *user = getpwuid(uid);
		if (geteuid() != 0 || !user) {
			fprintf(stderr, "A root daemon and a local UI user are required\n");
			return 1;
		}
		ui_gid = user->pw_gid;
	}

	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	if (!rooted_path(addr.sun_path, sizeof addr.sun_path, socket_path)) {
		perror("control socket path");
		return 1;
	}
	int lock_fd = socket_lock(addr.sun_path);
	if (lock_fd < 0) {
		perror("control socket lock");
		return 1;
	}
	/* The supplicant must be able to reply without exposing its datagrams to the UI. */
	if (!rooted_path(wifi_dir, sizeof wifi_dir, "/run/bananui-wifi.XXXXXX") || !mkdtemp(wifi_dir)) {
		perror("supplicant client directory");
		close(lock_fd);
		return 1;
	}
	struct sigaction sa = { .sa_handler = stop };
	sigemptyset(&sa.sa_mask);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	umask(0077);
	int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	bool ready = listener >= 0 && prepare_socket(listener, &addr);
	if (ready) {
		for (size_t i = 0; i < MAX_CLIENTS; i++)
			clients[i] = (struct client){ .fd = -1, .wifi.fd = -1 };
		for (enum lock i = CALL; i < LOCK_COUNT; i++)
			wake_write(lock_names[i], false);
		loop(listener, uid);
		for (size_t i = 0; i < MAX_CLIENTS; i++)
			wifi_clear(&clients[i].wifi);
		for (enum lock i = CALL; i < LOCK_COUNT; i++)
			wake_write(lock_names[i], false);
		unlink(addr.sun_path);
	} else perror("control socket");
	if (listener >= 0) close(listener);
	rmdir(wifi_dir);
	close(lock_fd);
	return ready ? 0 : 1;
}
