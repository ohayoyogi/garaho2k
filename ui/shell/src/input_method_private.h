/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_INPUT_METHOD_PRIVATE_H
#define BSH_INPUT_METHOD_PRIVATE_H

/* Shared by input_method.c and the im_*.c files. The state of each part is private to
 * its file; what is here is the text field, the input mode and the keys. */

#include <stdbool.h>
#include <stdint.h>
#include <glib.h>
#include <bananui/bananui.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>
#include "bsh_wayland.h"
#include "input_method.h"
#include "text_edit.h"

#define RELEASE_KEY (1U << 31)

#define IM_FLAG(c) ((c >= 'a' && c <= 'z') ? 1 << (c - 'a') : 1 << (c - '0'))
#define IM_FLAG_AUTOCAPITALIZE IM_FLAG('a')
#define IM_FLAG_CAPITALIZE IM_FLAG('c')
#define IM_FLAG_DISABLED IM_FLAG('d')
#define IM_FLAG_NUMERIC IM_FLAG('n')
#define IM_FLAG_EDITING IM_FLAG('t')
#define IM_FLAG_HIRAGANA IM_FLAG('h')
#define IM_FLAG_KATAKANA IM_FLAG('k')
#define IM_FLAG_KANA (IM_FLAG_HIRAGANA | IM_FLAG_KATAKANA)
#define IM_FLAG_PENDING_AFFECTS_CASE IM_FLAG('p')
#define IM_FLAG_UPPERCASE IM_FLAG('u')
#define IM_FLAG_VIRTUAL_POINTER IM_FLAG('v')

struct bsh_input_method {
	struct im_kana *kana;
	struct im_clear *clear;
	struct im_pointer *pointer;
	struct im_menus *menus;
	struct im_shortcuts *shortcuts;

	struct zwp_input_method_v2 *input_method;
	struct zwp_input_method_keyboard_grab_v2 *grab;
	struct zwp_virtual_keyboard_v1 *virtual_keyboard;
	uint32_t serial;

	/* IM_FLAG_*, and the letter being chosen by multi-tap outside kana mode */
	uint32_t current_state, next_state;
	const char *current_chars, *current_char;

	/* Keys: the keymap's actions, the post-conversion keys, and the keys held down */
	GHashTable *keys;
	bool post_keys[KEY_CNT];
	char *post_key_hint;
	struct xkb_context *xkb_context;
	struct xkb_state *xkb_state;
	GHashTable *pressed_keys;
	uint32_t device_key;	/* the key being routed, before im_keycode() */
	GHashTable *forwarded_keys;

	/* The text field */
	ImTextEdit edit;
	uint32_t content_hint;
	bool conversion_commit, have_surrounding;
	/* Up/Down moved the cursor and the client has not reported where to. */
	bool cursor_stale;

	/* Symbol table (im_symbols_*) and input mode chooser (im_mode_*) */
	bWindow *symbols_window, *mode_window;
	unsigned int symbols_idle, symbol_cursor;
	guint mode_idle, mode_choice;
	bool symbols_open, mode_open, mode_initialized;
};

void im_commit(struct bsh_input_method *im);
void im_commit_text(struct bsh_input_method *im, const char *text);
void im_commit_pending(struct bsh_input_method *im);
void im_remove_preedit(struct bsh_input_method *im);

/* Key handlers of input_method.c itself, for key_router.c */
bool im_compose_key(struct bsh_input_method *im, uint32_t key, bool down);
bool im_dialog_key(struct bsh_input_method *im, uint32_t key, bool down);
bool im_back_pending(struct bsh_input_method *im, uint32_t key, bool down);
int im_handle_key(struct bsh_input_method *im, uint32_t time, uint32_t keycode, bool down);

#endif
