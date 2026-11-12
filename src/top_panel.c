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
#define G_LOG_DOMAIN "bsh-top-panel"

#include <bananui/bananui.h>
#include "top_panel.h"
#include "layerwindow.h"

struct bsh_top_panel {
	bWindow *wnd;
	bCard *card;
	BshStandby *standby;
	gulong standby_handler;
	guint tick;
	char *shown_clock, *shown_power;
	bContent *clock, *power, *im_icon, *im_status;
};

static int top_panel_render(void *param, void *data)
{
	struct bsh_top_panel *p = data;
	bRenderCard(p->wnd, p->card);
	return 1;
}

void set_top_panel_color(struct bsh_top_panel *p,
		double r, double g, double b, double a,
		double cr, double cg, double cb, double ca)
{
	p->card->style.override_background_color = 1;
	p->card->style.items.background_color[0] = r;
	p->card->style.items.background_color[1] = g;
	p->card->style.items.background_color[2] = b;
	p->card->style.items.background_color[3] = a;
	p->card->style.override_content_color = 1;
	p->card->style.items.content_color[0] = cr;
	p->card->style.items.content_color[1] = cg;
	p->card->style.items.content_color[2] = cb;
	p->card->style.items.content_color[3] = ca;
}

void unset_top_panel_color(struct bsh_top_panel *p)
{
	p->card->style.override_background_color = 0;
	p->card->style.override_content_color = 0;
}

void set_top_panel_input_method_status(struct bsh_top_panel *p, const char *status)
{
	if (status) {
		if (p->im_icon)
			bSetIcon(p->im_icon, "document-edit-symbolic", 16);
		if (p->im_status)
			bSetText(p->im_status, status);
	} else {
		if (p->im_icon)
			bClearContent(p->im_icon);
		if (p->im_status)
			bClearContent(p->im_status);
	}
	bInvalidateWithChildren(p->card->box);
	bRequestFrame(p->wnd);
}

static gboolean clock_tick(gpointer data);

static void update_status(struct bsh_top_panel *p)
{
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *clock = p->standby ? bsh_standby_format_clock(p->standby, now) :
		g_date_time_format(now, "%H:%M");
	const char *power = p->standby ? bsh_standby_power_label(p->standby) : "電池 --";
	gboolean seconds = p->standby && bsh_standby_clock_has_seconds(p->standby);
	/* Wake for the next second or the next minute, whichever the clock shows. */
	int ms = g_date_time_get_microsecond(now) / 1000;
	guint delay = seconds ? 1000 - ms :
		(60 - g_date_time_get_second(now)) * 1000 - ms;
	if (p->tick) g_source_remove(p->tick);
	p->tick = g_timeout_add(delay + 10, clock_tick, p);
	/* Repaint only what changed. */
	if (!g_strcmp0(clock, p->shown_clock) && !g_strcmp0(power, p->shown_power))
		return;
	g_free(p->shown_clock);
	p->shown_clock = g_strdup(clock);
	g_free(p->shown_power);
	p->shown_power = g_strdup(power);
	if (p->clock)
		bSetText(p->clock, clock);
	if (p->power)
		bSetText(p->power, power);
	bInvalidateWithChildren(p->card->box);
	bRequestFrame(p->wnd);
}

static gboolean clock_tick(gpointer data)
{
	struct bsh_top_panel *p = data;
	p->tick = 0;
	update_status(p);
	return G_SOURCE_REMOVE;
}

static void standby_changed(BshStandby *standby, struct bsh_top_panel *p)
{
	update_status(p);
}

void set_top_panel_standby(struct bsh_top_panel *p, BshStandby *standby)
{
	if (!p) return;
	if (p->standby_handler)
		g_signal_handler_disconnect(p->standby, p->standby_handler);
	g_set_object(&p->standby, standby);
	p->standby_handler = standby ? g_signal_connect(standby, "changed", G_CALLBACK(standby_changed), p) : 0;
	update_status(p);
}

struct bsh_top_panel *create_top_panel(struct wl_output *output, int height)
{
	bBox *boxes[4] = { 0 };
	struct bsh_top_panel *p = g_malloc0(sizeof(struct bsh_top_panel));

	p->wnd = bCreateLayerWindow("bananui-shell top panel",
			output, 0, height, ZWLR_LAYER_SHELL_V1_LAYER_TOP,
			0, 0, 0, 0,
			ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT,
			height, 0);
	if(!p->wnd){
		g_free(p);
		return NULL;
	}

	p->card = bBuildCard(bDefaultTheme(NULL),
			     "shell top panel",
			     4,
			     boxes);
	if (!p->card)
		g_error("Failed to build top panel card");
	if (boxes[0])
		bAddContent(boxes[0], p->im_icon = bCreateEmpty());
	if (boxes[1])
		bAddContent(boxes[1], p->im_status = bCreateEmpty());
	if (boxes[2])
		bAddContent(boxes[2], p->clock = bCreateEmpty());
	if (boxes[3])
		bAddContent(boxes[3], p->power = bCreateEmpty());

	bRegisterEventHandler(&p->wnd->redraw, top_panel_render, p);
	bRequestFrame(p->wnd);
	update_status(p);
	return p;
}

void destroy_top_panel(struct bsh_top_panel *p)
{
	if (p->tick) g_source_remove(p->tick);
	if (p->standby_handler) g_signal_handler_disconnect(p->standby, p->standby_handler);
	g_clear_object(&p->standby);
	g_free(p->shown_clock);
	g_free(p->shown_power);
	bDestroyWindow(p->wnd);
	bDestroyCard(p->card);
	g_free(p);
}
