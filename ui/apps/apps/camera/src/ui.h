#pragma once
#include <bananui/bananui.h>
#include <pango/pangocairo.h>

static inline void ui_draw_text(cairo_t *cr, const char *value, double x, double y, int width, int size, gboolean single)
{
    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *font = pango_font_description_from_string("Sans");
    pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
    pango_layout_set_font_description(layout, font);
    pango_layout_set_text(layout, value ? value : "", -1);
    pango_layout_set_width(layout, MAX(1, width) * PANGO_SCALE);
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_single_paragraph_mode(layout, single);
    pango_layout_set_height(layout, single ? -1 : -2);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    pango_font_description_free(font);
    g_object_unref(layout);
}
static inline void ui_text(cairo_t *cr, const char *value, double x, double y, int width, int size)
{
    ui_draw_text(cr, value, x, y, width, size, FALSE);
}
static inline void ui_line(cairo_t *cr, const char *value, double x, double y, int width, int size)
{
    ui_draw_text(cr, value, x, y, width, size, TRUE);
}
