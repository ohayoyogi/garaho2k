/* SPDX-License-Identifier: MIT */
#pragma once

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define SYSD_REQUEST_MAX 256
#define SYSD_REPLY_MAX 128
#define SYSD_SHORT_TIMEOUT 120

/* A full local queue is a failed attempt. Waiting inside connect would block the UI. */
static inline int sysd_connect(void)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	const char *dir = getenv("BANANUI_SYS_DIR");
	if (!dir || !*dir) dir = "/run/bananui-sys";
	int n = snprintf(addr.sun_path, sizeof addr.sun_path, "%s/control", dir);
	if (n < 0 || (size_t)n >= sizeof addr.sun_path) {
		errno = ENAMETOOLONG;
		return -1;
	}
	int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd >= 0 && connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
		int saved = errno;
		close(fd);
		errno = saved;
		return -1;
	}
	return fd;
}

static inline int sysd_send(int fd, const char *request)
{
	size_t len = strlen(request);
	if (len > SYSD_REQUEST_MAX) {
		errno = EMSGSIZE;
		return -1;
	}
	ssize_t n = send(fd, request, len, MSG_NOSIGNAL);
	if (n == (ssize_t)len) return 0;
	if (n >= 0) errno = EIO;
	return -1;
}

static inline int sysd_recv(int fd, char reply[SYSD_REPLY_MAX + 1])
{
	ssize_t n = recv(fd, reply, SYSD_REPLY_MAX, MSG_TRUNC);
	if (n < 0) return -1;
	if (n == 0) {
		errno = ECONNRESET;
		return -1;
	}
	if (n > SYSD_REPLY_MAX || memchr(reply, '\0', n)) {
		errno = EPROTO;
		return -1;
	}
	reply[n] = '\0';
	return 0;
}

static inline int sysd_wait_reply(int fd, char reply[SYSD_REPLY_MAX + 1], int timeout_ms)
{
	struct pollfd p = { .fd = fd, .events = POLLIN };
	int n = poll(&p, 1, timeout_ms);
	if (n <= 0) {
		if (n == 0) errno = ETIMEDOUT;
		return -1;
	}
	return sysd_recv(fd, reply);
}

static inline int sysd_exchange(int fd, const char *request, char reply[SYSD_REPLY_MAX + 1],
	int timeout_ms)
{
	if (sysd_send(fd, request) < 0) return -1;
	return sysd_wait_reply(fd, reply, timeout_ms);
}
