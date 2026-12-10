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
#include "im_cycle.h"
#include "im_draw.h"
#include "im_kana.h"
#include "im_symbols.h"
#include "input_method_private.h"
#include "layerwindow.h"

static const char *symbols[] = {
	"!", "\"", "#", "$", "%", "&", "'", "(", ")", "*", "+", ",",
	"-", ".", "/", ":", ";", "<", "=", ">", "?", "@", "[", "\\",
	"]", "^", "_", "`", "{", "|", "}", "~", "…", "※", "☆", "★",
	"、", "。", "「", "」", "・", "ー", "〜", "！", "？", "〒", "♪", "→",
	"(^_^)", "(T_T)", "(^^;)", "m(_ _)m", "(^o^)", "(-_-)",
	"(>_<)", "(笑)", "(泣)", "(・∀・)", "(´∀`)", "＼(^o^)／"
};

void im_symbols_close(struct bsh_input_method *im)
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

bool im_symbols_key(struct bsh_input_method *im, uint32_t key, bool down)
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
