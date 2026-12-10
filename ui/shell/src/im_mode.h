/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_MODE_H
#define BSH_IM_MODE_H

#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* The input mode: its indicator and its chooser (mail key in a text field). */
const char *im_mode_string(struct bsh_input_method *im);
void im_mode_close(struct bsh_input_method *im);
bool im_mode_key(struct bsh_input_method *im, uint32_t key, bool down);

#endif
