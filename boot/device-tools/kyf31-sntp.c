/* SPDX-License-Identifier: MIT */
/* Minimal SNTP client for the KYF31 initramfs (busybox there has no ntpd).
 *   kyf31-sntp [-n] [server...]   default servers: ntp.nict.jp pool.ntp.org
 * Queries each server once (3 s timeout) and steps the clock to the first answer.
 * -n: only print the offset. Exit 0 on success. */
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define NTP_UNIX_DELTA 2208988800u

static double now(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return tv.tv_sec + tv.tv_usec / 1e6;
}

static double ntp_ts(const unsigned char *p)
{
	uint32_t s = (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
	uint32_t f = (uint32_t)p[4] << 24 | p[5] << 16 | p[6] << 8 | p[7];
	return (double)(s - NTP_UNIX_DELTA) + f / 4294967296.0;
}

static int query(const char *host, int dry)
{
	struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM }, *ai;
	unsigned char pkt[48];
	struct timeval to = { 3, 0 };
	double t1, t4, t2, t3, off;
	int fd, n;

	if (getaddrinfo(host, "123", &hints, &ai)) {
		fprintf(stderr, "%s: lookup failed\n", host);
		return -1;
	}
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
	memset(pkt, 0, sizeof(pkt));
	pkt[0] = 0x23; /* LI 0, version 4, mode 3 (client) */
	t1 = now();
	if (sendto(fd, pkt, sizeof(pkt), 0, ai->ai_addr, ai->ai_addrlen) != sizeof(pkt)) {
		freeaddrinfo(ai);
		close(fd);
		return -1;
	}
	freeaddrinfo(ai);
	n = recv(fd, pkt, sizeof(pkt), 0);
	t4 = now();
	close(fd);
	if (n < 48 || (pkt[0] & 7) != 4 || pkt[1] == 0 || pkt[1] > 15) {
		fprintf(stderr, "%s: no valid reply\n", host);
		return -1;
	}
	t2 = ntp_ts(pkt + 32);
	t3 = ntp_ts(pkt + 40);
	off = ((t2 - t1) + (t3 - t4)) / 2;
	printf("%s: stratum %d offset %+.3f s delay %.3f s\n", host, pkt[1], off,
	       (t4 - t1) - (t3 - t2));
	if (!dry) {
		double t = now() + off;
		struct timeval tv = { (time_t)t, (suseconds_t)((t - (time_t)t) * 1e6) };
		if (settimeofday(&tv, NULL)) {
			perror("settimeofday");
			return -1;
		}
	}
	return 0;
}

int main(int argc, char **argv)
{
	static const char *def[] = { "ntp.nict.jp", "pool.ntp.org", NULL };
	int dry = 0, i;

	if (argc > 1 && !strcmp(argv[1], "-n")) {
		dry = 1;
		argc--, argv++;
	}
	if (argc > 1) {
		for (i = 1; i < argc; i++)
			if (!query(argv[i], dry))
				return 0;
	} else {
		for (i = 0; def[i]; i++)
			if (!query(def[i], dry))
				return 0;
	}
	return 1;
}
