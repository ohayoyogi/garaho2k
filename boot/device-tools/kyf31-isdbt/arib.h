/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KYF31_ISDBT_ARIB_H
#define KYF31_ISDBT_ARIB_H

#include <stddef.h>
#include <stdint.h>

/* Converts an ARIB STD-B24 8-unit string to UTF-8 (NUL-terminated, truncated to fit);
 * returns the length written. */
size_t arib_to_utf8(const uint8_t *in, size_t len, char *out, size_t outlen);

#endif
