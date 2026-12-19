// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * kyf31-usbtelnet: the initramfs's root shell over telnet, for the USB host only.
 *
 *   kyf31-usbtelnet IFACE ADDRESS PORT PEER PROGRAM [ARGS...]
 *
 * busybox telnetd -b ADDRESS is not limited to USB: Linux accepts packets for any of its
 * addresses on every interface, so a process on the phone itself (once lo is up) or a
 * machine on the same Wi-Fi can reach it and gets a root shell without a password. This
 * runs PROGRAM (telnetd -i) with the connection as its stdin, stdout and stderr, if both
 * hold:
 *   - it came in on IFACE (SO_BINDTODEVICE): keeps the Wi-Fi side out
 *   - it is from PEER: keeps the phone's own processes out. The kernel counts a connection
 *     to IFACE's own address as IFACE's, but they cannot use PEER as their address.
 * Stays in the foreground.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int die(const char *what)
{
	fprintf(stderr, "kyf31-usbtelnet: %s: %s\n", what, strerror(errno));
	return 1;
}

int main(int argc, char **argv)
{
	struct sockaddr_in local = { .sin_family = AF_INET };
	struct in_addr allowed;
	int one = 1, s;

	if (argc < 6 || inet_pton(AF_INET, argv[2], &local.sin_addr) != 1 ||
	    inet_pton(AF_INET, argv[4], &allowed) != 1 || atoi(argv[3]) <= 0 ||
	    atoi(argv[3]) > 65535 || strlen(argv[1]) >= IFNAMSIZ) {
		fprintf(stderr, "usage: kyf31-usbtelnet IFACE ADDRESS PORT PEER PROGRAM [ARGS...]\n");
		return 2;
	}
	local.sin_port = htons(atoi(argv[3]));
	signal(SIGCHLD, SIG_IGN);	/* no zombies */

	s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0)
		return die("socket");
	/* Without the interface there is no listener at all: never fall back to every one. */
	if (setsockopt(s, SOL_SOCKET, SO_BINDTODEVICE, argv[1], strlen(argv[1]) + 1))
		return die(argv[1]);
	if (setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) ||
	    bind(s, (struct sockaddr *)&local, sizeof(local)) || listen(s, 4))
		return die("listen");

	for (;;) {
		struct sockaddr_in peer;
		socklen_t len = sizeof(peer);
		int c = accept4(s, (struct sockaddr *)&peer, &len, SOCK_CLOEXEC);
		pid_t pid;

		if (c < 0) {
			if (errno != EINTR && errno != ECONNABORTED)
				sleep(1);
			continue;
		}
		pid = peer.sin_addr.s_addr == allowed.s_addr ? fork() : -1;
		if (pid == 0) {
			signal(SIGCHLD, SIG_DFL);
			setsid();
			if (dup2(c, 0) < 0 || dup2(c, 1) < 0 || dup2(c, 2) < 0)
				_exit(126);
			execvp(argv[5], argv + 5);
			_exit(127);
		}
		close(c);
	}
}
