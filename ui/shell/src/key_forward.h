/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_KEY_FORWARD_H
#define BSH_KEY_FORWARD_H

#include <bananui/device.h>
#include <glib.h>
#include <stdint.h>

uint32_t bsh_forward_key(GHashTable *pressed, uint32_t key, gboolean down,
                         bDeviceRole role);
#endif
