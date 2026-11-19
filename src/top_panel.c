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

#include <string.h>
#include <bananui/bananui.h>
#include "top_panel.h"
#include "layerwindow.h"
#include "cellular_manager.h"

struct bsh_top_panel {
	bWindow *wnd;
	bCard *card;
	BshStandby *standby;
	gulong standby_handler;
	guint tick;
	char *shown_clock, *shown_power, *shown_tech;
	const char *shown_cell, *shown_wifi, *shown_data, *shown_battery;
	gulong data_handler;
	bContent *clock, *power, *battery_icon, *im_icon, *im_status, *cell, *wifi, *data, *tech;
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

/* Signal 0-100 as one of the symbolic icon levels. */
static const char *level_icon(int signal, const char *const icons[5])
{
	return icons[signal <= 0 ? 0 : signal < 25 ? 1 : signal < 50 ? 2 : signal < 75 ? 3 : 4];
}

static const char *cell_icon(BshStandby *standby)
{
	static const char *const icons[5] = {
		"network-cellular-signal-none-symbolic", "network-cellular-signal-weak-symbolic",
		"network-cellular-signal-ok-symbolic", "network-cellular-signal-good-symbolic",
		"network-cellular-signal-excellent-symbolic" };
	if (bsh_cellular_manager_get_airplane_mode(bsh_cellular_manager_get_default()))
		return "airplane-mode-symbolic";
	int signal = standby ? bsh_standby_cellular_signal(standby) : -1;
	if (signal >= 0) return level_icon(signal, icons);
	/* Out of service; no modem at all shows nothing. */
	return standby && bsh_standby_operator_name(standby)[0] ?
		"network-cellular-offline-symbolic" : NULL;
}

/* Arrows while mobile data is up; with data off the bars still show the
 * registration that calls and SMS use. */
static const char *data_icon(void)
{
	BshCellularManager *cm = bsh_cellular_manager_get_default();
	return !bsh_cellular_manager_get_airplane_mode(cm) &&
		bsh_cellular_manager_get_data_active(cm) ?
		"network-transmit-receive-symbolic" : NULL;
}

/* The generation of the network the data call runs on, next to its arrows. */
static const char *data_label(BshStandby *standby)
{
	const char *t = standby && data_icon() ? bsh_standby_cellular_technology(standby) : NULL;
	if (!t) return NULL;
	if (!strcmp(t, "lte")) return "4G";
	if (!strcmp(t, "umts") || !strcmp(t, "hsdpa") || !strcmp(t, "hsupa") || !strcmp(t, "hspa+"))
		return "3G";
	if (!strcmp(t, "gprs") || !strcmp(t, "edge") || !strcmp(t, "gsm")) return "2G";
	return NULL;
}

static const char *wifi_icon(BshStandby *standby)
{
	static const char *const icons[5] = {
		"network-wireless-signal-none-symbolic", "network-wireless-signal-weak-symbolic",
		"network-wireless-signal-ok-symbolic", "network-wireless-signal-good-symbolic",
		"network-wireless-signal-excellent-symbolic" };
	int signal = standby ? bsh_standby_wifi_signal(standby) : -1;
	return signal >= 0 ? level_icon(signal, icons) : NULL;
}

/* Only when it changed: a new icon means a relayout. */
static gboolean set_icon(bContent *content, const char **shown, const char *icon)
{
	if (!content || !g_strcmp0(icon, *shown)) return FALSE;
	*shown = icon;
	if (icon) bSetIcon(content, icon, 16);
	else bClearContent(content);
	return TRUE;
}

static void update_status(struct bsh_top_panel *p)
{
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *clock = p->standby ? bsh_standby_format_clock(p->standby, now) :
		g_date_time_format(now, "%H:%M");
	int percent = p->standby ? bsh_standby_battery_percent(p->standby) : -1;
	g_autofree char *power = percent >= 0 ? g_strdup_printf("%d%%", percent) : NULL;
	gboolean seconds = p->standby && bsh_standby_clock_has_seconds(p->standby);
	/* Wake for the next second or the next minute, whichever the clock shows. */
	int ms = g_date_time_get_microsecond(now) / 1000;
	guint delay = seconds ? 1000 - ms :
		(60 - g_date_time_get_second(now)) * 1000 - ms;
	if (p->tick) g_source_remove(p->tick);
	p->tick = g_timeout_add(delay + 10, clock_tick, p);
	/* Repaint only what changed. */
	gboolean icons = set_icon(p->cell, &p->shown_cell, cell_icon(p->standby));
	icons |= set_icon(p->wifi, &p->shown_wifi, wifi_icon(p->standby));
	icons |= set_icon(p->data, &p->shown_data, data_icon());
	icons |= set_icon(p->battery_icon, &p->shown_battery,
		p->standby ? bsh_standby_battery_icon(p->standby) : "battery-missing-symbolic");
	const char *tech = data_label(p->standby);
	if (p->tech && g_strcmp0(tech, p->shown_tech)) {
		g_free(p->shown_tech);
		p->shown_tech = g_strdup(tech);
		if (tech) bSetText(p->tech, tech);
		else bClearContent(p->tech);
		icons = TRUE;
	}
	if (!icons && !g_strcmp0(clock, p->shown_clock) && !g_strcmp0(power, p->shown_power))
		return;
	if (g_strcmp0(clock, p->shown_clock)) {
		g_free(p->shown_clock);
		p->shown_clock = g_strdup(clock);
		if (p->clock) bSetText(p->clock, clock);
	}
	if (g_strcmp0(power, p->shown_power)) {
		g_free(p->shown_power);
		p->shown_power = g_strdup(power);
		if (p->power) {
			if (power) bSetText(p->power, power);
			else bClearContent(p->power);
		}
	}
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

static void data_changed(GObject *object, GParamSpec *pspec, struct bsh_top_panel *p)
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
	bBox *boxes[8] = { 0 };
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
			     8,
			     boxes);
	if (!p->card)
		g_error("Failed to build top panel card");
	if (boxes[0])
		bAddContent(boxes[0], p->im_icon = bCreateEmpty());
	if (boxes[1])
		bAddContent(boxes[1], p->im_status = bCreateEmpty());
	if (boxes[2])
		bAddContent(boxes[2], p->clock = bCreateEmpty());
	if (boxes[3]) {
		bAddContent(boxes[3], p->battery_icon = bCreateEmpty());
		bAddContent(boxes[3], p->power = bCreateEmpty());
	}
	if (boxes[4])
		bAddContent(boxes[4], p->cell = bCreateEmpty());
	if (boxes[5])
		bAddContent(boxes[5], p->wifi = bCreateEmpty());
	if (boxes[6])
		bAddContent(boxes[6], p->data = bCreateEmpty());
	if (boxes[7])
		bAddContent(boxes[7], p->tech = bCreateEmpty());
	p->data_handler = g_signal_connect(bsh_cellular_manager_get_default(), "notify::data-active",
					   G_CALLBACK(data_changed), p);

	bRegisterEventHandler(&p->wnd->redraw, top_panel_render, p);
	bRequestFrame(p->wnd);
	update_status(p);
	return p;
}

void destroy_top_panel(struct bsh_top_panel *p)
{
	if (p->tick) g_source_remove(p->tick);
	if (p->standby_handler) g_signal_handler_disconnect(p->standby, p->standby_handler);
	if (p->data_handler) g_signal_handler_disconnect(bsh_cellular_manager_get_default(), p->data_handler);
	g_clear_object(&p->standby);
	g_free(p->shown_clock);
	g_free(p->shown_power);
	g_free(p->shown_tech);
	bDestroyWindow(p->wnd);
	bDestroyCard(p->card);
	g_free(p);
}
