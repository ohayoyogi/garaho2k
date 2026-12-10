/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_KEYMAP_H
#define BSH_IM_KEYMAP_H

#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* input-method.ini, the keymap actions im_handle_key() runs, and the translation of
 * device keys to the codes both use. */
void im_load_config(struct bsh_input_method *im);
void im_load_keymap(struct bsh_input_method *im);
uint32_t im_keycode(struct bsh_input_method *im, uint32_t key);

#endif
