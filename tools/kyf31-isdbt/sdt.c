// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The service names of a transport stream, from its SDT (PID 0x0011, table 0x42: the
 * actual TS). The 1seg service is the one of type 0xc0.
 */
#include <string.h>

#include "arib.h"
#include "sdt.h"

#define PID_SDT 0x0011
#define TABLE_SDT_ACTUAL 0x42
#define DESC_SERVICE 0x48
#define SERVICE_1SEG 0xc0

void sdt_init(struct sdt *s)
{
	memset(s, 0, sizeof(*s));
}

static void parse(struct sdt *s)
{
	const uint8_t *t = s->section;
	size_t len = 3 + (((t[1] & 0x0f) << 8) | t[2]), j = 11;

	if (t[0] != TABLE_SDT_ACTUAL || len > s->have || len < 15)
		return;
	len -= 4; /* CRC */
	while (j + 5 <= len) {
		unsigned int id = (t[j] << 8) | t[j + 1];
		size_t dl = ((t[j + 3] & 0x0f) << 8) | t[j + 4], k = j + 5, end = j + 5 + dl;

		if (end > len)
			break;
		while (k + 2 <= end) {
			uint8_t tag = t[k], dlen = t[k + 1];

			if (tag == DESC_SERVICE && k + 2 + dlen <= end && dlen >= 3) {
				uint8_t type = t[k + 2], pl = t[k + 3];

				if (4u + pl < dlen + 2u) {
					uint8_t nl = t[k + 4 + pl];

					if (k + 5 + pl + nl <= end && (!s->found || type == SERVICE_1SEG)) {
						arib_to_utf8(t + k + 5 + pl, nl, s->name, sizeof(s->name));
						s->service_id = id;
						s->service_type = type;
						s->found = 1;
					}
				}
			}
			k += 2 + dlen;
		}
		j = end;
	}
	if (s->found)
		s->done = 1;
}

void sdt_feed(struct sdt *s, const uint8_t *p)
{
	unsigned int pid = ((p[1] & 0x1f) << 8) | p[2];
	size_t o = 4, n;

	if (s->done || p[0] != 0x47 || pid != PID_SDT || (p[1] & 0x80))
		return;
	if ((p[3] >> 4) & 2)
		o += 1 + p[4];
	if ((p[3] & 0x10) == 0 || o >= 188)
		return;
	if (p[1] & 0x40) {				/* a section starts here */
		o += 1 + p[o];				/* pointer field */
		s->have = 0;
		s->started = 1;
	} else if (!s->started) {
		return;
	}
	if (o >= 188)
		return;
	n = 188 - o;
	if (s->have + n > sizeof(s->section))
		n = sizeof(s->section) - s->have;
	memcpy(s->section + s->have, p + o, n);
	s->have += n;
	if (s->have >= 3)
		parse(s);
}
