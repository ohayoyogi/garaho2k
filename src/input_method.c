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
#include <anthy/anthy.h>
#include <bananui/bananui.h>
#include <linux/input-event-codes.h>
#include "bsh_wayland.h"
#include "shell.h"
#include "settings.h"
#include "top_panel.h"
#include "homescreen.h"
#include "input_method.h"
#include "layerwindow.h"

struct bsh_input_method {
	struct zwp_input_method_v2 *input_method;
	struct zwp_input_method_keyboard_grab_v2 *grab;
	struct zwp_virtual_keyboard_v1 *virtual_keyboard;
	struct zwlr_virtual_pointer_v1 *virtual_pointer;
	const char *current_chars, *current_char;
	uint32_t serial;
	uint32_t current_state, next_state;
	uint32_t move_timestamp;
	unsigned int move_timeout;
	int move_x, move_y;
	GHashTable *keys;
	struct xkb_context *xkb_context;
	struct xkb_state *xkb_state;
	GHashTable *pressed_keys;
	GString *reading;
	uint32_t kana_key;
	unsigned int kana_index, kana_timeout;
	anthy_context_t anthy;
	bool anthy_initialized;
	GPtrArray *segments, *candidates;
	int *selected, segment;
	bWindow *candidate_window;
	unsigned int candidate_idle;
	bool candidate_creating;
};

#define RELEASE_KEY (1U << 31)
#define KANA_KEY (1 << 30)
#define KANA_TIMEOUT_MS 1000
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

	/* Cycle: autocapitalize -> uppercase -> numeric -> lowercase -> あ -> ア */
	im_add_keymap_key(im, KEY_NUMERIC_POUND, "td-d.\nta-a+u.\ntu-u+n.\ntn-n.\nth-h+k.\ntk-k+a.\nt+h.");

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
	g_debug("commit_text %s", text);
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

static void im_update_preedit(struct bsh_input_method *im, const char *chars)
{
	gunichar uch;
	char preedit[6] = {};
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
	g_debug("update_preedit %s", im->current_char);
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

static void im_kana_fix_pending(struct bsh_input_method *im)
{
	if (im->kana_timeout)
		g_source_remove(im->kana_timeout);
	im->kana_timeout = 0;
	im->kana_key = 0;
	im->kana_index = 0;
}

static gboolean im_kana_timeout(gpointer data)
{
	struct bsh_input_method *im = data;

	/* Fix the tap, but keep the entire reading in preedit. */
	im->kana_timeout = 0;
	im->kana_key = 0;
	im->kana_index = 0;
	return G_SOURCE_REMOVE;
}

static void im_kana_stop_conversion(struct bsh_input_method *im)
{
	if (im->candidate_idle)
		g_source_remove(im->candidate_idle);
	im->candidate_idle = 0;
	g_clear_pointer(&im->candidate_window, bDestroyWindow);
	g_clear_pointer(&im->candidates, g_ptr_array_unref);
	g_clear_pointer(&im->segments, g_ptr_array_unref);
	g_clear_pointer(&im->selected, g_free);
	im->segment = 0;
	if (im->anthy)
		anthy_reset_context(im->anthy);
}

static void im_kana_reset(struct bsh_input_method *im)
{
	im_kana_fix_pending(im);
	im_kana_stop_conversion(im);
	g_string_truncate(im->reading, 0);
}

static char *im_kana_text(struct bsh_input_method *im, int *begin, int *end)
{
	GString *text = g_string_new(NULL);

	if (im->segments) {
		for (unsigned int i = 0; i < im->segments->len; i++) {
			if (i == im->segment)
				*begin = text->len;
			g_string_append(text, g_ptr_array_index(im->segments, i));
			if (i == im->segment)
				*end = text->len;
		}
	} else {
		/* Keep a hiragana reading for Anthy, even in katakana mode. */
		for (const char *p = im->reading->str; *p; p = g_utf8_next_char(p)) {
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
	int length = anthy_get_segment(im->anthy, segment, candidate, NULL, 0);
	char *text;

	if (length < 0 || length > MAX_PREEDIT_BYTES)
		return NULL;
	text = g_malloc0(length + 1);
	if (anthy_get_segment(im->anthy, segment, candidate, text, length + 1) < 0 ||
			!g_utf8_validate(text, -1, NULL)) {
		g_free(text);
		return NULL;
	}
	return text;
}

static bool im_kana_load_candidates(struct bsh_input_method *im, int segment)
{
	struct anthy_segment_stat stat;
	GPtrArray *candidates;

	if (anthy_get_segment_stat(im->anthy, segment, &stat) < 0 || stat.nr_candidate <= 0)
		return false;
	candidates = g_ptr_array_new_with_free_func(g_free);
	for (int i = 0; i < stat.nr_candidate; i++) {
		char *text = im_anthy_candidate(im, segment, i);
		if (!text) {
			g_ptr_array_unref(candidates);
			return false;
		}
		g_ptr_array_add(candidates, text);
	}
	g_clear_pointer(&im->candidates, g_ptr_array_unref);
	im->candidates = candidates;
	im->segment = segment;
	return true;
}

static void im_candidate_draw_text(bWindow *wnd, const char *text, int y, int size)
{
	PangoLayout *layout = pango_cairo_create_layout(wnd->renderer);
	PangoFontDescription *font = pango_font_description_from_string("Noto Sans CJK JP");

	pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
	pango_layout_set_font_description(layout, font);
	pango_layout_set_width(layout, MAX(1, wnd->width - 16) * PANGO_SCALE);
	pango_layout_set_single_paragraph_mode(layout, TRUE);
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	pango_layout_set_text(layout, text, -1);
	cairo_move_to(wnd->renderer, 8, y);
	pango_cairo_show_layout(wnd->renderer, layout);
	pango_font_description_free(font);
	g_object_unref(layout);
}

static int im_candidates_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	bWindow *wnd = im->candidate_window;
	cairo_t *cr = wnd->renderer;
	int selected = im->selected[im->segment];
	int first = selected / 3 * 3;
	char *header = g_strdup_printf("文節 %d/%u   候補 %d/%u",
			im->segment + 1, im->segments->len, selected + 1, im->candidates->len);

	cairo_set_source_rgb(cr, 0.08, 0.08, 0.08);
	cairo_paint(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	im_candidate_draw_text(wnd, header, 0, 12);
	g_free(header);
	for (int row = 0; row < 3 && first + row < im->candidates->len; row++) {
		int index = first + row;
		int y = 20 + row * 24;
		char *text = g_strdup_printf("%d  %s", index + 1,
				(char *) g_ptr_array_index(im->candidates, index));
		if (index == selected) {
			cairo_set_source_rgb(cr, 0.2, 0.35, 0.65);
			cairo_rectangle(cr, 0, y, wnd->width, 24);
			cairo_fill(cr);
		}
		cairo_set_source_rgb(cr, 1, 1, 1);
		im_candidate_draw_text(wnd, text, y, 16);
		g_free(text);
	}
	cairo_set_source_rgb(cr, 0.8, 0.8, 0.8);
	im_candidate_draw_text(wnd, "↑↓ 候補  ←→ 文節  OK 確定", 94, 12);
	return 1;
}

static gboolean im_candidates_show(gpointer data)
{
	struct bsh_input_method *im = data;
	bWindow *wnd;

	im->candidate_idle = 0;
	im->candidate_creating = true;
	/* Layer window creation dispatches Wayland events; composition may change. */
	wnd = bCreateLayerWindow("bananui-shell candidates",
			NULL, 0, 112, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
			0, 0, 0, 0,
			ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 112, 0);
	im->candidate_creating = false;
	if (!wnd) {
		g_warning("Could not create candidate window");
		return G_SOURCE_REMOVE;
	}
	if (!im->segments) {
		bDestroyWindow(wnd);
		return G_SOURCE_REMOVE;
	}
	im->candidate_window = wnd;
	bRegisterEventHandler(&wnd->redraw, im_candidates_render, im);
	bRequestFrame(wnd);
	return G_SOURCE_REMOVE;
}

static void im_kana_update(struct bsh_input_method *im)
{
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

	if (!im->segments)
		return;
	if (im->candidate_window)
		bRequestFrame(im->candidate_window);
	else if (!im->candidate_idle && !im->candidate_creating)
		im->candidate_idle = g_idle_add(im_candidates_show, im);
}

static void im_kana_commit(struct bsh_input_method *im)
{
	int begin = 0, end = 0;
	char *text;

	if (!im->reading->len)
		return;
	text = im_kana_text(im, &begin, &end);
	im_remove_preedit(im);
	im_commit_text(im, text);
	g_free(text);
	if (im->segments) {
		for (unsigned int i = 0; i < im->segments->len; i++)
			anthy_commit_segment(im->anthy, i, im->selected[i]);
	}
	im_kana_reset(im);
	im_commit(im);
}

static void im_kana_convert(struct bsh_input_method *im)
{
	struct anthy_conv_stat stat;

	im_kana_fix_pending(im);
	if (!im->anthy_initialized) {
		if (anthy_init() < 0) {
			g_warning("Could not initialize Anthy; kana input remains available");
			return;
		}
		im->anthy_initialized = true;
	}
	if (!im->anthy) {
		im->anthy = anthy_create_context();
		if (!im->anthy)
			goto failed;
		if (anthy_context_set_encoding(im->anthy, ANTHY_UTF8_ENCODING) < 0) {
			anthy_release_context(im->anthy);
			im->anthy = NULL;
			goto failed;
		}
	}
	if (anthy_set_string(im->anthy, im->reading->str) < 0 ||
			anthy_get_stat(im->anthy, &stat) < 0 || stat.nr_segment <= 0)
		goto failed;
	im->segments = g_ptr_array_new_with_free_func(g_free);
	im->selected = g_new0(int, stat.nr_segment);
	for (int i = 0; i < stat.nr_segment; i++) {
		char *text = im_anthy_candidate(im, i, 0);
		if (!text)
			goto failed;
		g_ptr_array_add(im->segments, text);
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
	char *last = g_utf8_find_prev_char(im->reading->str,
			im->reading->str + im->reading->len);
	if (last)
		g_string_truncate(im->reading, last - im->reading->str);
}

static void im_kana_variant(struct bsh_input_method *im)
{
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
	last = g_utf8_find_prev_char(im->reading->str, im->reading->str + im->reading->len);
	if (!last)
		return;
	ch = g_utf8_get_char(last);
	for (unsigned int i = 0; i < G_N_ELEMENTS(variants); i++) {
		for (const char *p = variants[i]; *p; p = g_utf8_next_char(p)) {
			if (g_utf8_get_char(p) == ch) {
				p = g_utf8_next_char(p);
				if (!*p)
					p = variants[i];
				g_debug("kana variant U+%04X -> U+%04X", ch, g_utf8_get_char(p));
				im_kana_delete_last(im);
				g_string_append_unichar(im->reading, g_utf8_get_char(p));
				return;
			}
		}
	}
}

/* Matching keyups are swallowed by the grab handler; handle orphan * keyups too. */
static bool im_handle_kana_key(struct bsh_input_method *im, uint32_t key, bool down)
{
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
			if (im->segments)
				im_kana_stop_conversion(im);
			im_kana_variant(im);
			im_kana_update(im);
		}
		return true;
	}
	if (!down)
		return false;
	if (im->next_state & IM_FLAG('z')) {
		im_kana_commit(im);
		return false;
	}
	if (im->segments) {
		if (key == KEY_UP || key == KEY_DOWN) {
			int *selected = &im->selected[im->segment];
			*selected = (*selected + im->candidates->len + (key == KEY_DOWN ? 1 : -1)) %
				im->candidates->len;
			g_free(g_ptr_array_index(im->segments, im->segment));
			g_ptr_array_index(im->segments, im->segment) =
				g_strdup(g_ptr_array_index(im->candidates, *selected));
			im_kana_update(im);
			return true;
		}
		if (key == KEY_LEFT || key == KEY_RIGHT) {
			int segment = CLAMP(im->segment + (key == KEY_RIGHT ? 1 : -1),
					0, (int) im->segments->len - 1);
			if (im_kana_load_candidates(im, segment))
				im_kana_update(im);
			return true;
		}
		if (key == KEY_BACKSPACE) {
			im_kana_stop_conversion(im);
			im_kana_update(im);
			return true;
		}
		/* A new kana starts a fresh reading after committing the conversion. */
		if (digit >= 0)
			im_kana_commit(im);
	}
	if (digit >= 0) {
		unsigned int index = 0;
		gunichar ch;
		if (im->kana_key == key) {
			index = (im->kana_index + 1) % g_utf8_strlen(kana[digit], -1);
			im_kana_delete_last(im);
		}
		im_kana_fix_pending(im);
		ch = g_utf8_get_char(g_utf8_offset_to_pointer(kana[digit], index));
		if (im->reading->len + g_unichar_to_utf8(ch, NULL) <= MAX_READING_BYTES) {
			g_string_append_unichar(im->reading, ch);
			im->kana_key = key;
			im->kana_index = index;
			im->kana_timeout = g_timeout_add(KANA_TIMEOUT_MS, im_kana_timeout, im);
		}
		im_kana_update(im);
		return true;
	}
	if (im->reading->len) {
		if (key == KEY_DOWN) {
			im_kana_convert(im);
			return true;
		}
		if (key == KEY_BACKSPACE) {
			im_kana_fix_pending(im);
			im_kana_delete_last(im);
			im_kana_update(im);
			return true;
		}
		if (key == KEY_RIGHT && !im->segments) {
			im_kana_fix_pending(im);
			return true;
		}
		im_kana_commit(im);
		if (key == KEY_ENTER)
			return true;
	}
	return false;
}

static gboolean vp_move_handler(gpointer user_data)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_input_method *im = user_data;

	if (!im->virtual_pointer)
		return G_SOURCE_REMOVE;

	zwlr_virtual_pointer_v1_motion(im->virtual_pointer,
				       im->move_timestamp,
				       im->move_x * 1000,
				       im->move_y * 1000);
	zwlr_virtual_pointer_v1_frame(im->virtual_pointer);
	wl_display_flush(shell->disp);
	im->move_timestamp += 50;

	return G_SOURCE_CONTINUE;
}

static void vp_move_reschedule(struct bsh_input_method *im)
{
	if (!im->move_x && !im->move_y && im->move_timeout) {
		g_source_remove(im->move_timeout);
		im->move_timeout = 0;
	} else if (!im->move_timeout && (im->move_x || im->move_y)) {
		im->move_timeout = g_timeout_add(50, vp_move_handler, im);
	}
}

static void vp_move_x(struct bsh_input_method *im, uint32_t time, int d)
{
	im->move_x = d;
	im->move_timestamp = time;
	vp_move_reschedule(im);
}

static void vp_move_y(struct bsh_input_method *im, uint32_t time, int d)
{
	im->move_y = d;
	im->move_timestamp = time;
	vp_move_reschedule(im);
}

static void vp_button(struct bsh_input_method *im, uint32_t time, uint32_t code, int pressed)
{
	BshShell *shell = bsh_shell_get_default();

	if (!im->virtual_pointer)
		return;

	zwlr_virtual_pointer_v1_button(im->virtual_pointer,
				       time, code, pressed
				       ? WL_POINTER_BUTTON_STATE_PRESSED
				       : WL_POINTER_BUTTON_STATE_RELEASED);
	zwlr_virtual_pointer_v1_frame(im->virtual_pointer);
	wl_display_flush(shell->disp);
}

static void vp_enable(struct bsh_input_method *im)
{
	BshWayland *wl = bsh_wayland_get_default();
	if (im->virtual_pointer)
		return;
	im->virtual_pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(
			bsh_wayland_get_zwlr_virtual_pointer_manager_v1(wl),
			bsh_wayland_get_wl_seat(wl));
}

static void vp_disable(struct bsh_input_method *im)
{
	g_clear_pointer(&im->virtual_pointer, zwlr_virtual_pointer_v1_destroy);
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
			else if (*action == 's')
				settings_show(shell->settings);
			else
				g_warning("Invalid operator /%c", *action);
		} else if (*action == 'X') {
			action++;
			if (*action == '-')
				vp_move_x(im, time, -1);
			else if (*action == '+')
				vp_move_x(im, time, 1);
			else if (*action == '0')
				vp_move_x(im, time, 0);
			else
				g_warning("Invalid operator Y%c", *action);
		} else if (*action == 'Y') {
			action++;
			if (*action == '-')
				vp_move_y(im, time, -1);
			else if (*action == '+')
				vp_move_y(im, time, 1);
			else if (*action == '0')
				vp_move_y(im, time, 0);
			else
				g_warning("Invalid operator Y%c", *action);
		} else if (*action == 'M') {
			action++;
			if (action[0] == 'l' && action[1] == '0')
				vp_button(im, time, BTN_LEFT, 0);
			else if (action[0] == 'l' && action[1] == '1')
				vp_button(im, time, BTN_LEFT, 1);
			else if (action[0] == 'r' && action[1] == '0')
				vp_button(im, time, BTN_RIGHT, 0);
			else if (action[0] == 'r' && action[1] == '1')
				vp_button(im, time, BTN_RIGHT, 1);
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

static const char *get_mode_string(struct bsh_input_method *im)
{
	if (im->next_state & IM_FLAG_DISABLED)
		return "--";
	if (im->next_state & IM_FLAG_HIRAGANA)
		return "あ";
	if (im->next_state & IM_FLAG_KATAKANA)
		return "ア";
	if (im->next_state & IM_FLAG_AUTOCAPITALIZE) {
		if (im->next_state & IM_FLAG_CAPITALIZE)
			return "Ab^";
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
	default:
		return key;
	}
}

static void keyboard_handle_key(void *data,
		struct zwp_input_method_keyboard_grab_v2 *grab,
		uint32_t serial, uint32_t time, uint32_t key, uint32_t down)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_input_method *im = data;
	uint32_t old_flags = im->next_state;
	uint32_t action_key;
	gpointer saved;
	bool ret, kana = false;

	if (!down && g_hash_table_lookup_extended(im->pressed_keys,
			GUINT_TO_POINTER(key), NULL, &saved)) {
		action_key = GPOINTER_TO_UINT(saved);
		g_hash_table_remove(im->pressed_keys, GUINT_TO_POINTER(key));
		/* Retain the press binding across mode, modifier and focus changes. */
		kana = action_key & KANA_KEY;
		ret = action_key & RELEASE_KEY;
		action_key &= ~(KANA_KEY | RELEASE_KEY);
		if (!kana)
			ret |= im_handle_key(im, time, action_key, false);
	} else {
		action_key = im_keycode(im, key);
		if (down && (action_key == KEY_NUMERIC_POUND ||
				(action_key == KEY_RIGHTALT && (im->next_state & IM_FLAG('z')))) &&
				im->current_char) {
			im_remove_preedit(im);
			im_commit_pending(im);
			im_commit(im);
		}
		kana = im_handle_kana_key(im, action_key, down);
		ret = kana || im_handle_key(im, time, action_key, down);
		if (down)
			g_hash_table_insert(im->pressed_keys, GUINT_TO_POINTER(key),
					GUINT_TO_POINTER(action_key | (ret ? RELEASE_KEY : 0) |
						(kana ? KANA_KEY : 0)));
	}

	if(old_flags != im->next_state){
		g_debug("key updated state");
		if(im->next_state & IM_FLAG_VIRTUAL_POINTER)
			vp_enable(im);
		else
			vp_disable(im);
		if(im->next_state & IM_FLAG_EDITING){
			set_top_panel_input_method_status(shell->top_panel,
					get_mode_string(im));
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

	zwp_virtual_keyboard_v1_key(im->virtual_keyboard, time, key, down);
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
	im_kana_reset(im);
	im->current_char = im->current_chars = NULL;
	im->current_state = 0;
	im->next_state = IM_FLAG_EDITING | IM_FLAG_AUTOCAPITALIZE;
	set_top_panel_input_method_status(shell->top_panel, get_mode_string(im));
}

static void handle_deactivate(void *data, struct zwp_input_method_v2 *input_method)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_input_method *im = data;

	g_debug("deactivate");
	im_kana_reset(im);
	im->current_state = im->next_state = 0;
	im->current_char = im->current_chars = NULL;
	set_top_panel_input_method_status(shell->top_panel, NULL);
}

static void handle_surrounding_text(void *data,
		struct zwp_input_method_v2 *input_method, const char *text,
		uint32_t cursor, uint32_t anchor)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_input_method *im = data;

	if(!(im->next_state & IM_FLAG_EDITING))
		return;

	if(!g_utf8_validate(text, 0, NULL)){
		g_warning("Invalid UTF8 surrounding text");
		return;
	}
	if(cursor > strlen(text)){
		g_warning("Invalid cursor");
		return;
	}
	if(!(im->next_state & IM_FLAG_PENDING_AFFECTS_CASE))
	{
		if(cursor == 0){
			g_debug("autoupper forced by cursor==0");
			im->next_state |= IM_FLAG_CAPITALIZE;
		}
		else {
			gunichar uch;
			const char *ch = text + cursor - 1;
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
				get_mode_string(im));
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
	g_debug("Content type: 0x%03x %u", hint, purpose);
}

static void handle_done(void *data, struct zwp_input_method_v2 *input_method)
{
	struct bsh_input_method *im = data;
	im->serial++;
}

static void handle_unavailable(void *data, struct zwp_input_method_v2 *input_method)
{
	struct bsh_input_method *im = data;

	im_kana_reset(im);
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

	im->reading = g_string_new(NULL);
	im->pressed_keys = g_hash_table_new(g_direct_hash, g_direct_equal);
	im->xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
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
	return im;
}
