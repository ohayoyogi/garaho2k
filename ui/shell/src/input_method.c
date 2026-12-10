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

#include "cellular_manager.h"
#include <glib.h>
#include <stdbool.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <anthy/anthy.h>
#include <bananui/bananui.h>
#include <bananui/device.h>
#include <linux/input-event-codes.h>
#include "bsh_wayland.h"
#include "shell.h"
#include "settings.h"
#include "top_panel.h"
#include "homescreen.h"
#include "power_request.h"
#include "input_method.h"
#include "im_cycle.h"
#include "key_forward.h"
#include "screen_record.h"
#include "touchpad.h"
#include "shell_ini.h"
#include "input_dialog.h"
#include "text_edit.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "input_key_names.h"
#include "layerwindow.h"
#include "launch_context.h"
#include "app_launch.h"
#include "micromidp_ctl.h"
#include "window_manager.h"

struct im_kana_tap {
	uint32_t key;
	unsigned int count;
};

struct im_candidate {
	char *text;
	int anthy_index;
};

/* Kana multi-tap, Anthy conversion, the candidate window and predictions. */
struct im_kana {
	GString *reading;
	GArray *kana_taps;
	uint32_t kana_key;
	unsigned int kana_index, kana_timeout;
	anthy_context_t anthy;
	bool anthy_initialized;
	GPtrArray *segments, *candidates, *post_candidates;
	int *selected, segment;
	unsigned int candidate_cursor, post_cursor, prediction_timeout;
	bool prediction_active;
	bWindow *candidate_window;
	unsigned int candidate_idle;
	bool candidate_creating;
};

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

struct im_pointer {
	struct zwlr_virtual_pointer_v1 *virtual_pointer;
	uint32_t move_timestamp;
	unsigned int move_timeout;
	int move_x, move_y;
};

/* The power, manner, microMIDP and task switcher menus. */
struct im_menus {
	/* Manner mode chooser (the side key): 通常 / マナー / サイレント */
	bWindow *manner_window;
	int manner_choice, manner_current;
	bWindow *power_window;
	unsigned int power_timer;
	int power_choice;
	bool power_down, power_long;
	bWindow *mm_window;	/* microMIDP: 終了/中断/キャンセル */
	int mm_choice;
	bool mm_ready;
	bWindow *switch_window;	/* task switcher (the "switcher" shortcut, F3) */
	GPtrArray *switch_names;
	int switch_choice;
	guint switch_timer;
};

#define SHORTCUTS 11
struct im_shortcuts {
	/* f1, f2, f3, side, mail, mail-long, browser, browser-long, f1-long, f2-long, f3-long */
	char *shortcuts[SHORTCUTS];
	/* A key with a hold action (mail and browser on the standby, engraved F1-F3 with
	 * fN-long set) is down: its short action waits for the release. */
	uint32_t hold_key;
	unsigned int hold_timer;
	bool hold_long;
};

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

#define RELEASE_KEY (1U << 31)
#define KANA_KEY (1 << 30)
#define UNBOUND_ROLE_KEY (1U << 29)
#define KANA_TIMEOUT_MS 1000
#define PREDICTION_TIMEOUT_MS 300
#define MAX_PREDICTIONS 20
#define MAX_READING_BYTES 1024
#define MAX_PREEDIT_BYTES 4000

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

static bool im_parse_key_code(const char *name, unsigned int *code)
{
	if (g_ascii_isdigit(*name)) {
		guint64 value;
		if (g_ascii_string_to_unsigned(name, 10, 0, KEY_MAX, &value, NULL)) {
			*code = value;
			return true;
		}
	} else {
		for (unsigned int i = 0; i < G_N_ELEMENTS(im_input_key_names); i++) {
			if (g_str_equal(name, im_input_key_names[i].name)) {
				*code = im_input_key_names[i].code;
				return *code <= KEY_MAX;
			}
		}
	}
	return false;
}

static void im_add_post_key(struct bsh_input_method *im, unsigned int code)
{
	char *label = NULL;

	im->post_keys[code] = true;
	if (im->post_key_hint)
		return;
	if (code >= KEY_KBD_LCD_MENU1 && code <= KEY_KBD_LCD_MENU5)
		label = g_strdup_printf("LCD%u", code - KEY_KBD_LCD_MENU1 + 1);
	else {
		for (unsigned int i = 0; i < G_N_ELEMENTS(im_input_key_names); i++) {
			if (im_input_key_names[i].code == code && strlen(im_input_key_names[i].name) <= 12) {
				label = g_strdup(im_input_key_names[i].name + 4);
				break;
			}
		}
	}
	if (!label)
		label = g_strdup_printf("K%u", code);
	im->post_key_hint = g_strdup_printf("%s:後変換", label);
	g_free(label);
}

static void im_load_config(struct bsh_input_method *im)
{
	char *user_path = g_build_filename(g_get_user_config_dir(), "bananui", "input-method.ini", NULL);
	const char *paths[] = { user_path, "/etc/bananui/input-method.ini" };
	char **names = NULL;

	for (unsigned int i = 0; i < G_N_ELEMENTS(paths); i++) {
		GKeyFile *file = g_key_file_new();
		GError *error = NULL;

		if (!g_key_file_load_from_file(file, paths[i], G_KEY_FILE_NONE, &error)) {
			if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
				g_warning("Could not read %s: %s", paths[i], error->message);
		} else {
			names = g_key_file_get_string_list(file, "japanese", "post-conversion-key", NULL, &error);
			if (error && !g_error_matches(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_KEY_NOT_FOUND) &&
					!g_error_matches(error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_GROUP_NOT_FOUND))
				g_warning("Invalid post-conversion-key in %s: %s", paths[i], error->message);
		}
		g_clear_error(&error);
		g_key_file_unref(file);
		if (names)
			break;
	}
	g_free(user_path);
	if (!names) {
		im_add_post_key(im, KEY_KBD_LCD_MENU2);
		return;
	}
	for (unsigned int i = 0; names[i]; i++) {
		unsigned int code;
		char *name = g_strstrip(names[i]);

		if (!*name)
			continue;
		if (im_parse_key_code(name, &code))
			im_add_post_key(im, code);
		else
			g_warning("Invalid post-conversion-key '%s'; ignoring it", name);
	}
	g_strfreev(names);
}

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

static void im_add_keymap_key(struct bsh_input_method *im,
		uint32_t keycode, const char *action)
{
	g_hash_table_insert(im->keys, GINT_TO_POINTER(keycode),
			(gpointer) action);
}

static void im_load_keymap(struct bsh_input_method *im)
{
	if(im->keys) g_hash_table_unref(im->keys);
	im->keys = g_hash_table_new(g_direct_hash, g_direct_equal);

	im_add_keymap_key(im, KEY_1, "d;\ntz:()$%{|}[\\]+~#`\ntn_1\nt:.,!?1/_-*&@:=<>\"';");
	im_add_keymap_key(im, KEY_2, "d;\ntn_2\ntu:ABC2\nt:abc2");
	im_add_keymap_key(im, KEY_3, "d;\ntn_3\ntu:DEF3\nt:def3");
	im_add_keymap_key(im, KEY_4, "d;\ntn_4\ntu:GHI4\nt:ghi4");
	im_add_keymap_key(im, KEY_5, "d;\nz^v.\ntn_5\ntu:JKL5\nt:jkl5");
	im_add_keymap_key(im, KEY_6, "d;\ntn_6\ntu:MNO6\nt:mno6");
	im_add_keymap_key(im, KEY_7, "d;\ntn_7\ntu:PQRS7\nt:pqrs7");
	im_add_keymap_key(im, KEY_8, "d;\ntn_8\ntu:TUV8\nt:tuv8");
	im_add_keymap_key(im, KEY_9, "d;\ntn_9\ntu:WXYZ9\nt:wxyz9");
	im_add_keymap_key(im, KEY_0, "d:\ntn_0\nt: 0");


	/* Shortcuts */
	im_add_keymap_key(im, KEY_NUMERIC_STAR, "+z");
	im_add_keymap_key(im, KEY_NUMERIC_STAR | RELEASE_KEY, "-z");
	im_add_keymap_key(im, KEY_UP, "z/s.\nvY-.");
	im_add_keymap_key(im, KEY_UP | RELEASE_KEY, "vY0.");
	im_add_keymap_key(im, KEY_DOWN, "z/h.\nvY+.");
	im_add_keymap_key(im, KEY_DOWN | RELEASE_KEY, "vY0.");
	im_add_keymap_key(im, KEY_LEFT, "vX-.");
	im_add_keymap_key(im, KEY_LEFT | RELEASE_KEY, "vX0.");
	im_add_keymap_key(im, KEY_RIGHT, "vX+.");
	im_add_keymap_key(im, KEY_RIGHT | RELEASE_KEY, "vX0.");
	im_add_keymap_key(im, KEY_ENTER, "vMl1.");
	im_add_keymap_key(im, KEY_ENTER | RELEASE_KEY, "vMl0.");
	im_add_keymap_key(im, KEY_MENU, "/o.");

	/* Extra shortcuts for non-phone environments */
	im_add_keymap_key(im, KEY_LEFTALT, "+z");
	im_add_keymap_key(im, KEY_LEFTALT | RELEASE_KEY, "-z");
	im_add_keymap_key(im, KEY_SPACE, "ztd-d;\nzt+d;");
	im_add_keymap_key(im, KEY_RIGHTALT, "ztd-d.\nzta-a+u.\nztu-u+n.\nztn-n.\nzth-h+k.\nztk-k+a.\nzt+h.");
	im_add_keymap_key(im, KEY_COMPOSE, "/o.");
}

static void im_commit(struct bsh_input_method *im)
{
	BshShell *shell = bsh_shell_get_default();

	g_debug("im_commit");
	zwp_input_method_v2_commit(im->input_method, im->serial);
	wl_display_flush(shell->disp);
}

static void im_commit_text(struct bsh_input_method *im, const char *text)
{
	/* Text can be sensitive; do not log input contents. */
	if (im->have_surrounding)
		im_text_edit_insert(&im->edit, text, im->conversion_commit);
	zwp_input_method_v2_commit_string(im->input_method, text);
}

static void im_commit_pending(struct bsh_input_method *im)
{
	char commit[6] = {};
	if(!im->current_char) return;
	g_unichar_to_utf8(g_utf8_get_char(im->current_char), commit);
	im_commit_text(im, commit);
	im->next_state &= ~IM_FLAG_PENDING_AFFECTS_CASE;
	im->current_char = im->current_chars = NULL;
}

static void im_remove_preedit(struct bsh_input_method *im)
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

static void im_kana_fix_pending(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	if (k->kana_timeout)
		g_source_remove(k->kana_timeout);
	k->kana_timeout = 0;
	k->kana_key = 0;
	k->kana_index = 0;
}

static gboolean im_kana_timeout(gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_kana *k = im->kana;

	/* Fix the tap, but keep the entire reading in preedit. */
	k->kana_timeout = 0;
	k->kana_key = 0;
	k->kana_index = 0;
	return G_SOURCE_REMOVE;
}

static void im_candidate_free(gpointer data)
{
	struct im_candidate *candidate = data;

	g_free(candidate->text);
	g_free(candidate);
}

/* Keep the engine's original index when duplicates are removed. */
static void im_candidate_add(GPtrArray *list, char *text, int anthy_index)
{
	struct im_candidate *candidate;

	for (unsigned int i = 0; i < list->len; i++) {
		candidate = g_ptr_array_index(list, i);
		if (g_str_equal(candidate->text, text)) {
			g_free(text);
			return;
		}
	}
	candidate = g_new0(struct im_candidate, 1);
	candidate->text = text;
	candidate->anthy_index = anthy_index;
	g_ptr_array_add(list, candidate);
}

static void im_candidates_hide(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	if (k->candidate_idle)
		g_source_remove(k->candidate_idle);
	k->candidate_idle = 0;
	g_clear_pointer(&k->candidate_window, bDestroyWindow);
}

static void im_prediction_cancel(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	if (k->prediction_timeout)
		g_source_remove(k->prediction_timeout);
	k->prediction_timeout = 0;
	k->prediction_active = false;
	if (!k->segments) {
		g_clear_pointer(&k->candidates, g_ptr_array_unref);
		im_candidates_hide(im);
	}
}

static void im_kana_stop_conversion(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	im_prediction_cancel(im);
	im_candidates_hide(im);
	g_clear_pointer(&k->candidates, g_ptr_array_unref);
	g_clear_pointer(&k->segments, g_ptr_array_unref);
	g_clear_pointer(&k->post_candidates, g_ptr_array_unref);
	g_clear_pointer(&k->selected, g_free);
	k->segment = 0;
	k->candidate_cursor = 0;
	k->post_cursor = 0;
	if (k->anthy)
		anthy_reset_context(k->anthy);
}

static void im_kana_reset(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	im_kana_fix_pending(im);
	im_kana_stop_conversion(im);
	g_string_truncate(k->reading, 0);
	g_array_set_size(k->kana_taps, 0);
}

static char *im_kana_text(struct bsh_input_method *im, int *begin, int *end)
{
	struct im_kana *k = im->kana;
	GString *text = g_string_new(NULL);

	if (k->prediction_active || (k->segments && k->segment == k->segments->len)) {
		struct im_candidate *candidate = g_ptr_array_index(k->candidates, k->candidate_cursor);
		g_string_append(text, candidate->text);
		*begin = 0;
		*end = text->len;
	} else if (k->segments) {
		for (unsigned int i = 0; i < k->segments->len; i++) {
			if (i == k->segment)
				*begin = text->len;
			g_string_append(text, g_ptr_array_index(k->segments, i));
			if (i == k->segment)
				*end = text->len;
		}
	} else {
		/* Keep a hiragana reading for Anthy, even in katakana mode. */
		for (const char *p = k->reading->str; *p; p = g_utf8_next_char(p)) {
			gunichar ch = g_utf8_get_char(p);
			if ((im->next_state & IM_FLAG_KATAKANA) &&
					ch >= 0x3041 && ch <= 0x3096)
				ch += 0x60;
			g_string_append_unichar(text, ch);
		}
		*begin = *end = text->len;
	}
	return g_string_free(text, FALSE);
}

static char *im_anthy_candidate(struct bsh_input_method *im, int segment, int candidate)
{
	struct im_kana *k = im->kana;
	int length = anthy_get_segment(k->anthy, segment, candidate, NULL, 0);
	char *text;

	if (length < 0 || length > MAX_PREEDIT_BYTES)
		return NULL;
	text = g_malloc0(length + 1);
	if (anthy_get_segment(k->anthy, segment, candidate, text, length + 1) < 0 ||
			!g_utf8_validate(text, -1, NULL)) {
		g_free(text);
		return NULL;
	}
	return text;
}

static char *im_katakana(const char *reading)
{
	GString *text = g_string_new(NULL);

	for (const char *p = reading; *p; p = g_utf8_next_char(p)) {
		gunichar ch = g_utf8_get_char(p);
		if (ch >= 0x3041 && ch <= 0x3096)
			ch += 0x60;
		g_string_append_unichar(text, ch);
	}
	return g_string_free(text, FALSE);
}

static char *im_halfwidth_katakana(const char *katakana)
{
	/* Full-width equivalents of U+FF61 through U+FF9D, in that order. */
	static const char *wide = "。「」、・ヲァィゥェォャュョッーアイウエオカキクケコ"
		"サシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワン";
	char *decomposed = g_utf8_normalize(katakana, -1, G_NORMALIZE_NFD);
	GString *text = g_string_new(NULL);

	for (const char *p = decomposed; *p; p = g_utf8_next_char(p)) {
		gunichar ch = g_utf8_get_char(p);
		unsigned int index = 0;
		if (ch == 0x3099)
			ch = 0xff9e;
		else if (ch == 0x309a)
			ch = 0xff9f;
		else {
			/* These small kana have no small half-width equivalent. */
			if (ch == 0x30f5) ch = 0x30ab;
			if (ch == 0x30f6) ch = 0x30b1;
			if (ch == 0x30ee) ch = 0x30ef;
			for (const char *q = wide; *q; q = g_utf8_next_char(q), index++) {
				if (g_utf8_get_char(q) == ch) {
					ch = 0xff61 + index;
					break;
				}
			}
		}
		g_string_append_unichar(text, ch);
	}
	g_free(decomposed);
	return g_string_free(text, FALSE);
}

static GPtrArray *im_kana_post_candidates(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	GPtrArray *list = g_ptr_array_new_with_free_func(im_candidate_free);
	GString *digits = g_string_new(NULL), *wide_digits = g_string_new(NULL);
	GString *latin = g_string_new(NULL);
	char *katakana = im_katakana(k->reading->str);

	for (unsigned int i = 0; i < k->kana_taps->len; i++) {
		struct im_kana_tap *tap = &g_array_index(k->kana_taps, struct im_kana_tap, i);
		const char *action = g_hash_table_lookup(im->keys, GUINT_TO_POINTER(tap->key));
		const char *chars = strstr(action, "\nt:") + 3;
		unsigned int length = g_utf8_strlen(chars, strcspn(chars, "\n"));
		int digit = tap->key == KEY_0 ? 0 : tap->key - KEY_1 + 1;

		g_string_append_c(digits, '0' + digit);
		g_string_append_unichar(wide_digits, 0xff10 + digit);
		g_string_append_unichar(latin, g_utf8_get_char(g_utf8_offset_to_pointer(chars,
				(tap->count - 1) % length)));
	}
	im_candidate_add(list, g_string_free(digits, FALSE), -1);
	im_candidate_add(list, g_string_free(wide_digits, FALSE), -2);
	im_candidate_add(list, g_strdup(latin->str), -3);
	im_candidate_add(list, g_utf8_strup(latin->str, -1), -4);
	g_string_free(latin, TRUE);
	im_candidate_add(list, g_strdup(katakana), -5);
	im_candidate_add(list, im_halfwidth_katakana(katakana), -6);
	im_candidate_add(list, g_strdup(k->reading->str), -7);
	g_free(katakana);
	return list;
}

static bool im_kana_load_candidates(struct bsh_input_method *im, int segment)
{
	struct im_kana *k = im->kana;
	struct anthy_segment_stat stat;
	GPtrArray *candidates;
	unsigned int cursor = 0;

	candidates = g_ptr_array_new_with_free_func(im_candidate_free);
	if (segment < k->segments->len) {
		if (anthy_get_segment_stat(k->anthy, segment, &stat) < 0 || stat.nr_candidate <= 0) {
			g_ptr_array_unref(candidates);
			return false;
		}
		for (int i = 0; i < stat.nr_candidate; i++) {
			char *text = im_anthy_candidate(im, segment, i);
			if (!text) {
				g_ptr_array_unref(candidates);
				return false;
			}
			im_candidate_add(candidates, text, i);
		}
	}
	if (k->segments->len == 1 || segment == k->segments->len) {
		for (unsigned int i = 0; i < k->post_candidates->len; i++) {
			struct im_candidate *candidate = g_ptr_array_index(k->post_candidates, i);
			im_candidate_add(candidates, g_strdup(candidate->text), candidate->anthy_index);
		}
	}
	if (k->segment == k->segments->len)
		k->post_cursor = k->candidate_cursor;
	if (segment == k->segments->len)
		cursor = MIN(k->post_cursor, candidates->len - 1);
	else {
		for (unsigned int i = 0; i < candidates->len; i++) {
			struct im_candidate *candidate = g_ptr_array_index(candidates, i);
			if (candidate->anthy_index == k->selected[segment])
				cursor = i;
		}
	}
	g_clear_pointer(&k->candidates, g_ptr_array_unref);
	k->candidates = candidates;
	k->segment = segment;
	k->candidate_cursor = cursor;
	return true;
}

static void im_candidate_draw_text(bWindow *wnd, const char *text, int y, int size,
		const char *extra)
{
	PangoLayout *layout = pango_cairo_create_layout(wnd->renderer);
	PangoFontDescription *font = pango_font_description_from_string("Noto Sans CJK JP");

	pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
	pango_layout_set_font_description(layout, font);
	pango_layout_set_single_paragraph_mode(layout, TRUE);
	pango_layout_set_text(layout, text, -1);
	if (extra) {
		int width;
		char *combined = g_strdup_printf("%s  %s", text, extra);
		pango_layout_set_text(layout, combined, -1);
		pango_layout_get_pixel_size(layout, &width, NULL);
		if (width > wnd->width - 16)
			pango_layout_set_text(layout, text, -1);
		g_free(combined);
	}
	pango_layout_set_width(layout, MAX(1, wnd->width - 16) * PANGO_SCALE);
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	cairo_move_to(wnd->renderer, 8, y);
	pango_cairo_show_layout(wnd->renderer, layout);
	pango_font_description_free(font);
	g_object_unref(layout);
}

static int im_candidates_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_kana *k = im->kana;
	bWindow *wnd = k->candidate_window;
	cairo_t *cr = wnd->renderer;
	int selected = k->candidate_cursor;
	int first = selected / 3 * 3;
	const char *hint;
	char *header;

	if (!k->segments) {
		header = g_strdup_printf("予測 %d/%u", selected + 1, k->candidates->len);
		hint = k->prediction_active ? "↑↓ 予測  決定 確定  クリア 削除" : "↑ 予測を選択  ↓ 変換";
	} else if (k->segment == k->segments->len) {
		header = g_strdup_printf("全体 後変換  候補 %d/%u", selected + 1, k->candidates->len);
		hint = k->segments->len ? "↑↓ 候補  ← 文節  決定 確定" : "↑↓ 候補  決定 確定";
	} else {
		header = g_strdup_printf("文節 %d/%u   候補 %d/%u",
				k->segment + 1, k->segments->len, selected + 1, k->candidates->len);
		hint = k->segments->len > 1 ? "↑↓ 候補  ←→ 文節/全体" : "↑↓ 候補  決定 確定";
	}

	cairo_set_source_rgb(cr, 0.08, 0.08, 0.08);
	cairo_paint(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	im_candidate_draw_text(wnd, header, 0, 12, NULL);
	g_free(header);
	for (int row = 0; row < 3 && first + row < k->candidates->len; row++) {
		int index = first + row;
		int y = 20 + row * 24;
		struct im_candidate *candidate = g_ptr_array_index(k->candidates, index);
		char *text = g_strdup_printf("%d  %s", index + 1,
			(im->content_hint & ZWP_TEXT_INPUT_V3_CONTENT_HINT_HIDDEN_TEXT) ? "●●●" : candidate->text);
		if (index == selected && (k->segments || k->prediction_active)) {
			cairo_set_source_rgb(cr, 0.2, 0.35, 0.65);
			cairo_rectangle(cr, 0, y, wnd->width, 24);
			cairo_fill(cr);
		}
		cairo_set_source_rgb(cr, 1, 1, 1);
		im_candidate_draw_text(wnd, text, y, 16, NULL);
		g_free(text);
	}
	cairo_set_source_rgb(cr, 0.8, 0.8, 0.8);
	im_candidate_draw_text(wnd, hint, 94, 12, k->reading->len ? im->post_key_hint : NULL);
	return 1;
}

static gboolean im_candidates_show(gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_kana *k = im->kana;
	bWindow *wnd;

	k->candidate_idle = 0;
	k->candidate_creating = true;
	/* Layer window creation dispatches Wayland events; composition may change. */
	wnd = bCreateLayerWindow("bananui-shell candidates",
			NULL, 0, 112, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
			0, 0, 0, 0,
			ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 112, 0);
	k->candidate_creating = false;
	if (!wnd) {
		g_warning("Could not create candidate window");
		return G_SOURCE_REMOVE;
	}
	if (!k->candidates || !k->candidates->len) {
		bDestroyWindow(wnd);
		return G_SOURCE_REMOVE;
	}
	k->candidate_window = wnd;
	bRegisterEventHandler(&wnd->redraw, im_candidates_render, im);
	bRequestFrame(wnd);
	return G_SOURCE_REMOVE;
}

static void im_kana_update(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	int begin = 0, end = 0;
	char *text = im_kana_text(im, &begin, &end);

	if (strlen(text) > MAX_PREEDIT_BYTES) {
		/* Never send an oversized Wayland string or lose the original reading. */
		im_kana_stop_conversion(im);
		g_free(text);
		text = im_kana_text(im, &begin, &end);
	}
	zwp_input_method_v2_set_preedit_string(im->input_method, text, begin, end);
	g_free(text);
	im_commit(im);

	if (!k->candidates || !k->candidates->len)
		return;
	if (k->candidate_window)
		bRequestFrame(k->candidate_window);
	else if (!k->candidate_idle && !k->candidate_creating)
		k->candidate_idle = g_idle_add(im_candidates_show, im);
}

static bool im_handle_post_key(struct bsh_input_method *im, uint32_t key, uint32_t action_key)
{
	struct im_kana *k = im->kana;
	if (!(im->next_state & IM_FLAG_EDITING) || !(im->next_state & IM_FLAG_KANA) ||
			(im->next_state & IM_FLAG_DISABLED) || !k->reading->len)
		return false;
	if (!(key <= KEY_MAX && im->post_keys[key]) &&
			!(action_key <= KEY_MAX && im->post_keys[action_key]))
		return false;
	im_kana_fix_pending(im);
	if (k->segments && k->segment == k->segments->len) {
		k->candidate_cursor = (k->candidate_cursor + 1) % k->candidates->len;
	} else {
		/* Retain the original reading and tap history, discarding engine choices.
		 * An empty segment array denotes the standalone whole-reading list. */
		im_kana_stop_conversion(im);
		k->segments = g_ptr_array_new_with_free_func(g_free);
		k->candidates = im_kana_post_candidates(im);
	}
	im_kana_update(im);
	return true;
}

static bool im_anthy_ensure_context(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	if (!k->anthy_initialized) {
		if (anthy_init() < 0) {
			g_warning("Could not initialize Anthy; kana input remains available");
			return false;
		}
		k->anthy_initialized = true;
	}
	if (!k->anthy) {
		k->anthy = anthy_create_context();
		if (!k->anthy)
			return false;
		if (anthy_context_set_encoding(k->anthy, ANTHY_UTF8_ENCODING) < 0) {
			anthy_release_context(k->anthy);
			k->anthy = NULL;
			return false;
		}
	}
	return true;
}

static gboolean im_prediction_update(gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_kana *k = im->kana;
	struct anthy_prediction_stat stat;
	GPtrArray *candidates;

	k->prediction_timeout = 0;
	if (!input_dialog_predictions_allowed() || !k->reading->len || k->segments || k->prediction_active ||
			!(im->next_state & IM_FLAG_EDITING) || !(im->next_state & IM_FLAG_KANA) ||
			(im->next_state & (IM_FLAG_DISABLED | IM_FLAG_VIRTUAL_POINTER | IM_FLAG('z'))))
		return G_SOURCE_REMOVE;
	if (!im_anthy_ensure_context(im) ||
			anthy_set_prediction_string(k->anthy, k->reading->str) < 0 ||
			anthy_get_prediction_stat(k->anthy, &stat) < 0)
		return G_SOURCE_REMOVE;
	candidates = g_ptr_array_new_with_free_func(im_candidate_free);
	for (int i = 0; i < MIN(stat.nr_prediction, MAX_PREDICTIONS); i++) {
		int length = anthy_get_prediction(k->anthy, i, NULL, 0);
		char *text;

		if (length <= 0 || length > MAX_PREEDIT_BYTES)
			continue;
		text = g_malloc0(length + 1);
		if (anthy_get_prediction(k->anthy, i, text, length + 1) < 0 ||
				!g_utf8_validate(text, -1, NULL)) {
			g_free(text);
			continue;
		}
		im_candidate_add(candidates, text, i);
	}
	if (!candidates->len) {
		g_ptr_array_unref(candidates);
		return G_SOURCE_REMOVE;
	}
	g_clear_pointer(&k->candidates, g_ptr_array_unref);
	k->candidates = candidates;
	k->candidate_cursor = 0;
	im_kana_update(im);
	return G_SOURCE_REMOVE;
}

static void im_kana_reading_changed(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	/* Do not let a stale prefix be selected or a pending query replace conversion. */
	im_prediction_cancel(im);
	if (k->reading->len)
		k->prediction_timeout = g_timeout_add(PREDICTION_TIMEOUT_MS, im_prediction_update, im);
	im_kana_update(im);
}

static void im_kana_commit(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	int begin = 0, end = 0;
	char *text;

	if (!k->reading->len)
		return;
	text = im_kana_text(im, &begin, &end);
	im_remove_preedit(im);
	/* One engine segment is one deletion phrase; send one standard commit
	 * transaction per segment, since commit_string replaces a pending string. */
	if (k->segments && k->segment < k->segments->len && !k->prediction_active) {
		im->conversion_commit = true;
		for (guint i = 0; i < k->segments->len; i++) {
			im_commit_text(im, g_ptr_array_index(k->segments, i));
			im_commit(im);
		}
		im->conversion_commit = false;
	} else {
		im->conversion_commit = k->prediction_active || k->segments != NULL;
		im_commit_text(im, text);
		im->conversion_commit = false;
	}
	g_free(text);
	if (k->prediction_active && !(im->content_hint & ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA)) {
		struct im_candidate *candidate = g_ptr_array_index(k->candidates, k->candidate_cursor);
		if (anthy_commit_prediction(k->anthy, candidate->anthy_index) < 0)
			g_warning("Could not learn committed prediction");
	} else if (!(im->content_hint & ZWP_TEXT_INPUT_V3_CONTENT_HINT_SENSITIVE_DATA) &&
	           k->segments && k->segment < k->segments->len) {
		/* Anthy 0.4 learns prediction history when the final segment is committed.
		 * Generated whole-reading candidates have no corresponding engine index. */
		for (unsigned int i = 0; i < k->segments->len; i++) {
			if (k->selected[i] >= 0 && anthy_commit_segment(k->anthy, i, k->selected[i]) < 0)
				g_warning("Could not learn committed segment %u", i);
		}
	}
	im_kana_reset(im);
	im_commit(im);
}

static void im_kana_convert(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	struct anthy_conv_stat stat;

	im_kana_fix_pending(im);
	im_prediction_cancel(im);
	if (!im_anthy_ensure_context(im))
		goto failed;
	if (anthy_set_string(k->anthy, k->reading->str) < 0 ||
			anthy_get_stat(k->anthy, &stat) < 0 || stat.nr_segment <= 0)
		goto failed;
	k->segments = g_ptr_array_new_with_free_func(g_free);
	k->post_candidates = im_kana_post_candidates(im);
	k->selected = g_new0(int, stat.nr_segment);
	for (int i = 0; i < stat.nr_segment; i++) {
		char *text = im_anthy_candidate(im, i, 0);
		if (!text)
			goto failed;
		g_ptr_array_add(k->segments, text);
	}
	if (!im_kana_load_candidates(im, 0))
		goto failed;
	im_kana_update(im);
	return;

failed:
	g_warning("Anthy conversion failed; keeping the kana reading");
	im_kana_stop_conversion(im);
}

static void im_kana_delete_last(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	char *last = g_utf8_find_prev_char(k->reading->str,
			k->reading->str + k->reading->len);
	if (last)
		g_string_truncate(k->reading, last - k->reading->str);
	if (last && k->kana_taps->len)
		g_array_set_size(k->kana_taps, k->kana_taps->len - 1);
}

static void im_kana_variant(struct bsh_input_method *im)
{
	struct im_kana *k = im->kana;
	static const char *variants[] = {
		"あぁ", "いぃ", "うぅゔ", "えぇ", "おぉ",
		"かがゕ", "きぎ", "くぐ", "けげゖ", "こご",
		"さざ", "しじ", "すず", "せぜ", "そぞ",
		"ただ", "ちぢ", "つっづ", "てで", "とど",
		"はばぱ", "ひびぴ", "ふぶぷ", "へべぺ", "ほぼぽ",
		"やゃ", "ゆゅ", "よょ", "わゎ",
	};
	const char *last;
	gunichar ch;

	im_kana_fix_pending(im);
	last = g_utf8_find_prev_char(k->reading->str, k->reading->str + k->reading->len);
	if (!last)
		return;
	ch = g_utf8_get_char(last);
	for (unsigned int i = 0; i < G_N_ELEMENTS(variants); i++) {
		for (const char *p = variants[i]; *p; p = g_utf8_next_char(p)) {
			if (g_utf8_get_char(p) == ch) {
				p = g_utf8_next_char(p);
				if (!*p)
					p = variants[i];
				/* Do not log input characters. */
				/* A variant changes the glyph, not the digit or tap count. */
				g_string_truncate(k->reading, last - k->reading->str);
				g_string_append_unichar(k->reading, g_utf8_get_char(p));
				return;
			}
		}
	}
}

/* Matching keyups are swallowed by the grab handler; handle orphan * keyups too. */
static bool im_handle_kana_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_kana *k = im->kana;
	static const char *kana[] = {
		"わをんゎー", "あいうえおぁぃぅぇぉ", "かきくけこ", "さしすせそ",
		"たちつてとっ", "なにぬねの", "はひふへほ", "まみむめも",
		"やゆよゃゅょ", "らりるれろ",
	};
	int digit = key == KEY_0 ? 0 : key >= KEY_1 && key <= KEY_9 ? key - KEY_1 + 1 : -1;

	if (!(im->next_state & IM_FLAG_EDITING) || !(im->next_state & IM_FLAG_KANA) ||
			(im->next_state & IM_FLAG_DISABLED))
		return false;
	if (im->next_state & IM_FLAG_VIRTUAL_POINTER) {
		if (down)
			im_kana_commit(im);
		return false;
	}
	/* In kana mode * belongs entirely to composition, even with a shortcut
	 * modifier set. Its release must never execute the legacy -z binding. */
	if (key == KEY_NUMERIC_STAR) {
		if (down) {
			if (k->segments)
				im_kana_stop_conversion(im);
			im_kana_variant(im);
			im_kana_reading_changed(im);
		}
		return true;
	}
	if (!down)
		return false;
	if (im->next_state & IM_FLAG('z')) {
		im_kana_commit(im);
		return false;
	}
	if (key == KEY_NUMERIC_POUND && k->segments)
		return true;
	if (key == KEY_NUMERIC_POUND && k->reading->len && k->kana_taps->len) {
		struct im_kana_tap tap = g_array_index(k->kana_taps, struct im_kana_tap, k->kana_taps->len - 1);
		int d = tap.key == KEY_0 ? 0 : tap.key - KEY_1 + 1;
		const char *cycle = kana[d];
		const char *current = g_utf8_offset_to_pointer(cycle, (tap.count - 1) % g_utf8_strlen(cycle, -1));
		const char *previous = im_cycle_previous(cycle, current);
		im_kana_fix_pending(im);
		im_kana_delete_last(im);
		g_string_append_unichar(k->reading, g_utf8_get_char(previous));
		tap.count = g_utf8_pointer_to_offset(cycle, previous) + 1;
		g_array_append_val(k->kana_taps, tap);
		k->kana_key = tap.key;
		k->kana_index = tap.count - 1;
		k->kana_timeout = g_timeout_add(KANA_TIMEOUT_MS, im_kana_timeout, im);
		im_kana_reading_changed(im);
		return true;
	}

	if (k->prediction_active) {
		if (key == KEY_UP || key == KEY_DOWN) {
			k->candidate_cursor = (k->candidate_cursor + k->candidates->len +
					(key == KEY_DOWN ? 1 : -1)) % k->candidates->len;
			im_kana_update(im);
			return true;
		}
		if (key == KEY_BACKSPACE || key == KEY_LEFT || key == KEY_RIGHT) {
			k->prediction_active = false;
			im_kana_update(im);
			return true;
		}
		if (digit < 0) {
			im_kana_commit(im);
			return key == KEY_ENTER;
		}
		/* A digit edits the original reading, without accepting the prediction. */
		k->prediction_active = false;
	}
	if (k->segments) {
		if (key == KEY_UP || key == KEY_DOWN) {
			struct im_candidate *candidate;
			k->candidate_cursor = (k->candidate_cursor + k->candidates->len +
					(key == KEY_DOWN ? 1 : -1)) % k->candidates->len;
			candidate = g_ptr_array_index(k->candidates, k->candidate_cursor);
			if (k->segment < k->segments->len) {
				k->selected[k->segment] = candidate->anthy_index;
				g_free(g_ptr_array_index(k->segments, k->segment));
				g_ptr_array_index(k->segments, k->segment) = g_strdup(candidate->text);
			}
			im_kana_update(im);
			return true;
		}
		if (key == KEY_LEFT || key == KEY_RIGHT) {
			if (!k->segments->len)
				return true;
			/* Multi-segment conversion has one extra, whole-reading list. */
			int last = k->segments->len > 1 ? k->segments->len : k->segments->len - 1;
			int segment = CLAMP(k->segment + (key == KEY_RIGHT ? 1 : -1),
					0, last);
			if (im_kana_load_candidates(im, segment))
				im_kana_update(im);
			return true;
		}
		if (key == KEY_BACKSPACE) {
			im_kana_stop_conversion(im);
			im_kana_reading_changed(im);
			return true;
		}
		/* A new kana starts a fresh reading after committing the conversion. */
		if (digit >= 0)
			im_kana_commit(im);
	}
	if (digit >= 0) {
		unsigned int index = 0;
		gunichar ch;
		if (k->kana_key == key) {
			index = k->kana_index + 1;
			im_kana_delete_last(im);
		}
		im_kana_fix_pending(im);
		ch = g_utf8_get_char(g_utf8_offset_to_pointer(kana[digit],
				index % g_utf8_strlen(kana[digit], -1)));
		if (k->reading->len + g_unichar_to_utf8(ch, NULL) <= MAX_READING_BYTES) {
			struct im_kana_tap tap = { key, index + 1 };
			g_string_append_unichar(k->reading, ch);
			g_array_append_val(k->kana_taps, tap);
			k->kana_key = key;
			k->kana_index = index;
			k->kana_timeout = g_timeout_add(KANA_TIMEOUT_MS, im_kana_timeout, im);
		}
		im_kana_reading_changed(im);
		return true;
	}
	if (k->reading->len) {
		if (key == KEY_UP && k->candidates && k->candidates->len) {
			im_kana_fix_pending(im);
			k->prediction_active = true;
			k->candidate_cursor = 0;
			im_kana_update(im);
			return true;
		}
		if (key == KEY_DOWN) {
			im_kana_convert(im);
			return true;
		}
		if (key == KEY_BACKSPACE) {
			im_kana_fix_pending(im);
			im_kana_delete_last(im);
			im_kana_reading_changed(im);
			return true;
		}
		if (key == KEY_RIGHT && !k->segments) {
			im_kana_fix_pending(im);
			return true;
		}
		im_kana_commit(im);
		if (key == KEY_ENTER)
			return true;
	}
	return false;
}

static bool im_kana_composing(struct bsh_input_method *im)
{
	return im->kana->reading->len;
}

/* The clear key while composing: drop the last kana, or the whole reading. */
static void im_kana_clear(struct bsh_input_method *im, bool phrase)
{
	/* Conversion cancellation retains the reading for a character deletion. */
	im_kana_stop_conversion(im);
	im_kana_fix_pending(im);
	if (phrase)
		im_kana_reset(im);
	else
		im_kana_delete_last(im);
	im_kana_reading_changed(im);
}

/* The mail and browser keys page through the candidates while there are any. */
static bool im_kana_page_key(struct bsh_input_method *im, bool next, bool down)
{
	struct im_kana *k = im->kana;
	if (!k->candidates || !k->candidates->len)
		return false;
	if (down) {
		k->candidate_cursor = im_page_move(k->candidate_cursor, k->candidates->len, 3, next);
		if (k->segments && k->segment < k->segments->len) {
			struct im_candidate *candidate = g_ptr_array_index(k->candidates, k->candidate_cursor);
			k->selected[k->segment] = candidate->anthy_index;
			g_free(g_ptr_array_index(k->segments, k->segment));
			g_ptr_array_index(k->segments, k->segment) = g_strdup(candidate->text);
		} else if (k->reading->len) k->prediction_active = true;
		im_kana_update(im);
	}
	return true;
}

static struct im_kana *im_kana_new(void)
{
	struct im_kana *kana = g_new0(struct im_kana, 1);

	kana->reading = g_string_new(NULL);
	kana->kana_taps = g_array_new(FALSE, FALSE, sizeof(struct im_kana_tap));
	return kana;
}

static struct im_clear *im_clear_new(void)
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

static void im_clear_cancel(struct bsh_input_method *im)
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
static void im_clear_focus(struct bsh_input_method *im)
{
	im->clear->delete_by_key = false;
	im_delete_check_stop(im);
}

/* The app reported its text: the first report after a deletion, unchanged, means the
 * deletion was ignored. */
static void im_clear_surrounding(struct bsh_input_method *im, const char *text, uint32_t cursor)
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

static bool im_editing_key(struct bsh_input_method *im, uint32_t key, bool down)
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

static struct im_pointer *im_pointer_new(void)
{
	return g_new0(struct im_pointer, 1);
}

static gboolean vp_move_handler(gpointer user_data)
{
	BshShell *shell = bsh_shell_get_default();
	struct im_pointer *pointer = user_data;

	if (!pointer->virtual_pointer)
		return G_SOURCE_REMOVE;

	zwlr_virtual_pointer_v1_motion(pointer->virtual_pointer,
				       pointer->move_timestamp,
				       pointer->move_x * 1000,
				       pointer->move_y * 1000);
	zwlr_virtual_pointer_v1_frame(pointer->virtual_pointer);
	wl_display_flush(shell->disp);
	pointer->move_timestamp += 50;

	return G_SOURCE_CONTINUE;
}

static void vp_move_reschedule(struct im_pointer *pointer)
{
	if (!pointer->move_x && !pointer->move_y && pointer->move_timeout) {
		g_source_remove(pointer->move_timeout);
		pointer->move_timeout = 0;
	} else if (!pointer->move_timeout && (pointer->move_x || pointer->move_y)) {
		pointer->move_timeout = g_timeout_add(50, vp_move_handler, pointer);
	}
}

static void vp_move_x(struct im_pointer *pointer, uint32_t time, int d)
{
	pointer->move_x = d;
	pointer->move_timestamp = time;
	vp_move_reschedule(pointer);
}

static void vp_move_y(struct im_pointer *pointer, uint32_t time, int d)
{
	pointer->move_y = d;
	pointer->move_timestamp = time;
	vp_move_reschedule(pointer);
}

static void vp_button(struct im_pointer *pointer, uint32_t time, uint32_t code, int pressed)
{
	BshShell *shell = bsh_shell_get_default();

	if (!pointer->virtual_pointer)
		return;

	zwlr_virtual_pointer_v1_button(pointer->virtual_pointer,
				       time, code, pressed
				       ? WL_POINTER_BUTTON_STATE_PRESSED
				       : WL_POINTER_BUTTON_STATE_RELEASED);
	zwlr_virtual_pointer_v1_frame(pointer->virtual_pointer);
	wl_display_flush(shell->disp);
}

static void vp_enable(struct im_pointer *pointer)
{
	BshWayland *wl = bsh_wayland_get_default();
	if (pointer->virtual_pointer)
		return;
	pointer->virtual_pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(
			bsh_wayland_get_zwlr_virtual_pointer_manager_v1(wl),
			bsh_wayland_get_wl_seat(wl));
}

static void vp_disable(struct im_pointer *pointer)
{
	g_clear_pointer(&pointer->virtual_pointer, zwlr_virtual_pointer_v1_destroy);
}

static void im_go_home(gpointer data)
{
	bsh_app_launch_cancel();
	if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()))
		return;
	BshShell *shell = bsh_shell_get_default();
	bsh_dialer_hide(shell->dialer);
	/* Home only shows the standby; the apps keep running (F3 switches to them). */
	homescreen_show(shell->homescreen);
}

/* The end key: close only the app in front and show the standby at once, without
 * waiting for the app to exit; the other apps keep running (F3 switches to them). */
static void im_end_app(gpointer data)
{
	BshShell *shell = bsh_shell_get_default();

	bsh_app_launch_cancel();
	if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()))
		return;
	if (bsh_dialer_visible(shell->dialer)) {
		bsh_dialer_hide(shell->dialer);
		return;
	}
	if (!homescreen_visible(shell->homescreen))
		window_manager_close_focused(shell->window_manager);
	homescreen_show(shell->homescreen);
}

static struct im_menus *im_menus_new(void)
{
	return g_new0(struct im_menus, 1);
}

/* Menu keys are consumed by the input grab; text focus stays with the client. */
/* microMIDP: the dialog a short press of the power (end) key opens over a running
 * Java app. See micromidp_ctl.c; the choices drive micromidp over its control FIFO. */
static int im_mm_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->mm_window;
	/* The digits choose directly; the end key again also ends the app. */
	const char *items[] = { "1 終了", "2 中断", "3 キャンセル" };
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	for (int i = 0; i < 3; i++) {
		if (m->mm_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, i * 32, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, items[i], i * 32 + 4, 16, NULL);
	}
	return 1;
}

static void im_mm_ready(gpointer data)
{
	struct bsh_input_method *im = data;
	im->menus->mm_ready = true;
}

static void im_mm_suspended(gpointer data)
{
	im_go_home(NULL);
}

static void im_mm_close(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	m->mm_ready = false;
	g_clear_pointer(&m->mm_window, bDestroyWindow);
}

static void im_mm_open(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	m->mm_choice = 2;
	m->mm_ready = false;
	m->mm_window = bCreateLayerWindow("bananui micromidp", NULL, 0, 96,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!m->mm_window)
		return;
	bRegisterEventHandler(&m->mm_window->redraw, im_mm_render, im);
	bRequestFrame(m->mm_window);
	mmctl_dialog_start(im_mm_ready, im);
}

static void im_mm_cancel(struct bsh_input_method *im)
{
	im_mm_close(im);
	mmctl_dialog_cancel();
}

/* 0 終了, 1 中断, 2 キャンセル. Ending and cancelling work at any time (exit thaws
 * the VM itself); suspending waits until micromidp has stopped for the dialog. */
static void im_mm_choose(struct bsh_input_method *im, int choice)
{
	if (choice == 1 && !im->menus->mm_ready)
		return;
	im_mm_close(im);
	/* Ending or suspending the Java app goes to the standby: a JAR opened from
	 * データフォルダ ends the folder too, like any content opened from it. */
	if (choice == 0 || choice == 1)
		window_manager_close_opener_of(bsh_shell_get_default()->window_manager, MMCTL_APP_ID);
	if (choice == 0)
		mmctl_dialog_exit();
	else if (choice == 1)
		mmctl_dialog_suspend(im_mm_suspended, im);
	else
		mmctl_dialog_cancel();
}

/* While the dialog is up every key but power belongs to it. */
static bool im_mm_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	if (!down)
		return true;
	if (key == KEY_UP || key == KEY_DOWN) {
		m->mm_choice = (m->mm_choice + (key == KEY_DOWN ? 1 : 2)) % 3;
		bRequestFrame(m->mm_window);
	} else if (key == KEY_BACKSPACE || key == KEY_ESC) {
		im_mm_cancel(im);
	} else if (key >= KEY_1 && key <= KEY_3) {
		im_mm_choose(im, key - KEY_1);
	} else if (key == KEY_ENTER && m->mm_ready) {
		im_mm_choose(im, m->mm_choice);
	}
	return true;
}

/* Whether key is the engraved F1-F3 or side key assigned to action in shell.ini. */
static bool im_shortcut_is(struct bsh_input_method *im, uint32_t key, const char *action)
{
	int i = key >= KEY_F5 && key <= KEY_F7 ? (int)(key - KEY_F5) : key == KEY_CAMERA ? 3 :
		key == KEY_F3 ? 4 : key == KEY_F4 ? 6 : -1;
	return i >= 0 && !g_strcmp0(im->shortcuts->shortcuts[i], action);
}

/* Task switcher: the running apps, numbered, most recently used first. The
 * switcher key again moves down; Enter or a digit switches; Back or EndCall closes. */
#define SWITCH_ROWS 8
static int im_switch_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->switch_window;
	guint n = m->switch_names->len;
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	cairo_set_source_rgb(wnd->renderer, .7, .7, .7);
	im_candidate_draw_text(wnd, n ? "アプリ切替" : "起動中のアプリはありません", 4, 16, NULL);
	int first = m->switch_choice >= SWITCH_ROWS ? m->switch_choice - SWITCH_ROWS + 1 : 0;
	for (int i = first; i < (int)n && i < first + SWITCH_ROWS; i++) {
		int y = (i - first + 1) * 32;
		if (m->switch_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, y, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		g_autofree char *label = i < 9 ?
			g_strdup_printf("%d %s", i + 1, (char *)g_ptr_array_index(m->switch_names, i)) :
			g_strdup_printf("  %s", (char *)g_ptr_array_index(m->switch_names, i));
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, label, y + 4, 16, NULL);
	}
	return 1;
}

static void im_switch_close(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	if (m->switch_timer) {
		g_source_remove(m->switch_timer);
		m->switch_timer = 0;
	}
	g_clear_pointer(&m->switch_window, bDestroyWindow);
	g_clear_pointer(&m->switch_names, g_ptr_array_unref);
}

static gboolean im_switch_timeout(gpointer data)
{
	struct bsh_input_method *im = data;
	im->menus->switch_timer = 0;
	im_switch_close(im);
	return G_SOURCE_REMOVE;
}

static void im_switch_open(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	BshShell *shell = bsh_shell_get_default();
	m->switch_names = window_manager_switcher_names(shell->window_manager);
	guint rows = MAX(1, MIN(m->switch_names->len, SWITCH_ROWS)) + 1;
	/* The first entry is the app in front: start on the one behind it. */
	m->switch_choice = m->switch_names->len > 1 &&
		!homescreen_visible(shell->homescreen) ? 1 : 0;
	m->switch_window = bCreateLayerWindow("bananui switcher", NULL, 0, rows * 32,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!m->switch_window) {
		g_clear_pointer(&m->switch_names, g_ptr_array_unref);
		return;
	}
	bRegisterEventHandler(&m->switch_window->redraw, im_switch_render, im);
	bRequestFrame(m->switch_window);
	if (!m->switch_names->len)
		m->switch_timer = g_timeout_add(1500, im_switch_timeout, im);
}

static void im_switch_choose(struct bsh_input_method *im, int choice)
{
	BshShell *shell = bsh_shell_get_default();
	if (choice < 0 || choice >= (int)im->menus->switch_names->len)
		return;
	im_switch_close(im);
	bsh_app_launch_cancel();
	if (window_manager_switch_to(shell->window_manager, choice) &&
	    homescreen_visible(shell->homescreen))
		homescreen_hide(shell->homescreen);
}

static bool im_switch_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	guint n = m->switch_names->len;
	if (!down)
		return true;
	if (n && (key == KEY_DOWN || im_shortcut_is(im, key, "switcher"))) {
		m->switch_choice = (m->switch_choice + 1) % n;
		bRequestFrame(m->switch_window);
	} else if (n && key == KEY_UP) {
		m->switch_choice = (m->switch_choice + n - 1) % n;
		bRequestFrame(m->switch_window);
	} else if (key >= KEY_1 && key <= KEY_9) {
		im_switch_choose(im, key - KEY_1);
	} else if (key == KEY_ENTER) {
		im_switch_choose(im, m->switch_choice);
	} else if (key == KEY_BACKSPACE || key == KEY_ESC) {
		im_switch_close(im);
	}
	return true;
}

/* feedbackd profiles, as the settings app names them */
static const char *const manner_values[] = { "full", "quiet", "silent" };
static const char *const manner_labels[] = { "通常", "マナー", "サイレント" };

static int im_manner_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->manner_window;
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	cairo_set_source_rgb(wnd->renderer, .7, .7, .7);
	im_candidate_draw_text(wnd, "マナーモード", 4, 16, NULL);
	for (int i = 0; i < 3; i++) {
		int y = (i + 1) * 32;
		if (m->manner_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, y, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		g_autofree char *label = g_strdup_printf("%d %s%s", i + 1, manner_labels[i],
			i == m->manner_current ? "　✓" : "");
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, label, y + 4, 16, NULL);
	}
	return 1;
}

static void im_manner_got(GObject *source, GAsyncResult *result, gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, NULL);
	g_autoptr(GVariant) value = NULL;
	if (!reply || !m->manner_window) return;
	g_variant_get(reply, "(v)", &value);
	if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) return;
	for (int i = 0; i < 3; i++)
		if (g_str_equal(g_variant_get_string(value, NULL), manner_values[i]))
			m->manner_current = m->manner_choice = i;
	bRequestFrame(m->manner_window);
}

static void im_manner_open(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (m->manner_window) {
		/* The side key again moves down, like the switcher key. */
		m->manner_choice = (m->manner_choice + 1) % 3;
		bRequestFrame(m->manner_window);
		g_clear_object(&bus);
		return;
	}
	m->manner_choice = 0;
	m->manner_current = -1;
	m->manner_window = bCreateLayerWindow("bananui manner", NULL, 0, 128,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!m->manner_window) {
		g_clear_object(&bus);
		return;
	}
	bRegisterEventHandler(&m->manner_window->redraw, im_manner_render, im);
	bRequestFrame(m->manner_window);
	if (bus) {
		g_dbus_connection_call(bus, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback",
			"org.freedesktop.DBus.Properties", "Get",
			g_variant_new("(ss)", "org.sigxcpu.Feedback", "Profile"), G_VARIANT_TYPE("(v)"),
			G_DBUS_CALL_FLAGS_NONE, 2000, NULL, im_manner_got, im);
		g_object_unref(bus);
	}
}

static void im_manner_choose(struct bsh_input_method *im, int choice)
{
	g_clear_pointer(&im->menus->manner_window, bDestroyWindow);
	if (choice < 0 || choice > 2) return;
	GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (!bus) return;
	g_dbus_connection_call(bus, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback",
		"org.freedesktop.DBus.Properties", "Set",
		g_variant_new("(ssv)", "org.sigxcpu.Feedback", "Profile",
			g_variant_new_string(manner_values[choice])),
		NULL, G_DBUS_CALL_FLAGS_NONE, 2000, NULL, NULL, NULL);
	g_object_unref(bus);
	g_autofree char *toast = g_strdup_printf("%sにしました", manner_labels[choice]);
	homescreen_toast(bsh_shell_get_default()->homescreen, toast);
}

static bool im_manner_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	if (!down)
		return true;
	if (key == KEY_DOWN || key == KEY_CAMERA) {
		m->manner_choice = (m->manner_choice + 1) % 3;
		bRequestFrame(m->manner_window);
	} else if (key == KEY_UP) {
		m->manner_choice = (m->manner_choice + 2) % 3;
		bRequestFrame(m->manner_window);
	} else if (key >= KEY_1 && key <= KEY_3) {
		im_manner_choose(im, key - KEY_1);
	} else if (key == KEY_ENTER) {
		im_manner_choose(im, m->manner_choice);
	} else if (key == KEY_BACKSPACE || key == KEY_ESC) {
		im_manner_choose(im, -1);
	}
	return true;
}

static int im_power_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->power_window;
	const char *items[] = { "電源を切る", "再起動", "キャンセル" };
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	for (int i = 0; i < 3; i++) {
		if (m->power_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, i * 32, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, items[i], i * 32 + 4, 16, NULL);
	}
	return 1;
}

static gboolean im_power_show(gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	m->power_timer = 0;
	m->power_long = true;
	m->power_choice = 2;
	if (m->mm_window)
		im_mm_cancel(im);
	if (!m->power_window)
		m->power_window = bCreateLayerWindow("bananui power", NULL, 0, 96,
			ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
			ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (m->power_window) {
		bRegisterEventHandler(&m->power_window->redraw, im_power_render, im);
		bRequestFrame(m->power_window);
	}
	return G_SOURCE_REMOVE;
}

static bool im_power_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	if (key == KEY_POWER) {
		if (down && !m->power_down) {
			m->power_down = true;
			m->power_long = false;
			m->power_timer = g_timeout_add(1500, im_power_show, im);
		} else if (!down && m->power_down) {
			m->power_down = false;
			if (m->power_timer) {
				g_source_remove(m->power_timer);
				m->power_timer = 0;
			}
			if (!m->power_long) {
				if (m->switch_window)
					im_switch_close(im);
				else if (m->power_window)
					g_clear_pointer(&m->power_window, bDestroyWindow);
				else if (m->manner_window)
					im_manner_choose(im, -1);
				else if (m->mm_window)
					im_mm_choose(im, 0); /* end key twice: end the app */
				else if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()))
					bsh_cellular_manager_hangup_calls(bsh_cellular_manager_get_default());
				else if (mmctl_dialog_available() &&
						!homescreen_visible(bsh_shell_get_default()->homescreen) &&
						window_manager_focused_app_id_is(
							bsh_shell_get_default()->window_manager, MMCTL_APP_ID))
					im_mm_open(im);
				else
					g_idle_add_once(im_end_app, NULL);
			}
		}
		return true;
	}
	if (m->mm_window)
		return im_mm_key(im, key, down);
	if (m->manner_window)
		return im_manner_key(im, key, down);
	if (m->switch_window)
		return im_switch_key(im, key, down);
	if (!m->power_window)
		return false;
	if (!down)
		return true;
	if (key == KEY_UP || key == KEY_DOWN) {
		m->power_choice = (m->power_choice + (key == KEY_DOWN ? 1 : 2)) % 3;
		bRequestFrame(m->power_window);
	} else if (key == KEY_ENTER || key == KEY_BACKSPACE || key == KEY_ESC) {
		if (key == KEY_ENTER && m->power_choice < 2) {
			const char *request = m->power_choice ? "reboot\n" : "poweroff\n";
			bsh_power_request(request);
		}
		g_clear_pointer(&m->power_window, bDestroyWindow);
	}
	return true;
}

static const char *symbols[] = {
	"!", "\"", "#", "$", "%", "&", "'", "(", ")", "*", "+", ",",
	"-", ".", "/", ":", ";", "<", "=", ">", "?", "@", "[", "\\",
	"]", "^", "_", "`", "{", "|", "}", "~", "…", "※", "☆", "★",
	"、", "。", "「", "」", "・", "ー", "〜", "！", "？", "〒", "♪", "→",
	"(^_^)", "(T_T)", "(^^;)", "m(_ _)m", "(^o^)", "(-_-)",
	"(>_<)", "(笑)", "(泣)", "(・∀・)", "(´∀`)", "＼(^o^)／"
};

static void im_symbols_close(struct bsh_input_method *im)
{
	im->symbols_open = false;
	if (im->symbols_idle) {
		g_source_remove(im->symbols_idle);
		im->symbols_idle = 0;
	}
	g_clear_pointer(&im->symbols_window, bDestroyWindow);
}

static int im_symbols_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	bWindow *wnd = im->symbols_window;
	cairo_t *cr = wnd->renderer;
	int page = im->symbol_cursor / 12;
	char *header = g_strdup_printf("記号 %d/5   クリア 戻る", page + 1);
	cairo_set_source_rgb(cr, .08, .08, .08);
	cairo_paint(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	im_candidate_draw_text(wnd, header, 0, 11, NULL);
	g_free(header);
	for (int i = 0; i < 12; i++) {
		int x = (i % 3) * wnd->width / 3, y = 22 + (i / 3) * 30;
		if (page * 12 + i == im->symbol_cursor) {
			cairo_set_source_rgb(cr, .2, .35, .65);
			cairo_rectangle(cr, x, y, wnd->width / 3, 30);
			cairo_fill(cr);
		}
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_save(cr);
		cairo_rectangle(cr, x, y, wnd->width / 3, 30);
		cairo_clip(cr);
		cairo_translate(cr, x, 0);
		im_candidate_draw_text(wnd, symbols[page * 12 + i], y + 4, page == 4 ? 11 : 16, NULL);
		cairo_restore(cr);
	}
	return 1;
}

static gboolean im_symbols_show(gpointer data)
{
	struct bsh_input_method *im = data;
	im->symbols_idle = 0;
	if (!im->symbols_open) return G_SOURCE_REMOVE;
	bWindow *wnd = bCreateLayerWindow("bananui symbols", NULL, 0, 144,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!im->symbols_open) {
		if (wnd) bDestroyWindow(wnd);
		return G_SOURCE_REMOVE;
	}
	im->symbols_window = wnd;
	if (wnd) {
		bRegisterEventHandler(&wnd->redraw, im_symbols_render, im);
		bRequestFrame(wnd);
	} else im->symbols_open = false;
	return G_SOURCE_REMOVE;
}

static bool im_symbols_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	/* Call controls must remain available while the grid is visible. */
	if (key == KEY_PICKUP_PHONE || key == KEY_POWER) return false;

	if (!im->symbols_open) {
		if (!down || key != KEY_KBD_LCD_MENU1 || !(im->next_state & IM_FLAG_EDITING))
			return false;
		im_kana_commit(im);
		im_remove_preedit(im);
		im_commit_pending(im);
		im_commit(im);
		im->symbols_open = true;
		im->symbol_cursor = 0;
		im->symbols_idle = g_idle_add(im_symbols_show, im);
		return true;
	}
	if (!down) return true;
	int delta = 0;
	switch (key) {
	case KEY_LEFT: delta = -1; break;
	case KEY_RIGHT: delta = 1; break;
	case KEY_UP: delta = -3; break;
	case KEY_DOWN: delta = 3; break;
	case KEY_F3: case KEY_F4:
		im->symbol_cursor = im_page_move(im->symbol_cursor, G_N_ELEMENTS(symbols), 12, key != KEY_F3);
		break;
	case KEY_ENTER:
		im_commit_text(im, symbols[im->symbol_cursor]);
		im_commit(im);
		im_symbols_close(im);
		return true;
	case KEY_BACKSPACE: case KEY_ESC: case KEY_KBD_LCD_MENU1:
		im_symbols_close(im);
		return true;
	default: break;
	}
	im->symbol_cursor = (im->symbol_cursor + G_N_ELEMENTS(symbols) + delta) % G_N_ELEMENTS(symbols);
	if (im->symbols_window) bRequestFrame(im->symbols_window);
	return true;
}

static struct im_shortcuts *im_shortcuts_new(void)
{
	return g_new0(struct im_shortcuts, 1);
}

static void im_load_shortcuts(struct bsh_input_method *im)
{
	struct im_shortcuts *s = im->shortcuts;
	g_autofree char *user = g_build_filename(g_get_user_config_dir(), "bananui", "shell.ini", NULL);
	const char *paths[] = { user, "/etc/bananui/shell.ini" };
	GKeyFile *file = g_key_file_new();
	for (int j = 0; j < SHORTCUTS; j++) g_clear_pointer(&s->shortcuts[j], g_free);
	s->shortcuts[0] = g_strdup("home");
	for (guint i = 0; i < G_N_ELEMENTS(paths); i++) {
		if (!g_key_file_load_from_file(file, paths[i], G_KEY_FILE_NONE, NULL)) continue;
		static const char *const names[SHORTCUTS] = { "user1", "user2", "user3", "side",
			"mail", "mail-long", "browser", "browser-long", "user1-long", "user2-long", "user3-long" };
		static const char *const aliases[SHORTCUTS] = { "f1", "f2", "f3", NULL,
			NULL, NULL, NULL, NULL, "f1-long", "f2-long", "f3-long" };
		for (int j = 0; j < SHORTCUTS; j++) {
			const char *key = names[j];
			char *value = g_key_file_get_string(file, "shortcuts", key, NULL);
			if (!value) value = g_key_file_get_string(file, "keys", key, NULL);
			if (!value && aliases[j]) value = g_key_file_get_string(file, "shortcuts", aliases[j], NULL);
			if (!value && aliases[j]) value = g_key_file_get_string(file, "keys", aliases[j], NULL);
			if (!value) continue;
			g_strstrip(value);
			if (g_str_equal(value, "home") || g_str_equal(value, "none") ||
				g_str_equal(value, "switcher") || g_str_equal(value, "manner") ||
				g_str_equal(value, "record") || g_str_equal(value, "touchpad") ||
				(g_str_has_prefix(value, "launch:") && value[7]) ||
				(g_str_has_prefix(value, "toast:") && value[6]))
				{ g_free(s->shortcuts[j]); s->shortcuts[j] = value; }
			else {
				g_warning("Invalid shortcut %s", key);
				g_free(value);
			}
		}
		break;
	}
	g_key_file_unref(file);
}

static void im_launch_shortcut(gpointer data)
{
    char *id = data;
    GDesktopAppInfo *app = g_desktop_app_info_new(id);
    if (app) {
        bsh_app_launch(app);
        g_object_unref(app);
    } else {
        BshShell *shell = bsh_shell_get_default();
        homescreen_show(shell->homescreen);
        homescreen_toast(shell->homescreen, "アプリを起動できませんでした");
    }
    g_free(id);
}

static void im_manner_open(struct bsh_input_method *im);

static void im_run_shortcut(struct bsh_input_method *im, const char *action)
{
	if (!action || g_str_equal(action, "none")) return;
	if (g_str_equal(action, "home")) g_idle_add_once(im_go_home, NULL);
	else if (g_str_equal(action, "switcher")) im_switch_open(im);
	else if (g_str_equal(action, "manner")) im_manner_open(im);
	else if (g_str_equal(action, "record")) bsh_screen_record_toggle();
	else if (g_str_equal(action, "touchpad")) bsh_touchpad_toggle();
	else if (g_str_has_prefix(action, "launch:"))
		g_idle_add_once(im_launch_shortcut, g_strdup(action + 7));
	else if (g_str_has_prefix(action, "toast:"))
		homescreen_toast(bsh_shell_get_default()->homescreen, action + 6);
}

static bool im_hold_slots(uint32_t key, int *short_i, int *long_i);

static gboolean im_hold_fired(gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_shortcuts *s = im->shortcuts;
	s->hold_timer = 0;
	s->hold_long = true;
	int short_i, long_i;
	if (im_hold_slots(s->hold_key, &short_i, &long_i))
		im_run_shortcut(im, s->shortcuts[long_i]);
	return G_SOURCE_REMOVE;
}

/* The shortcuts a short press and a hold of key run, if key can be held. */
static bool im_hold_slots(uint32_t key, int *short_i, int *long_i)
{
	if (key == KEY_F3 || key == KEY_F4) {
		*short_i = key == KEY_F3 ? 4 : 6;
		*long_i = *short_i + 1;
	} else if (key >= KEY_F5 && key <= KEY_F7) {
		*short_i = key - KEY_F5;
		*long_i = 8 + *short_i;
	} else {
		return false;
	}
	return true;
}

/* Mail and browser keys on the standby: a press runs mail/browser, a hold of 0.6 s
 * mail-long/browser-long. In apps they stay app keys unless the IME handles them.
 * Engraved F1-F3 with fN-long set work the same way everywhere. */
static bool im_hold_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_shortcuts *s = im->shortcuts;
	int i, long_i;
	if (!im_hold_slots(key, &i, &long_i)) return false;
	if (down) {
		if (s->hold_key) return s->hold_key == key; /* autorepeat */
		bool engraved = key >= KEY_F5;
		if (!engraved && !homescreen_is_active(bsh_shell_get_default()->homescreen)) return false;
		im_load_shortcuts(im);
		if (engraved ? !s->shortcuts[long_i] : !s->shortcuts[i] && !s->shortcuts[long_i])
			return false;
		s->hold_key = key;
		s->hold_long = false;
		s->hold_timer = g_timeout_add(600, im_hold_fired, im);
		return true;
	}
	if (s->hold_key != key) return false;
	s->hold_key = 0;
	if (s->hold_timer) {
		g_source_remove(s->hold_timer);
		s->hold_timer = 0;
	}
	if (!s->hold_long) im_run_shortcut(im, s->shortcuts[i]);
	return true;
}

static bool im_shortcut_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_shortcuts *s = im->shortcuts;
	const char *action;
	if (im_hold_key(im, key, down)) return true;
	if (key != KEY_CAMERA && (key < KEY_F5 || key > KEY_F7)) return false;
	if (down) im_load_shortcuts(im);
	/* Engraved F1-F3 send KEY_F5-F7; the side (manner) key sends KEY_CAMERA. */
	if (key >= KEY_F5 && key <= KEY_F7)
		action = s->shortcuts[key - KEY_F5];
	else if (key == KEY_CAMERA)
		action = s->shortcuts[3];
	else
		return false;
	if (key == KEY_CAMERA && !homescreen_is_active(bsh_shell_get_default()->homescreen) &&
	    action && g_str_has_prefix(action, "launch:") &&
	    window_manager_app_active(bsh_shell_get_default()->window_manager, action + 7)) return false;
	/* The camera uses the side key as its shutter. */
	if (key == KEY_CAMERA && !homescreen_is_active(bsh_shell_get_default()->homescreen) &&
	    action && g_str_equal(action, "manner") &&
	    (window_manager_app_active(bsh_shell_get_default()->window_manager, "kyf31-camera.desktop") ||
	     window_manager_app_active(bsh_shell_get_default()->window_manager, "org.bananui.Camera.desktop")))
		return false;
	if (down) im_run_shortcut(im, action);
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

static const char *im_mode_string(struct bsh_input_method *im)
{
	if (im->next_state & IM_FLAG_DISABLED)
		return "--";
	if (im->next_state & IM_FLAG_HIRAGANA)
		return "あ";
	if (im->next_state & IM_FLAG_KATAKANA)
		return "ア";
	if (im->next_state & IM_FLAG_AUTOCAPITALIZE) {
		if (im->next_state & IM_FLAG_CAPITALIZE)
			return "Ab";
		return "Ab";
	} else {
		if (im->next_state & IM_FLAG_UPPERCASE)
			return "AB";
		if (im->next_state & IM_FLAG_NUMERIC)
			return "12";
	}
	return "ab";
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

static uint32_t im_keycode(struct bsh_input_method *im, uint32_t key)
{
	xkb_keysym_t sym;
	/* Translate device roles to the input method's internal key vocabulary. */
	static const uint32_t canonical[] = {
		KEY_KBD_LCD_MENU1, KEY_KBD_LCD_MENU2, KEY_F3, KEY_F4,
		KEY_F5, KEY_F6, KEY_F7, KEY_CAMERA, KEY_BACKSPACE,
		KEY_PICKUP_PHONE, KEY_POWER, KEY_ENTER, KEY_UP, KEY_DOWN,
		KEY_LEFT, KEY_RIGHT, KEY_NUMERIC_STAR, KEY_NUMERIC_POUND,
		KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9
	};
	bDeviceRole role = bDeviceKeyRole(key);
	if (role != B_DEVICE_NONE) return canonical[role];
	/* Keep an unassigned phone key out of the internal role vocabulary;
	 * unhandled events are still forwarded with their original evdev code. */
	if ((key >= KEY_F1 && key <= KEY_F7) || key == KEY_CAMERA ||
	    key == KEY_KBD_LCD_MENU1 || key == KEY_KBD_LCD_MENU2)
		return key | UNBOUND_ROLE_KEY;

	if (key == KEY_OK)
		return KEY_ENTER;
	if (!im->xkb_state)
		return key;
	sym = xkb_state_key_get_one_sym(im->xkb_state, key + 8);
	if (sym >= XKB_KEY_1 && sym <= XKB_KEY_9)
		return KEY_1 + sym - XKB_KEY_1;
	if (sym >= XKB_KEY_KP_1 && sym <= XKB_KEY_KP_9)
		return KEY_1 + sym - XKB_KEY_KP_1;
	if (sym >= XKB_KEY_XF86Numeric1 && sym <= XKB_KEY_XF86Numeric9)
		return KEY_1 + sym - XKB_KEY_XF86Numeric1;
	if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F10)
		return KEY_F1 + sym - XKB_KEY_F1;
	if (sym == XKB_KEY_F11 || sym == XKB_KEY_F12)
		return KEY_F11 + sym - XKB_KEY_F11;
	if (sym >= XKB_KEY_F13 && sym <= XKB_KEY_F24)
		return KEY_F13 + sym - XKB_KEY_F13;
	switch (sym) {
	case XKB_KEY_0:
	case XKB_KEY_KP_0:
	case XKB_KEY_XF86Numeric0:
		return KEY_0;
	case XKB_KEY_numbersign:
	case XKB_KEY_XF86NumericPound:
		return KEY_NUMERIC_POUND;
	case XKB_KEY_asterisk:
	case XKB_KEY_XF86NumericStar:
	case XKB_KEY_KP_Multiply:
		return KEY_NUMERIC_STAR;
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter:
		return KEY_ENTER;
	case XKB_KEY_XF86PickupPhone:
		return KEY_PICKUP_PHONE;
	case BANANUI_KEY_EndCall:
		return KEY_POWER;
	case XKB_KEY_BackSpace:
		return KEY_BACKSPACE;
	case XKB_KEY_Up:
		return KEY_UP;
	case XKB_KEY_Down:
		return KEY_DOWN;
	case XKB_KEY_Left:
		return KEY_LEFT;
	case XKB_KEY_Right:
		return KEY_RIGHT;
	case XKB_KEY_XF86WebCam:
		return KEY_CAMERA;
	case BANANUI_KEY_SoftLeft:
		return KEY_KBD_LCD_MENU1;
	case BANANUI_KEY_SoftRight:
		return KEY_KBD_LCD_MENU2;
	default:
		return key;
	}
}

static const char *const im_mode_labels[] = { "1 あ漢", "2 カナ", "3 英字（自動）", "4 英字（大文字）", "5 数字", "6 英字（小文字）" };
static const uint32_t im_mode_flags[] = { IM_FLAG_HIRAGANA, IM_FLAG_KATAKANA, IM_FLAG_AUTOCAPITALIZE, IM_FLAG_UPPERCASE, IM_FLAG_NUMERIC, 0 };

static void im_mode_close(struct bsh_input_method *im)
{
	im->mode_open = false;
	if (im->mode_idle) g_source_remove(im->mode_idle);
	im->mode_idle = 0;
	g_clear_pointer(&im->mode_window, bDestroyWindow);
}

static int im_mode_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	bWindow *wnd = im->mode_window;
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	for (guint i = 0; i < G_N_ELEMENTS(im_mode_labels); i++) {
		if (i == im->mode_choice) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, i * 28, wnd->width, 28);
			cairo_fill(wnd->renderer);
		}
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, im_mode_labels[i], i * 28 + 4, 16, NULL);
	}
	return 1;
}

static gboolean im_mode_show(gpointer data)
{
	struct bsh_input_method *im = data;
	im->mode_idle = 0;
	bWindow *wnd = bCreateLayerWindow("bananui input modes", NULL, 0, 168,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!im->mode_open) { if (wnd) bDestroyWindow(wnd); return G_SOURCE_REMOVE; }
	im->mode_window = wnd;
	if (wnd) { bRegisterEventHandler(&wnd->redraw, im_mode_render, im); bRequestFrame(wnd); }
	else im->mode_open = false;
	return G_SOURCE_REMOVE;
}

static bool im_mode_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	if (!(im->next_state & IM_FLAG_EDITING) || (im->next_state & IM_FLAG_VIRTUAL_POINTER)) return false;
	if (key == KEY_PICKUP_PHONE || key == KEY_POWER) return false;
	if (im->mode_open) {
		if (!down) return true;
		if (key == KEY_BACKSPACE || key == KEY_ESC || key == KEY_F3) im_mode_close(im);
		else if (key == KEY_UP || key == KEY_DOWN) {
			im->mode_choice = (im->mode_choice + (key == KEY_DOWN ? 1 : 5)) % 6;
			if (im->mode_window) bRequestFrame(im->mode_window);
		} else if (key == KEY_ENTER || (key >= KEY_1 && key <= KEY_6)) {
			guint choice = key == KEY_ENTER ? im->mode_choice : key - KEY_1;
			im->next_state &= ~(IM_FLAG_KANA | IM_FLAG_AUTOCAPITALIZE | IM_FLAG_UPPERCASE | IM_FLAG_NUMERIC | IM_FLAG_DISABLED);
			im->next_state |= im_mode_flags[choice];
			im_mode_close(im);
		}
		return true;
	}
	if (key != KEY_F3 && key != KEY_F4) return false;
	if (im_kana_page_key(im, key == KEY_F4, down)) return true;
	if (key == KEY_F4) return false;
	if (down) {
		im_kana_commit(im);
		if (im->current_char) { im_remove_preedit(im); im_commit_pending(im); im_commit(im); }
		im->mode_open = true;
		im->mode_choice = 0;
		im->mode_idle = g_idle_add(im_mode_show, im);
	}
	return true;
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
