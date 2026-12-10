/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_KEY_ROUTER_H
#define BSH_KEY_ROUTER_H

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* Decides which part of the shell gets a key. It does not know where keys come from
 * (bsh_key_route() in input_method.c is the entry for any source).
 *
 * pressed remembers, per device key, how its press was handled. key is the device's
 * code and action the one im_keycode() made of it. */

/* Offer a key to the handlers, then to the keymap. True: consumed, do not forward it. */
bool bsh_key_router_dispatch(struct bsh_input_method *im, GHashTable *pressed,
			     uint32_t time, uint32_t key, uint32_t action, bool down);

/* The press was used up before routing (it only woke the screen). */
void bsh_key_router_swallow(GHashTable *pressed, uint32_t key, uint32_t action);

#endif
