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
#include <stdbool.h>
#include <sys/mman.h>
#include <unistd.h>
#include <bananui/bananui.h>
#include <bananui/device.h>
#include <linux/input-event-codes.h>
#include "app_launch.h"
#include "bsh_wayland.h"
#include "homescreen.h"
#include "im_clear.h"
#include "im_cycle.h"
#include "im_kana.h"
#include "im_keymap.h"
#include "im_mode.h"
#include "im_pointer.h"
#include "im_shortcuts.h"
#include "im_symbols.h"
#include "input_dialog.h"
#include "input_method.h"
#include "input_method_private.h"
#include "key_forward.h"
#include "micromidp_ctl.h"
#include "settings.h"
#include "shell.h"
#include "shell_ini.h"
#include "system_menus.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "top_panel.h"

#define KANA_KEY (1 << 30)

static bool want_autolowercase(gunichar uch)
{
	return g_unichar_isalnum(uch);
}

static bool want_autouppercase(gunichar uch)
{
	return uch == g_utf8_get_char("!") ||
		uch == g_utf8_get_char("?") ||
		uch == g_utf8_get_char(".") ||
		uch == g_utf8_get_char("\n");
}

void im_commit(struct bsh_input_method *im)
{
	BshShell *shell = bsh_shell_get_default();

	g_debug("im_commit");
	zwp_input_method_v2_commit(im->input_method, im->serial);
	wl_display_flush(shell->disp);
}

void im_commit_text(struct bsh_input_method *im, const char *text)
{
	/* Text can be sensitive; do not log input contents. */
	if (im->have_surrounding)
		im_text_edit_insert(&im->edit, text, im->conversion_commit);
	zwp_input_method_v2_commit_string(im->input_method, text);
}

void im_commit_pending(struct bsh_input_method *im)
{
	char commit[6] = {};
	if(!im->current_char) return;
	g_unichar_to_utf8(g_utf8_get_char(im->current_char), commit);
	im_commit_text(im, commit);
	im->next_state &= ~IM_FLAG_PENDING_AFFECTS_CASE;
	im->current_char = im->current_chars = NULL;
}

void im_remove_preedit(struct bsh_input_method *im)
{
	g_debug("remove_preedit");
	zwp_input_method_v2_set_preedit_string(im->input_method, "", 0, 0);
}

static void im_render_pending(struct bsh_input_method *im);

static void im_update_preedit(struct bsh_input_method *im, const char *chars)
{
	if(im->current_chars == chars){
		im->current_char = g_utf8_next_char(im->current_char);
		if(*im->current_char == '\n' || !*im->current_char){
			im->current_char = im->current_chars;
		}
	}
	else {
		im_commit_pending(im);
		im->current_state = im->next_state;
		im->current_char = im->current_chars = chars;
	}
	im_render_pending(im);
}

static void im_render_pending(struct bsh_input_method *im)
{
	gunichar uch;
	char preedit[6] = {};
	uch = g_utf8_get_char(im->current_char);
	g_unichar_to_utf8(uch, preedit);
	zwp_input_method_v2_set_preedit_string(im->input_method, preedit,
			strlen(preedit), strlen(preedit));

	/* override value set in handle_surrounding_text if required by our rules */
	if(want_autolowercase(uch)){
		g_debug("autolower due to pending");
		im->next_state |= IM_FLAG_PENDING_AFFECTS_CASE;
		im->next_state &= ~IM_FLAG_CAPITALIZE;
	}
	else if(want_autouppercase(uch)){
		g_debug("autoupper due to pending");
		im->next_state |= IM_FLAG_PENDING_AFFECTS_CASE;
		im->next_state |= IM_FLAG_CAPITALIZE;
	}
	else {
		g_debug("no case preference for pending");
		im->next_state &= ~IM_FLAG_PENDING_AFFECTS_CASE;
	}
}

static bool im_back_pending(struct bsh_input_method *im, uint32_t key, bool down)
{
	if (!down || key != KEY_NUMERIC_POUND || !im->current_char)
		return false;
	im->current_char = im_cycle_previous(im->current_chars, im->current_char);
	im_render_pending(im);
	im_commit(im);
	return true;
}

static int im_handle_key(struct bsh_input_method *im, uint32_t time,
			 uint32_t keycode, bool down)
{
	BshShell *shell = bsh_shell_get_default();
	uint32_t required_flags = 0;
	const char *action = g_hash_table_lookup(
		im->keys, GINT_TO_POINTER(keycode | (down ? 0 : RELEASE_KEY)));

	if (!action)
		return 0;

	/* TODO: move generic rules to configuration */
	if (im->next_state & IM_FLAG_AUTOCAPITALIZE) {
		if (im->next_state & IM_FLAG_CAPITALIZE)
			im->next_state |= IM_FLAG_UPPERCASE;
		else
			im->next_state &= ~IM_FLAG_UPPERCASE;
	}

	/* First loop: find action */
	while (1) {
		/* flag labels: abcdefghijklmnopqrstuvwxyz012345 (32 flags) */
		if (*action >= '0' && *action <= '5')
			required_flags |= 1 << (*action - '0' + 26);
		else if (*action >= 'a' && *action <= 'z')
			required_flags |= 1 << (*action - 'a');
		/* check if the key is in select mode */
		else if ((im->current_state & required_flags) == required_flags &&
			 *action == ':' && im->current_chars == action + 1) {
			action++;
			if (!(im->current_state & IM_FLAG_EDITING)) {
				g_warning("Cannot insert when input inactive");
			}
			im_update_preedit(im, action);
			im_commit(im);
			return 1;
		}
		/* if flags do not match, look for next action */
		else if ((im->next_state & required_flags) != required_flags) {
			while (*action && *action != '\n')
				action++;
			if (!*action)
				return 0;
			required_flags = 0;
		}
		/* if we found a match, start processing */
		else {
			break;
		}
		action++;
	}

	/* Second loop: process action */
	while (*action) {
		/* activate select mode (only valid when editing) (always stops) */
		if (*action == ':') {
			action++;
			if (!(im->next_state & IM_FLAG_EDITING)) {
				g_warning("Cannot insert when input inactive");
			}
			im_update_preedit(im, action);
			im_commit(im);
			return 1;
		}
		/* insert static (only valid when editing) (always stops) */
		if (*action == '_') {
			char *copy, *terminator;
			action++;
			if (!(im->next_state & IM_FLAG_EDITING)) {
				g_warning("Cannot insert when input inactive");
			}
			im_remove_preedit(im);
			im_commit_pending(im);
			copy = g_strdup(action);
			terminator = strchr(copy, '\n');
			if (terminator)
				*terminator = '\0';
			im_commit_text(im, copy);
			g_free(copy);
			im_commit(im);
			return 1;
		}
		/* stop and forward key */
		if (*action == ';') {
			return 0;
		}
		/* stop and do not forward key */
		if (*action == '.') {
			return 1;
		}
		/* commit pending */
		if (*action == ',') {
			im_commit_pending(im);
		}
		/* set flag */
		else if (*action == '+') {
			action++;
			if (*action >= '0' && *action <= '5')
				im->next_state |= 1 << (*action - '0' + 26);
			else if (*action >= 'a' && *action <= 'z')
				im->next_state |= 1 << (*action - 'a');
			else
				g_warning("Invalid flag in +%c", *action);
		}
		/* unset flag */
		else if (*action == '-') {
			action++;
			if (*action >= '0' && *action <= '5')
				im->next_state &= ~(1 << (*action - '0' + 26));
			else if (*action >= 'a' && *action <= 'z')
				im->next_state &= ~(1 << (*action - 'a'));
			else
				g_warning("Invalid flag in -%c", *action);
		}
		/* toggle flag */
		else if (*action == '^') {
			action++;
			if (*action >= '0' && *action <= '5')
				im->next_state ^= 1 << (*action - '0' + 26);
			else if (*action >= 'a' && *action <= 'z')
				im->next_state ^= 1 << (*action - 'a');
			else
				g_warning("Invalid flag in ^%c", *action);
		} else if (*action == '/') {
			action++;
			if (*action == 'o')
				homescreen_show_overview(shell->homescreen);
			else if (*action == 'h')
				homescreen_show(shell->homescreen);
			else if (*action == 's') {
				bsh_app_launch_cancel();
				settings_show(shell->settings);
			}
			else
				g_warning("Invalid operator /%c", *action);
		} else if (*action == 'X') {
			action++;
			if (*action == '-')
				vp_move_x(im->pointer, time, -1);
			else if (*action == '+')
				vp_move_x(im->pointer, time, 1);
			else if (*action == '0')
				vp_move_x(im->pointer, time, 0);
			else
				g_warning("Invalid operator Y%c", *action);
		} else if (*action == 'Y') {
			action++;
			if (*action == '-')
				vp_move_y(im->pointer, time, -1);
			else if (*action == '+')
				vp_move_y(im->pointer, time, 1);
			else if (*action == '0')
				vp_move_y(im->pointer, time, 0);
			else
				g_warning("Invalid operator Y%c", *action);
		} else if (*action == 'M') {
			action++;
			if (action[0] == 'l' && action[1] == '0')
				vp_button(im->pointer, time, BTN_LEFT, 0);
			else if (action[0] == 'l' && action[1] == '1')
				vp_button(im->pointer, time, BTN_LEFT, 1);
			else if (action[0] == 'r' && action[1] == '0')
				vp_button(im->pointer, time, BTN_RIGHT, 0);
			else if (action[0] == 'r' && action[1] == '1')
				vp_button(im->pointer, time, BTN_RIGHT, 1);
			else
				g_warning("Invalid operator M%c%c",
				          action[0], action[1]);
			action++;
		} else {
			g_warning("Invalid flag or operator %c", *action);
		}
		action++;
	}
	return 0;
}

static void keyboard_handle_keymap(void *data,
		struct zwp_input_method_keyboard_grab_v2 *grab,
		uint32_t format, int32_t fd, uint32_t size)
{
	struct bsh_input_method *im = data;
	struct xkb_keymap *keymap;
	char *map;

	zwp_virtual_keyboard_v1_keymap(im->virtual_keyboard, format, fd, size);
	g_clear_pointer(&im->xkb_state, xkb_state_unref);
	if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 && size && im->xkb_context) {
		map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
		if (map != MAP_FAILED) {
			keymap = xkb_keymap_new_from_buffer(im->xkb_context, map, size - 1,
					XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
			munmap(map, size);
			if (keymap) {
				im->xkb_state = xkb_state_new(keymap);
				xkb_keymap_unref(keymap);
			}
		}
	}
	close(fd);
}

static void keyboard_handle_key(void *data,
		struct zwp_input_method_keyboard_grab_v2 *grab,
		uint32_t serial, uint32_t time, uint32_t key, uint32_t down)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_input_method *im = data;
	uint32_t old_flags = im->next_state;
	uint32_t action_key;
	uint32_t forward_key = bsh_forward_key(im->forwarded_keys, key, down, bDeviceKeyRole(key));
	gpointer saved;
	bool ret, kana = false;

	if (down && bsh_shell_key_activity(shell)) {
		g_hash_table_insert(im->pressed_keys, GUINT_TO_POINTER(key),
			GUINT_TO_POINTER(im_keycode(im, key) | KANA_KEY | RELEASE_KEY));
		return;
	}

	if (!down && g_hash_table_lookup_extended(im->pressed_keys,
			GUINT_TO_POINTER(key), NULL, &saved)) {
		action_key = GPOINTER_TO_UINT(saved);
		g_hash_table_remove(im->pressed_keys, GUINT_TO_POINTER(key));
		/* Retain the press binding across mode, modifier and focus changes. */
		kana = action_key & KANA_KEY;
		ret = action_key & RELEASE_KEY;
		action_key &= ~(KANA_KEY | RELEASE_KEY);
		if (input_dialog_ime_key(action_key, false, im->current_char || im_kana_composing(im)))
			ret = true;
		else if (action_key == KEY_BACKSPACE && ret)
			ret |= im_editing_key(im, action_key, false);
		else if (action_key == KEY_POWER)
			ret |= im_power_key(im, action_key, false);
		else if (action_key == KEY_F3 || action_key == KEY_F4 ||
			 (action_key >= KEY_F5 && action_key <= KEY_F7))
			ret |= im_hold_key(im, action_key, false) ||
				im_handle_key(im, time, action_key, false);
		else if (!kana)
			ret |= im_handle_key(im, time, action_key, false);
	} else {
		action_key = im_keycode(im, key);
		if (down && action_key == KEY_RIGHTALT && (im->next_state & IM_FLAG('z')) &&
				im->current_char) {
			im_remove_preedit(im);
			im_commit_pending(im);
			im_commit(im);
		}
		kana = input_dialog_ime_key(action_key, down, im->current_char || im_kana_composing(im)) ||
			im_power_key(im, action_key, down) ||
			im_symbols_key(im, action_key, down) ||
			im_mode_key(im, action_key, down) ||
			im_shortcut_key(im, action_key, down) ||
			im_editing_key(im, action_key, down) ||
			im_back_pending(im, action_key, down) ||
			(down && action_key == KEY_NUMERIC_POUND && im_kana_composing(im) &&
			 im_handle_kana_key(im, action_key, down)) ||
			(down && im_handle_post_key(im, key, action_key)) ||
			im_handle_kana_key(im, action_key, down);
		ret = kana || im_handle_key(im, time, action_key, down);
		if (down)
			g_hash_table_insert(im->pressed_keys, GUINT_TO_POINTER(key),
					GUINT_TO_POINTER(action_key | (ret ? RELEASE_KEY : 0) |
						(kana ? KANA_KEY : 0)));
	}

	if(old_flags != im->next_state){
		g_debug("key updated state");
		if(im->next_state & IM_FLAG_VIRTUAL_POINTER)
			vp_enable(im->pointer);
		else
			vp_disable(im->pointer);
		if(im->next_state & IM_FLAG_EDITING){
			set_top_panel_input_method_status(shell->top_panel,
					im_mode_string(im));
		}
	}
	if(ret) return;

	/* ensure there is no preedit text when passing unhandled keydown */
	if(down && im->current_char){
		im_remove_preedit(im);
		im_commit_pending(im);
		g_debug("autocommit due to unhandled key");
		zwp_input_method_v2_commit(im->input_method, im->serial);
	}

	/* Some clients do not report cursor-only motion. Track horizontal moves
	 * until their next surrounding-text update, without changing client text. */
	if (down && (im->next_state & IM_FLAG_EDITING) && im->have_surrounding &&
	    !im_kana_composing(im) && !im->current_char) {
		if (action_key == KEY_LEFT && im->edit.cursor)
			im->edit.cursor = g_utf8_prev_char(im->edit.text->str + im->edit.cursor) - im->edit.text->str;
		else if (action_key == KEY_RIGHT && im->edit.cursor < im->edit.text->len)
			im->edit.cursor = g_utf8_next_char(im->edit.text->str + im->edit.cursor) - im->edit.text->str;
		else if (action_key == KEY_UP || action_key == KEY_DOWN)
			im->cursor_stale = true;
	}
	zwp_virtual_keyboard_v1_key(im->virtual_keyboard, time, forward_key, down);
	/* Key events should arrive immediately */
	wl_display_flush(shell->disp);
}

static void keyboard_handle_modifiers(void *data,
		struct zwp_input_method_keyboard_grab_v2 *grab,
		uint32_t serial, uint32_t depressed,
		uint32_t latched, uint32_t locked, uint32_t group)
{
	struct bsh_input_method *im = data;
	if (im->xkb_state)
		xkb_state_update_mask(im->xkb_state, depressed, latched, locked, 0, 0, group);
	zwp_virtual_keyboard_v1_modifiers(im->virtual_keyboard,
			depressed, latched, locked, group);
}

static void keyboard_handle_repeat_info(void *data,
		struct zwp_input_method_keyboard_grab_v2 *grab,
		int32_t rate, int32_t delay)
{
}

static const struct zwp_input_method_keyboard_grab_v2_listener keyboard_grab_listener = {
	.keymap = keyboard_handle_keymap,
	.key = keyboard_handle_key,
	.modifiers = keyboard_handle_modifiers,
	.repeat_info = keyboard_handle_repeat_info,
};

static void handle_activate(void *data, struct zwp_input_method_v2 *input_method)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_input_method *im = data;

	g_debug("activate");
	im_clear_cancel(im);
	im_text_edit_focus(&im->edit);
	im->have_surrounding = false;
	im_clear_focus(im);
	im->content_hint = 0;
	im->mode_initialized = false;
	im_kana_reset(im);
	im->current_char = im->current_chars = NULL;
	im->current_state = 0;
	im->next_state = IM_FLAG_EDITING | IM_FLAG_AUTOCAPITALIZE;
	set_top_panel_input_method_status(shell->top_panel, im_mode_string(im));
}

static void im_deactivated(struct bsh_input_method *im)
{
	BshShell *shell = bsh_shell_get_default();

	im_clear_cancel(im);
	im_symbols_close(im);
	im_mode_close(im);
	im_kana_reset(im);
	im->current_state = im->next_state = 0;
	im->current_char = im->current_chars = NULL;
	set_top_panel_input_method_status(shell->top_panel, NULL);
}

static void handle_deactivate(void *data, struct zwp_input_method_v2 *input_method)
{
	g_debug("deactivate");
	im_deactivated(data);
}

/* The focused app went away. phoc sends no deactivate when the text input's
 * surface is destroyed, which left the mode indicator on over the standby. */
void bsh_input_method_focus_gone(struct bsh_input_method *im)
{
	/* next_state too: activate sets it before the first done, and it is what
	 * keeps the keys going to the text input instead of the new window. */
	if (im && (im->current_state || im->next_state)) {
		g_debug("text input gone with its window");
		im_deactivated(im);
	}
}

static void handle_surrounding_text(void *data,
		struct zwp_input_method_v2 *input_method, const char *text,
		uint32_t cursor, uint32_t anchor)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_input_method *im = data;

	if(!(im->next_state & IM_FLAG_EDITING))
		return;

	if(!g_utf8_validate(text, -1, NULL)){
		g_warning("Invalid UTF8 surrounding text");
		return;
	}
	if(cursor > strlen(text) || (text[cursor] & 0xc0) == 0x80){
		g_warning("Invalid cursor");
		return;
	}
	im->have_surrounding = true;
	im_clear_surrounding(im, text, cursor);
	im->cursor_stale = false;
	im_text_edit_surrounding(&im->edit, text, cursor);
	if(!(im->next_state & IM_FLAG_PENDING_AFFECTS_CASE))
	{
		if(cursor == 0){
			g_debug("autoupper forced by cursor==0");
			im->next_state |= IM_FLAG_CAPITALIZE;
		}
		else {
			gunichar uch;
			const char *ch = g_utf8_prev_char(text + cursor);
			uch = g_utf8_get_char(ch);
			while(ch != text &&
				!want_autolowercase(uch) &&
				!want_autouppercase(uch))
			{
				ch = g_utf8_prev_char(ch);
				uch = g_utf8_get_char(ch);
			}
			if(want_autolowercase(uch)){
				g_debug("autolower due to surrounding text");
				im->next_state &= ~IM_FLAG_CAPITALIZE;
			}
			else {
				g_debug("autoupper due to surrounding text");
				im->next_state |= IM_FLAG_CAPITALIZE;
			}
		}
		set_top_panel_input_method_status(shell->top_panel,
				im_mode_string(im));
	}
}

static void handle_text_change_cause(void *data,
		struct zwp_input_method_v2 *input_method, uint32_t cause)
{
}

static void handle_content_type(void *data,
		struct zwp_input_method_v2 *input_method,
		uint32_t hint, uint32_t purpose)
{
	struct bsh_input_method *im = data;
	im->content_hint = hint;
	/* Default once per activation. Repeated hints must preserve the user's selected mode. */
	if (im->mode_initialized || !(im->next_state & IM_FLAG_EDITING)) return;
	im->mode_initialized = true;
	im_remove_preedit(im);
	im->current_char = im->current_chars = NULL;
	/* Numbers start numeric, a terminal (commands) lowercase, text capitalized. */
	im->next_state = (im->next_state & ~(IM_FLAG_NUMERIC | IM_FLAG_AUTOCAPITALIZE)) |
		((purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_DIGITS ||
		  purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NUMBER ||
		  purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_PHONE) ?
		 IM_FLAG_NUMERIC :
		 purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_TERMINAL ?
		 0 : IM_FLAG_AUTOCAPITALIZE);
	if (purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_TERMINAL)
		im->next_state &= ~IM_FLAG_UPPERCASE;
	/* Ordinary text and names start in hiragana, as on Japanese feature phones,
	 * unless shell.ini [input] default=alphabet. URLs, mail addresses, passwords
	 * and the like keep the alphabet. */
	if ((purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NORMAL ||
	     purpose == ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_NAME) &&
	    !(hint & ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA)) {
		g_autofree char *mode = bsh_shell_ini_get_string("input", "default");
		if (g_strcmp0(mode ? g_strstrip(mode) : NULL, "alphabet"))
			im->next_state = (im->next_state & ~(IM_FLAG_AUTOCAPITALIZE |
				IM_FLAG_UPPERCASE | IM_FLAG_KATAKANA)) | IM_FLAG_HIRAGANA;
	}
	set_top_panel_input_method_status(bsh_shell_get_default()->top_panel, im_mode_string(im));
	g_debug("Content type: 0x%03x %u, mode %s", hint, purpose, im_mode_string(im));
}

static void handle_done(void *data, struct zwp_input_method_v2 *input_method)
{
	struct bsh_input_method *im = data;
	im->serial++;
}

static void handle_unavailable(void *data, struct zwp_input_method_v2 *input_method)
{
	struct bsh_input_method *im = data;

	im_clear_cancel(im);	im_kana_reset(im);
	im->current_state = im->next_state = 0;
	im->current_char = im->current_chars = NULL;
	g_warning("Could not register as input method");
}

static const struct zwp_input_method_v2_listener input_method_listener = {
	.activate = handle_activate,
	.deactivate = handle_deactivate,
	.surrounding_text = handle_surrounding_text,
	.text_change_cause = handle_text_change_cause,
	.content_type = handle_content_type,
	.done = handle_done,
	.unavailable = handle_unavailable
};

struct bsh_input_method *create_input_method(void)
{
	BshWayland *wl = bsh_wayland_get_default();
	struct bsh_input_method *im = g_new0(struct bsh_input_method, 1);

	im_text_edit_init(&im->edit);
	im->kana = im_kana_new();
	im->clear = im_clear_new();
	im->pointer = im_pointer_new();
	im->menus = im_menus_new();
	im->shortcuts = im_shortcuts_new();
	im->pressed_keys = g_hash_table_new(g_direct_hash, g_direct_equal);
	im->forwarded_keys = g_hash_table_new(g_direct_hash, g_direct_equal);
	im->xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	im_load_config(im);
	im->input_method = zwp_input_method_manager_v2_get_input_method(
			bsh_wayland_get_zwp_input_method_manager_v2(wl),
			bsh_wayland_get_wl_seat(wl));
	zwp_input_method_v2_add_listener(im->input_method,
			&input_method_listener, im);
	im->grab = zwp_input_method_v2_grab_keyboard(im->input_method);
	zwp_input_method_keyboard_grab_v2_add_listener(im->grab,
			&keyboard_grab_listener, im);
	im->virtual_keyboard = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(
			bsh_wayland_get_zwp_virtual_keyboard_manager_v1(wl),
			bsh_wayland_get_wl_seat(wl));
	im_load_keymap(im);
	im_load_shortcuts(im);
	mmctl_init();
	return im;
}
