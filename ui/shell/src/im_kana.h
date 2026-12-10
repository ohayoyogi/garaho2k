/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_KANA_H
#define BSH_IM_KANA_H

#include <stdbool.h>
#include <stdint.h>

struct bsh_input_method;

/* Kana multi-tap, Anthy conversion, the candidate window and predictions. */
struct im_kana *im_kana_new(void);
bool im_kana_composing(struct bsh_input_method *im);
void im_kana_reset(struct bsh_input_method *im);
void im_kana_commit(struct bsh_input_method *im);
void im_kana_clear(struct bsh_input_method *im, bool phrase);
bool im_kana_page_key(struct bsh_input_method *im, bool next, bool down);
void im_prediction_cancel(struct bsh_input_method *im);
bool im_kana_pound_key(struct bsh_input_method *im, uint32_t key, bool down);
bool im_post_key(struct bsh_input_method *im, uint32_t key, bool down);
bool im_handle_kana_key(struct bsh_input_method *im, uint32_t key, bool down);

#endif
