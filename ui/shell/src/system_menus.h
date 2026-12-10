/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_SYSTEM_MENUS_H
#define BSH_SYSTEM_MENUS_H

#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* The power, manner, microMIDP and task switcher menus, and the power (end) key. */
struct im_menus *im_menus_new(void);
bool im_menus_opening(struct bsh_input_method *im);
void im_switch_open(struct bsh_input_method *im);
void im_manner_open(struct bsh_input_method *im);
bool im_power_key(struct bsh_input_method *im, uint32_t key, bool down);

#endif
