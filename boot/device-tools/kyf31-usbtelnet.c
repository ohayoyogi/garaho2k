// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * kyf31-usbtelnet: the initramfs's root shell over telnet, for the USB host only.
 *
 *   kyf31-usbtelnet IFACE ADDRESS PORT PEER PROGRAM [ARGS...]
 *
 * BusyBox telnetd -b ADDRESS alone also answers local and Wi-Fi clients.
 * Bind to IFACE and check the actual receive device with a classic socket
 * filter before listening. For a local route Linux can match SO_BINDTODEVICE
 * against the interface owning ADDRESS even though the SYN arrived over lo.
 * SKF_AD_IFINDEX reads skb->dev, so even a local client with PEER's address
 * cannot get through. Fail closed if the filter cannot be installed.
 *
 * Stay in the foreground. Only for PEER, run PROGRAM (telnetd -i) with the
 * connection as stdin, stdout and stderr. The USB host is trusted.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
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

static int filter_device(int s, const char *name)
{
	unsigned int index = if_nametoindex(name);
	struct sock_filter code[] = {
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, SKF_AD_OFF + SKF_AD_IFINDEX),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, index, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, ~0U),
		BPF_STMT(BPF_RET | BPF_K, 0),
	};
	struct sock_fprog filter = {
		.len = sizeof(code) / sizeof(code[0]),
		.filter = code,
	};

	if (!index)
		return -1;
	return setsockopt(s, SOL_SOCKET, SO_ATTACH_FILTER, &filter, sizeof(filter));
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
	if (filter_device(s, argv[1]))
		return die("receive device filter");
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
