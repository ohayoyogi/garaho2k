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
#include <anthy/anthy.h>
#include <bananui/bananui.h>
#include <linux/input-event-codes.h>
#include "input_method_private.h"
#include "im_cycle.h"
#include "im_draw.h"
#include "im_kana.h"
#include "input_dialog.h"
#include "layerwindow.h"
#include "text-input-unstable-v3-client-protocol.h"

#define KANA_TIMEOUT_MS 1000
#define PREDICTION_TIMEOUT_MS 300
#define MAX_PREDICTIONS 20
#define MAX_READING_BYTES 1024
#define MAX_PREEDIT_BYTES 4000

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

void im_prediction_cancel(struct bsh_input_method *im)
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

void im_kana_reset(struct bsh_input_method *im)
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

/* The post-conversion keys are configured by device code or by action. */
bool im_post_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_kana *k = im->kana;
	uint32_t device_key = im->device_key;
	if (!down)
		return false;
	if (!(im->next_state & IM_FLAG_EDITING) || !(im->next_state & IM_FLAG_KANA) ||
			(im->next_state & IM_FLAG_DISABLED) || !k->reading->len)
		return false;
	if (!(device_key <= KEY_MAX && im->post_keys[device_key]) &&
			!(key <= KEY_MAX && im->post_keys[key]))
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
		/* A dictionary of its own (the emulator's package); unset on the phone. */
		const char *conf = g_getenv("BANANUI_ANTHY_CONF");
		if (conf && *conf)
			anthy_conf_override("CONFFILE", conf);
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

void im_kana_commit(struct bsh_input_method *im)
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
bool im_handle_kana_key(struct bsh_input_method *im, uint32_t key, bool down)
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

/* # in a reading steps the last kana back, even if # is a post-conversion key. */
bool im_kana_pound_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	return down && key == KEY_NUMERIC_POUND && im->kana->reading->len &&
		im_handle_kana_key(im, key, down);
}

bool im_kana_composing(struct bsh_input_method *im)
{
	return im->kana->reading->len;
}

/* The clear key while composing: drop the last kana, or the whole reading. */
void im_kana_clear(struct bsh_input_method *im, bool phrase)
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
bool im_kana_page_key(struct bsh_input_method *im, bool next, bool down)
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

struct im_kana *im_kana_new(void)
{
	struct im_kana *kana = g_new0(struct im_kana, 1);

	kana->reading = g_string_new(NULL);
	kana->kana_taps = g_array_new(FALSE, FALSE, sizeof(struct im_kana_tap));
	return kana;
}
