/* SPDX-License-Identifier: GPL-3.0-or-later
 * Screen recording through wlr-screencopy (wf-recorder). H.264 in software: the phone's
 * Venus block only decodes. The frame rate is kept low enough for the CPU to follow while
 * a Flash game is running too.
 */
#include "record_session.h"
#include "shell.h"
#define LIBFEEDBACK_USE_UNSTABLE_API
#include <libfeedback.h>
#include "layerwindow.h"
#include <pango/pangocairo.h>

static gboolean saving;
static PangoLayout *label;
static bWindow *mark;

static int mark_render(void *param, void *data)
{
	bWindow *wnd = mark;
	if (!wnd) return 1;
	cairo_t *cr = wnd->renderer;
	cairo_set_source_rgba(cr, 0, 0, 0, .55);
	cairo_rectangle(cr, 0, 0, wnd->width, wnd->height);
	cairo_fill(cr);
	if (!saving) {
		cairo_set_source_rgb(cr, .9, .1, .1);
		cairo_arc(cr, 8, wnd->height / 2., 4, 0, 2 * G_PI);
		cairo_fill(cr);
	}
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_move_to(cr, saving ? 4 : 15, 2);
	pango_cairo_show_layout(cr, label);
	return 1;
}

static void mark_show(gboolean show)
{
	g_clear_pointer(&mark, bDestroyWindow);
	g_clear_object(&label);
	if (!show) return;
	PangoContext *context =
		pango_font_map_create_context(pango_cairo_font_map_get_default());
	label = pango_layout_new(context);
	g_object_unref(context);
	PangoFontDescription *font = pango_font_description_from_string("Sans Bold 8");
	pango_layout_set_font_description(label, font);
	pango_font_description_free(font);
	pango_layout_set_text(label, saving ? "保存中" : "REC", -1);
	int w, h;
	pango_layout_get_pixel_size(label, &w, &h);
	mark = bCreateLayerWindow("bananui recording", NULL, w + (saving ? 8 : 19), h + 4,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 32, 0, 0, 2,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, -1, 0);
	if (!mark) return;
	bRegisterEventHandler(&mark->redraw, mark_render, NULL);
	bRequestFrame(mark);
}

/* The compositor stacks layer surfaces of one layer in the order they were made. The
 * homescreen is made again each time it shows (after an app, say), and it covered the
 * mark: make the mark again, on top, after any window as tall as the screen. */
static guint raise_id;

static gboolean raise_mark(gpointer data)
{
	raise_id = 0;
	if (mark) mark_show(TRUE);
	return G_SOURCE_REMOVE;
}

static void layer_created(const char *namespace, int layer, int height)
{
	if (!mark || raise_id || height != 0 || layer != ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY ||
	    g_strcmp0(namespace, "bananui recording") == 0)
		return;
	raise_id = g_idle_add(raise_mark, NULL);
}

static void feedback(const char *event)
{
	g_autoptr(LfbEvent) fb = lfb_event_new(event);
	lfb_event_trigger_feedback_async(fb, NULL, NULL, NULL);
}

void record_mark(RecordState state)
{
	g_clear_handle_id(&raise_id, g_source_remove);
	saving = state == SAVING;
	if (state == RECORDING || saving)
		bLayerSetCreatedHook(layer_created);
	mark_show(state == RECORDING || saving);
	if (state == RECORDING)
		feedback("screen-capture");
}

void record_message(const char *title, const char *text, gboolean popup)
{
	BshShell *shell = bsh_shell_get_default();
	if (shell && shell->notification_manager)
		bsh_notification_manager_add_record(shell->notification_manager, title, text, popup);
}
