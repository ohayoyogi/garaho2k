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
#include <bananui/bananui.h>
#include <linux/input-event-codes.h>
#include "im_draw.h"
#include "im_kana.h"
#include "im_mode.h"
#include "input_method_private.h"
#include "layerwindow.h"

const char *im_mode_string(struct bsh_input_method *im)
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

static const char *const im_mode_labels[] = { "1 あ漢", "2 カナ", "3 英字（自動）", "4 英字（大文字）", "5 数字", "6 英字（小文字）" };
static const uint32_t im_mode_flags[] = { IM_FLAG_HIRAGANA, IM_FLAG_KATAKANA, IM_FLAG_AUTOCAPITALIZE, IM_FLAG_UPPERCASE, IM_FLAG_NUMERIC, 0 };

void im_mode_close(struct bsh_input_method *im)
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

bool im_mode_key(struct bsh_input_method *im, uint32_t key, bool down)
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
