/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "../../../system/sysd/client.h"
#include "sysd_client.h"

static int listen_control(const char *path)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	g_assert_cmpuint(g_strlcpy(addr.sun_path, path, sizeof addr.sun_path), <, sizeof addr.sun_path);
	int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	g_assert_cmpint(fd, >=, 0);
	int bound = bind(fd, (struct sockaddr *)&addr, sizeof addr);
	if (bound < 0 && (errno == EPERM || errno == EACCES)) {
		close(fd);
		g_test_skip("Unix socket bind is denied");
		return -1;
	}
	g_assert_cmpint(bound, ==, 0);
	g_assert_cmpint(listen(fd, 8), ==, 0);
	return fd;
}

static int next_client(int listener)
{
	gint64 deadline = g_get_monotonic_time() + 3 * G_USEC_PER_SEC;
	do {
		int fd = accept(listener, NULL, NULL);
		if (fd >= 0) return fd;
		g_assert_cmpint(errno, ==, EAGAIN);
		g_main_context_iteration(NULL, FALSE);
		g_usleep(1000);
	} while (g_get_monotonic_time() < deadline);
	g_error("No sysd client connected");
}

static void expect_request(int fd, const char *command)
{
	char request[SYSD_REQUEST_MAX];
	gint64 deadline = g_get_monotonic_time() + 3 * G_USEC_PER_SEC;
	do {
		ssize_t n = recv(fd, request, sizeof request, MSG_DONTWAIT | MSG_TRUNC);
		if (n >= 0) {
			g_assert_cmpint(n, <=, sizeof request);
			g_assert_cmpmem(request, n, command, strlen(command));
			return;
		}
		g_assert_cmpint(errno, ==, EAGAIN);
		g_main_context_iteration(NULL, FALSE);
		g_usleep(1000);
	} while (g_get_monotonic_time() < deadline);
	g_error("Missing request: %s", command);
}

static void answer(int fd, const char *reply)
{
	g_assert_cmpint(send(fd, reply, strlen(reply), MSG_NOSIGNAL), ==, (ssize_t)strlen(reply));
}

static void expect_locks(int fd)
{
	expect_request(fd, "wakelock call on");
	answer(fd, "ok");
	expect_request(fd, "wakelock low-battery on");
	answer(fd, "ok");
	expect_request(fd, "wakelock record on");
	answer(fd, "ok");
}

static void reconnect(void)
{
	g_autofree char *dir = g_dir_make_tmp("sysd-client-XXXXXX", NULL);
	g_assert_nonnull(dir);
	g_autofree char *path = g_build_filename(dir, "control", NULL);
	int listener = listen_control(path);
	if (listener < 0) { g_rmdir(dir); return; }
	g_setenv("BANANUI_SYS_DIR", dir, TRUE);

	bsh_sysd_hold(BSH_SYSD_CALL, TRUE);
	bsh_sysd_hold(BSH_SYSD_LOW_BATTERY, TRUE);
	bsh_sysd_hold(BSH_SYSD_RECORD, TRUE);
	int peer = next_client(listener);
	expect_locks(peer);
	close(listener);
	g_unlink(path);
	close(peer);
	g_test_expect_message(NULL, G_LOG_LEVEL_WARNING, "*sysd wake lock:*");
	while (g_main_context_iteration(NULL, FALSE)) {}
	g_test_assert_expected_messages();

	listener = listen_control(path);
	g_assert_cmpint(listener, >=, 0);
	peer = next_client(listener);
	expect_locks(peer);
	while (!bsh_sysd_held(BSH_SYSD_RECORD)) g_main_context_iteration(NULL, TRUE);
	bsh_sysd_hold(BSH_SYSD_RECORD, FALSE);
	expect_request(peer, "wakelock record off");
	answer(peer, "ok");
	bsh_sysd_hold(BSH_SYSD_CALL, FALSE);
	expect_request(peer, "wakelock call off");
	answer(peer, "ok");
	bsh_sysd_hold(BSH_SYSD_LOW_BATTERY, FALSE);
	/* The last release closes the socket at once, with the reply to "call off"
	 * still unread; Linux then reports ECONNRESET instead of end of file. */
	char byte;
	ssize_t n = recv(peer, &byte, 1, MSG_DONTWAIT);
	if (n < 0)
		g_assert_cmpint(errno, ==, ECONNRESET);
	else
		g_assert_cmpint(n, ==, 0);
	close(peer);
	close(listener);
	g_unsetenv("BANANUI_SYS_DIR");
	g_unlink(path);
	g_rmdir(dir);
}

static void async_done(GObject *source, GAsyncResult *result, gpointer data)
{
	char **reply = data;
	*reply = bsh_sysd_finish(result, NULL);
	g_assert_nonnull(*reply);
}

static gboolean tick(gpointer data)
{
	*(gboolean *)data = TRUE;
	return G_SOURCE_REMOVE;
}

static void async_wifi(void)
{
	g_autofree char *dir = g_dir_make_tmp("sysd-client-XXXXXX", NULL);
	g_assert_nonnull(dir);
	g_autofree char *path = g_build_filename(dir, "control", NULL);
	int listener = listen_control(path);
	if (listener < 0) { g_rmdir(dir); return; }
	g_setenv("BANANUI_SYS_DIR", dir, TRUE);
	g_autofree char *reply = NULL;
	bsh_sysd_request("wifi-status", 1250, NULL, async_done, &reply);

	int peer = next_client(listener);
	expect_request(peer, "wifi-status");
	gboolean ticked = FALSE;
	g_idle_add(tick, &ticked);
	while (!ticked)
		g_main_context_iteration(NULL, TRUE);
	g_assert_null(reply);
	answer(peer, "ok wpa_state=COMPLETED rssi=-63");
	while (!reply)
		g_main_context_iteration(NULL, TRUE);
	g_assert_cmpstr(reply, ==, "ok wpa_state=COMPLETED rssi=-63");
	close(peer);
	close(listener);
	g_unsetenv("BANANUI_SYS_DIR");
	g_unlink(path);
	g_rmdir(dir);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/sysd/reconnect-locks", reconnect);
	g_test_add_func("/sysd/async-wifi", async_wifi);
	return g_test_run();
}
