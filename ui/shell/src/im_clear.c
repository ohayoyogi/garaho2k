/*
 * This file is part of bananui-shell.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */
#define G_LOG_DOMAIN "bsh-input-method"

#include <glib.h>
#include <linux/input-event-codes.h>
#include "input_method_private.h"
#include "im_clear.h"
#include "im_kana.h"
#include "shell.h"
#include "text-input-unstable-v3-client-protocol.h"

/* Clear: tap and hold, and deleting committed text. */
struct im_clear {
	ImClearHold clear_hold;
	guint clear_timer;
	/* Some apps (WebKit) report surrounding text but ignore delete_surrounding_text.
	 * After a deletion the text it should have removed is kept here until the app
	 * reports back; if the report is unchanged, Clear sends BackSpace instead. */
	char *delete_check;
	guint delete_check_cursor, delete_check_chars, delete_check_timer;
	bool delete_check_after;
	bool delete_by_key;
};

struct im_clear *im_clear_new(void)
{
	return g_new0(struct im_clear, 1);
}

static guint32 im_clear_now(void)
{
	return (guint32)(g_get_monotonic_time() / 1000);
}

static void im_delete_check_stop(struct bsh_input_method *im)
{
	struct im_clear *c = im->clear;
	if (c->delete_check_timer) g_source_remove(c->delete_check_timer);
	c->delete_check_timer = 0;
	g_clear_pointer(&c->delete_check, g_free);
}

static gboolean im_delete_check_expired(gpointer data)
{
	struct bsh_input_method *im = data;
	im->clear->delete_check_timer = 0;
	im_delete_check_stop(im);
	return G_SOURCE_REMOVE;
}

/* Press and release the corresponding key on the virtual keyboard. */
static void im_send_delete_key(struct bsh_input_method *im, bool after)
{
	if (!im->xkb_state) return;
	struct xkb_keymap *keymap = xkb_state_get_keymap(im->xkb_state);
	for (xkb_keycode_t kc = xkb_keymap_min_keycode(keymap);
	     kc <= xkb_keymap_max_keycode(keymap); kc++) {
		const xkb_keysym_t *syms;
		if (xkb_keymap_key_get_syms_by_level(keymap, kc, 0, 0, &syms) < 1 ||
		    syms[0] != (after ? XKB_KEY_Delete : XKB_KEY_BackSpace)) continue;
		guint32 now = im_clear_now();
		zwp_virtual_keyboard_v1_key(im->virtual_keyboard, now, kc - 8, 1);
		zwp_virtual_keyboard_v1_key(im->virtual_keyboard, now, kc - 8, 0);
		wl_display_flush(bsh_shell_get_default()->disp);
		return;
	}
	g_warning("No deletion key in the keymap");
}

static void im_clear_delete(struct bsh_input_method *im, bool phrase)
{
	struct im_clear *c = im->clear;
	if (im_kana_composing(im)) {
		im_kana_clear(im, phrase);
	} else if (im->current_char) {
		im->current_char = im->current_chars = NULL;
		im->next_state &= ~IM_FLAG_PENDING_AFFECTS_CASE;
		im_remove_preedit(im);
		im_commit(im);
	} else {
		im_prediction_cancel(im);
		/* Without the surrounding text (WebKit sends none) the app deletes
		 * committed text itself: pass it a BackSpace. */
		if (!im->have_surrounding) { im_send_delete_key(im, false); return; }
		g_autofree char *before = g_strdup(im->edit.text->str);
		guint cursor = im->edit.cursor;
		gboolean after = false;
		guint bytes = im_text_edit_delete_forward(&im->edit, &after);
		if (!bytes) { im_send_delete_key(im, false); return; }
		guint chars = g_utf8_strlen(before + (after ? cursor : im->edit.cursor), bytes);
		if (c->delete_by_key) {
			for (guint i = 0; i < chars; i++) im_send_delete_key(im, after);
			return;
		}
		zwp_input_method_v2_delete_surrounding_text(im->input_method, after ? 0 : bytes, after ? bytes : 0);
		im_commit(im);
		im_delete_check_stop(im);
		c->delete_check = g_steal_pointer(&before);
		c->delete_check_cursor = cursor;
		c->delete_check_chars = chars;
		c->delete_check_after = after;
		c->delete_check_timer = g_timeout_add(500, im_delete_check_expired, im);
	}
}

void im_clear_cancel(struct bsh_input_method *im)
{
	struct im_clear *c = im->clear;
	if (c->clear_timer) g_source_remove(c->clear_timer);
	c->clear_timer = 0;
	c->clear_hold = (ImClearHold) { 0 };
}

static gboolean im_clear_timeout(gpointer data)
{
	struct bsh_input_method *im = data;
	if (im_clear_tick(&im->clear->clear_hold, im_clear_now()))
		im_clear_delete(im, false);
	return G_SOURCE_CONTINUE;
}

/* A text field got the focus. */
void im_clear_focus(struct bsh_input_method *im)
{
	im->clear->delete_by_key = false;
	im_delete_check_stop(im);
}

/* The app reported its text: the first report after a deletion, unchanged, means the
 * deletion was ignored. */
void im_clear_surrounding(struct bsh_input_method *im, const char *text, uint32_t cursor)
{
	struct im_clear *c = im->clear;
	if (!c->delete_check)
		return;
	bool ignored = cursor == c->delete_check_cursor && !strcmp(text, c->delete_check);
	guint chars = c->delete_check_chars;
	bool after = c->delete_check_after;
	im_delete_check_stop(im);
	if (ignored) {
		g_message("delete_surrounding_text ignored; Clear sends BackSpace in this field");
		c->delete_by_key = true;
		for (guint i = 0; i < chars; i++) im_send_delete_key(im, after);
	}
}

bool im_editing_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_clear *c = im->clear;
	if (!(im->next_state & IM_FLAG_EDITING) ||
			(im->next_state & IM_FLAG_VIRTUAL_POINTER)) return false;
	if (key == KEY_BACKSPACE) {
		if (down && im->have_surrounding && !im->edit.text->len &&
		    !im_kana_composing(im) && !im->current_char) {
			im_prediction_cancel(im);
			return false;
		}
		if (down) {
			if (im_clear_press(&c->clear_hold, im_clear_now()))
				c->clear_timer = g_timeout_add(50, im_clear_timeout, im);
		} else {
			int action = im_clear_release(&c->clear_hold, im_clear_now());
			im_clear_cancel(im);
			if (action) im_clear_delete(im, false);
		}
		return true;
	}
	if (down && !im_kana_composing(im) && !im->current_char &&
	    (im->content_hint & ZWP_TEXT_INPUT_V3_CONTENT_HINT_MULTILINE) &&
	    ((key == KEY_DOWN && im->have_surrounding && !im->cursor_stale &&
	      im->edit.cursor == im->edit.text->len) ||
	     (key == KEY_NUMERIC_POUND && !(im->next_state & IM_FLAG_NUMERIC)))) {
		im_prediction_cancel(im);
		im_commit_text(im, "\n");
		im_commit(im);
		return true;
	}
	if (down && key == KEY_NUMERIC_POUND && !im_kana_composing(im) && !im->current_char &&
	    (im->next_state & IM_FLAG_NUMERIC)) {
		im_prediction_cancel(im);
		im_commit_text(im, "#");
		im_commit(im);
		return true;
	}

	if (key == KEY_ENTER && im->current_char) {
		if (down) {
			im_remove_preedit(im);
			im_commit_pending(im);
			im_commit(im);
		}
		return true;
	}
	return false;
}
