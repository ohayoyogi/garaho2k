/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KYF31_ISDBT_SDT_H
#define KYF31_ISDBT_SDT_H

#include <stddef.h>
#include <stdint.h>

struct sdt {
	uint8_t section[1024];
	size_t have;
	int started, found, done;
	unsigned int service_id, service_type;
	char name[128];			/* UTF-8 */
};

void sdt_init(struct sdt *s);
/* Feeds one 188-byte TS packet; done is set once a service name is known. */
void sdt_feed(struct sdt *s, const uint8_t *packet);

#endif
