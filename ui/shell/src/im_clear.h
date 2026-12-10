/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_CLEAR_H
#define BSH_IM_CLEAR_H

#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* The clear key and the other keys that edit text outside a composition. */
struct im_clear *im_clear_new(void);
void im_clear_cancel(struct bsh_input_method *im);
void im_clear_focus(struct bsh_input_method *im);
void im_clear_surrounding(struct bsh_input_method *im, const char *text, uint32_t cursor);
bool im_editing_key(struct bsh_input_method *im, uint32_t key, bool down);

#endif
