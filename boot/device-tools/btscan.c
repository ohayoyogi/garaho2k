/* SPDX-License-Identifier: MIT */
/* btscan: bring hci0 up, print its address and run an 8 s inquiry (no BlueZ needed). */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#define BTPROTO_HCI	1
#define HCIDEVUP	_IOW('H', 201, int)
#define HCIGETDEVINFO	_IOR('H', 211, int)
#define HCIINQUIRY	_IOR('H', 240, int)

struct hci_dev_info {
	uint16_t dev_id;
	char name[8];
	uint8_t bdaddr[6];
	uint32_t flags;
	uint8_t type;
	uint8_t features[8];
	uint32_t pkt_type, link_policy, link_mode;
	uint16_t acl_mtu, acl_pkts, sco_mtu, sco_pkts;
	uint32_t stat[10];
} __attribute__((packed));

struct inquiry_info {
	uint8_t bdaddr[6];
	uint8_t pscan_rep_mode, pscan_period_mode, pscan_mode;
	uint8_t dev_class[3];
	uint16_t clock_offset;
} __attribute__((packed));

struct hci_inquiry_req {
	uint16_t dev_id;
	uint16_t flags;
	uint8_t lap[3];
	uint8_t length;
	uint8_t num_rsp;
};

int main(void)
{
	int s = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
	struct hci_dev_info di = { .dev_id = 0 };
	struct { struct hci_inquiry_req r; struct inquiry_info i[32]; } q;
	int i;

	if (s < 0) { perror("socket"); return 1; }
	if (ioctl(s, HCIDEVUP, 0) < 0 && errno != EALREADY) { perror("HCIDEVUP"); return 1; }
	if (ioctl(s, HCIGETDEVINFO, &di) < 0) { perror("HCIGETDEVINFO"); return 1; }
	printf("%s address %02x:%02x:%02x:%02x:%02x:%02x\n", di.name,
	       di.bdaddr[5], di.bdaddr[4], di.bdaddr[3], di.bdaddr[2], di.bdaddr[1], di.bdaddr[0]);

	memset(&q, 0, sizeof(q));
	q.r.dev_id = 0;
	q.r.flags = 1;				/* flush the cache */
	q.r.lap[0] = 0x33; q.r.lap[1] = 0x8b; q.r.lap[2] = 0x9e;	/* GIAC */
	q.r.length = 6;				/* 6 x 1.28 s */
	q.r.num_rsp = 32;
	if (ioctl(s, HCIINQUIRY, &q) < 0) { perror("HCIINQUIRY"); return 1; }
	printf("inquiry: %d device(s)\n", q.r.num_rsp);
	for (i = 0; i < q.r.num_rsp; i++)
		printf("  class %02x%02x%02x\n", q.i[i].dev_class[2], q.i[i].dev_class[1], q.i[i].dev_class[0]);
	return 0;
}
