/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_SYMBOLS_H
#define BSH_IM_SYMBOLS_H

#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* The symbol table (left soft key in a text field). */
void im_symbols_close(struct bsh_input_method *im);
bool im_symbols_key(struct bsh_input_method *im, uint32_t key, bool down);

#endif
