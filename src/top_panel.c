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
#include "cellular_icon.h"
#include "shell_ini.h"

#define BATTERY_PERCENT_LOW 15

/*
 * Icon sizes. The symbolic glyphs fill their square differently (the Wi-Fi
 * fan is about 3/4 as tall as the signal bars or the battery), so each one
 * gets the size that makes the drawn glyphs about as tall as each other and
 * a little taller than the clock digits.
 */
#define ICON_CELL 11
#define ICON_WIFI 14
#define ICON_MANNER 12
#define ICON_BATTERY 11
#define ICON_IM 12

struct bsh_top_panel {
	bWindow *wnd;
	bCard *card;
	BshStandby *standby;
	gulong standby_handler;
	guint tick;
	guint feedback_watch, feedback_generation, refs;
	gboolean destroyed;
	GDBusProxy *feedback;
	char *shown_clock, *shown_power;
	const char *shown_cell, *shown_wifi, *shown_battery, *shown_manner;
	gulong data_handler;
	bContent *clock, *power, *battery_icon, *im_icon, *im_status, *cell, *wifi, *manner;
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
			bSetIcon(p->im_icon, "document-edit-symbolic", ICON_IM);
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
	BshCellularManager *cm = bsh_cellular_manager_get_default();
	return bsh_cellular_icon(bsh_cellular_manager_get_airplane_mode(cm),
		standby ? bsh_standby_cellular_signal(standby) : -1,
		standby && bsh_standby_operator_name(standby)[0],
		bsh_cellular_manager_get_data_active(cm),
		standby ? bsh_standby_cellular_technology(standby) : NULL);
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
static gboolean set_icon(bContent *content, const char **shown, const char *icon, int size)
{
	if (!content || !g_strcmp0(icon, *shown)) return FALSE;
	*shown = icon;
	if (icon) bSetIcon(content, icon, size);
	else bClearContent(content);
	return TRUE;
}

static const char *manner_icon(struct bsh_top_panel *p)
{
 g_autoptr(GVariant) value = p->feedback ? g_dbus_proxy_get_cached_property(p->feedback, "Profile") : NULL;
 if (!value || !g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) return NULL;
 const char *profile = g_variant_get_string(value, NULL);
 if (g_str_equal(profile, "quiet")) return "bananui-vibration-symbolic";
 if (g_str_equal(profile, "silent")) return "audio-volume-muted-symbolic";
 return NULL;
}

static void update_status(struct bsh_top_panel *p)
{
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *clock = p->standby ? bsh_standby_format_clock(p->standby, now) :
		g_date_time_format(now, "%H:%M");
	int percent = p->standby ? bsh_standby_battery_percent(p->standby) : -1;
	/* The icon already shows the level; the number takes width, so it is
	 * only shown when low unless [panel] battery-percent=true. */
	gboolean show_percent = percent >= 0 && (percent <= BATTERY_PERCENT_LOW ||
		bsh_shell_ini_get_boolean("panel", "battery-percent", FALSE));
	g_autofree char *power = show_percent ? g_strdup_printf("%d%%", percent) : NULL;
	gboolean seconds = p->standby && bsh_standby_clock_has_seconds(p->standby);
	/* Wake for the next second or the next minute, whichever the clock shows. */
	int ms = g_date_time_get_microsecond(now) / 1000;
	guint delay = seconds ? 1000 - ms :
		(60 - g_date_time_get_second(now)) * 1000 - ms;
	if (p->tick) g_source_remove(p->tick);
	p->tick = g_timeout_add(delay + 10, clock_tick, p);
	/* Repaint only what changed. */
	gboolean icons = set_icon(p->cell, &p->shown_cell, cell_icon(p->standby), ICON_CELL);
	icons |= set_icon(p->wifi, &p->shown_wifi, wifi_icon(p->standby), ICON_WIFI);
	icons |= set_icon(p->manner, &p->shown_manner, manner_icon(p), ICON_MANNER);
	icons |= set_icon(p->battery_icon, &p->shown_battery,
		p->standby ? bsh_standby_battery_icon(p->standby) : "battery-missing-symbolic", ICON_BATTERY);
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

typedef struct { struct bsh_top_panel *panel; guint generation; } FeedbackPending;

static void clear_feedback(struct bsh_top_panel *p)
{
 if (p->feedback) g_signal_handlers_disconnect_by_data(p->feedback, p);
 g_clear_object(&p->feedback);
}

static void feedback_changed(GDBusProxy *proxy, GVariant *changed, GStrv invalidated, gpointer data)
{
 update_status(data);
}

static void feedback_ready(GObject *source, GAsyncResult *result, gpointer data)
{
 FeedbackPending *pending = data;
 struct bsh_top_panel *p = pending->panel;
 g_autoptr(GError) error = NULL;
 GDBusProxy *proxy = g_dbus_proxy_new_finish(result, &error);
 if (!p->destroyed && pending->generation == p->feedback_generation && proxy) {
  g_set_object(&p->feedback, proxy);
  g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(feedback_changed), p);
  update_status(p);
 }
 g_clear_object(&proxy);
 if (--p->refs == 0) g_free(p);
 g_free(pending);
}

static void feedback_appeared(GDBusConnection *bus, const char *name, const char *owner, gpointer data)
{
 struct bsh_top_panel *p = data;
 FeedbackPending *pending = g_new0(FeedbackPending, 1);
 pending->panel = p;
 pending->generation = ++p->feedback_generation;
 p->refs++;
 clear_feedback(p);
 g_dbus_proxy_new(bus, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL, owner,
                  "/org/sigxcpu/Feedback", "org.sigxcpu.Feedback", NULL, feedback_ready, pending);
}

static void feedback_vanished(GDBusConnection *bus, const char *name, gpointer data)
{
 struct bsh_top_panel *p = data;
 p->feedback_generation++;
 clear_feedback(p);
 update_status(p);
}

struct bsh_top_panel *create_top_panel(struct wl_output *output, int height)
{
	bBox *boxes[8] = { 0 };
	struct bsh_top_panel *p = g_malloc0(sizeof(struct bsh_top_panel));

	p->refs = 1;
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
		bAddContent(boxes[6], p->manner = bCreateEmpty());
	p->feedback_watch = g_bus_watch_name(G_BUS_TYPE_SESSION, "org.sigxcpu.Feedback",
		G_BUS_NAME_WATCHER_FLAGS_NONE, feedback_appeared, feedback_vanished, p, NULL);
	p->data_handler = g_signal_connect(bsh_cellular_manager_get_default(), "notify::data-active",
					   G_CALLBACK(data_changed), p);

	bRegisterEventHandler(&p->wnd->redraw, top_panel_render, p);
	bRequestFrame(p->wnd);
	update_status(p);
	return p;
}

void destroy_top_panel(struct bsh_top_panel *p)
{
	p->destroyed = TRUE;
	if (p->feedback_watch) g_bus_unwatch_name(p->feedback_watch);
	clear_feedback(p);
	if (p->tick) g_source_remove(p->tick);
	if (p->standby_handler) g_signal_handler_disconnect(p->standby, p->standby_handler);
	if (p->data_handler) g_signal_handler_disconnect(bsh_cellular_manager_get_default(), p->data_handler);
	g_clear_object(&p->standby);
	g_free(p->shown_clock);
	g_free(p->shown_power);
	bDestroyWindow(p->wnd);
	bDestroyCard(p->card);
	if (--p->refs == 0) g_free(p);
}
