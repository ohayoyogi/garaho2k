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

#include "im_draw.h"

void im_candidate_draw_text(bWindow *wnd, const char *text, int y, int size,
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
