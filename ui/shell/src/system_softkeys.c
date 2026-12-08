/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <bananui/bananui.h>
#include <pango/pangocairo.h>
#include <math.h>
#include "layerwindow.h"
#include "system_softkeys.h"
#include "softkey_layer_policy.h"

struct bsh_system_softkeys {
    bWindow *window;
    char *labels[4];
    void *focused_layer;
    int layer;
};

static void layer_focus(bWindow *window, int focused, void *data)
{
    struct bsh_system_softkeys *bar = data;
    int layer = softkey_layer_focus(&bar->focused_layer, window, focused)
        ? ZWLR_LAYER_SHELL_V1_LAYER_TOP : ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
    if (layer != bar->layer) {
        bar->layer = layer;
        bLayerSetLayer(bar->window, layer);
    }
}

static int render(void *param, void *data)
{
    struct bsh_system_softkeys *bar = data;
    bWindow *w = bar->window;
    cairo_t *cr = w->renderer;
    double half = w->width / 2.0, row = w->height / 2.0;
    cairo_set_source_rgb(cr, .12, .15, .19);
    cairo_paint(cr);
    cairo_set_source_rgb(cr, .35, .39, .44);
    cairo_set_line_width(cr, 1);
    cairo_move_to(cr, half, 0); cairo_line_to(cr, half, w->height);
    cairo_move_to(cr, 0, row); cairo_line_to(cr, w->width, row);
    cairo_stroke(cr);
    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *font = pango_font_description_from_string("Sans 14px");
    pango_layout_set_font_description(layout, font);
    pango_layout_set_single_paragraph_mode(layout, TRUE);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_width(layout, MAX(1, (int)half - 26) * PANGO_SCALE);
    cairo_set_source_rgb(cr, .96, .97, .98);
    for (int i = 0; i < 4; i++) {
        int height;
        pango_layout_set_text(layout, bar->labels[i] ? bar->labels[i] : "", -1);
        pango_layout_set_alignment(layout, i % 2 ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
        pango_layout_get_pixel_size(layout, NULL, &height);
        cairo_move_to(cr, (i % 2 ? half + 22 : 4), (i / 2) * row + (row - height) / 2);
        pango_cairo_show_layout(cr, layout);
    }
    pango_font_description_free(font);
    g_object_unref(layout);
    cairo_new_path(cr);
    cairo_arc(cr, half, row, 13, 0, 2 * G_PI);
    cairo_set_source_rgb(cr, .22, .27, .32); cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, .75, .8, .84); cairo_stroke(cr);
    return 1;
}

struct bsh_system_softkeys *system_softkeys_create(struct wl_output *output)
{
    struct bsh_system_softkeys *bar = g_new0(struct bsh_system_softkeys, 1);
    bar->window = bCreateOpaqueLayerWindow("bananui-shell softkeys", output, 0,
        BSH_SOFTKEY_HEIGHT, ZWLR_LAYER_SHELL_V1_LAYER_TOP, 0, 0, 0, 0,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, BSH_SOFTKEY_HEIGHT, 0);
    if (!bar->window) { g_free(bar); return NULL; }
    bar->layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
    bLayerSetFocusCallback(layer_focus, bar);
    bRegisterEventHandler(&bar->window->redraw, render, bar);
    bRequestFrame(bar->window);
    return bar;
}

void system_softkeys_set(struct bsh_system_softkeys *bar, const char *const labels[4])
{
    if (!bar) return;
    gboolean changed = FALSE;
    for (int i = 0; i < 4; i++) {
        const char *s = labels && labels[i] ? labels[i] : "";
        if (g_strcmp0(bar->labels[i] ? bar->labels[i] : "", s)) {
            g_free(bar->labels[i]); bar->labels[i] = g_strdup(s); changed = TRUE;
        }
    }
    if (changed) bRequestFrame(bar->window);
}

void system_softkeys_destroy(struct bsh_system_softkeys *bar)
{
    if (!bar) return;
    bLayerSetFocusCallback(NULL, NULL);
    bDestroyWindow(bar->window);
    for (int i = 0; i < 4; i++) g_free(bar->labels[i]);
    g_free(bar);
}
