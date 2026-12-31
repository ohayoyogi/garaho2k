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
#define G_LOG_DOMAIN "bsh-homescreen"

#include <bananui/device.h>
#include <linux/input-event-codes.h>
#include <stdbool.h>
#include <fcntl.h>
#include <unistd.h>
#include <gio/gdesktopappinfo.h>
#define GNOME_DESKTOP_USE_UNSTABLE_API
#include <libgnome-desktop/gnome-wall-clock.h>
#include <bananui/bananui.h>
#include "cellular_manager.h"
#include "slot_dialog.h"
#include "slot_widget.h"
#include "shell.h"
#include "settings.h"
#include "layerwindow.h"
#include "window_manager.h"
#include "homescreen.h"
#include "radio_status.h"
#include "app_launch.h"
#include "standby.h"
#include "notification_manager.h"
#include "top_panel.h"
#include "battery_policy.h"
#include "power_request.h"
#include "shell_ini.h"
#include "sysd_client.h"
#include "notification.h"

#define NUM_APP_COLUMNS 3
#define NUM_APP_ROWS_PER_PAGE 4

enum bsh_homescreen_state {
	HOMESCREEN_HOME,
	HOMESCREEN_NOTIFICATIONS,
	HOMESCREEN_OVERVIEW,
	HOMESCREEN_WINDOWLIST,
	HOMESCREEN_APPS
};

struct app_list_app {
	GList *page;
	unsigned int x, y;
	GAppInfo *app_info;
	bBox *box;
	bContent *icon;
};

struct app_list_page {
	bCard *card;
	struct app_list_app apps[NUM_APP_ROWS_PER_PAGE][NUM_APP_COLUMNS];
};

struct bsh_homescreen {
	bool active, showed_slot_dialog, opening, sleeping;
	/* The canvas holds the standby as last drawn, with these running apps and
	 * toast on top: the next standby frame may redraw only what changed. */
	bool home_drawn;
	char *home_key;
	char *toast;
	char *splash; /* app name while a launch is pending, or NULL */
	guint toast_timer;
	struct wl_output *output;
	enum bsh_homescreen_state state;
	bWindow *wnd;
	bCard *home_card, *overview_card, *apps_card, *animated;
	bBox *overview_hints, *cellular_info;
	bContent *app_title;
	GList *pages;
	struct app_list_app *selected;
	GAppInfoMonitor *monitor;
	/* The desktop ids the app list shows, to notice changes the monitor misses. */
	char *applist_ids;
	GnomeWallClock *wall_clock;
	unsigned long slot_handler;
	BshStandby *standby;
	gulong standby_handler, notification_handler;
	guint notice_selected, pending_action, pending_notice;
	guint animation_timer;
	gint64 animate_until;
	char *pending_shortcut;
	struct bsh_radio_status *radio;
	BshBatteryPolicy battery_policy;
	guint battery_timer, battery_start, battery_popup_timer;
	BshNotification *battery_critical_popup;
};

static void battery_wake_lock(gboolean hold)
{
  if (g_getenv("BANANUI_TEST_POWER_SUPPLY_DIR")) return;
  if (geteuid() != 0) {
    bsh_sysd_hold(BSH_SYSD_LOW_BATTERY, hold);
    return;
  }
  const char *path = hold ? "/sys/power/wake_lock" : "/sys/power/wake_unlock";
  int fd = open(path, O_WRONLY | O_CLOEXEC);
  if (fd < 0) { g_debug("Battery wake lock unavailable"); return; }
  if (write(fd, "bananui-low-battery", 19) != 19)
    g_debug("Battery wake lock write failed");
  close(fd);
}

static gboolean battery_popup_free(gpointer data)
{
  g_object_unref(data);
  return G_SOURCE_REMOVE;
}

static gboolean battery_critical_popup_free(gpointer data)
{
  struct bsh_homescreen *hs = data;
  hs->battery_popup_timer = 0;
  g_clear_object(&hs->battery_critical_popup);
  return G_SOURCE_REMOVE;
}

static void battery_popup(struct bsh_homescreen *hs, gboolean low5, gboolean critical)
{
  BshNotification *popup = bsh_notification_new(critical ? NULL : "battery-low", FALSE);
  const char *summary = critical ? "電池残量がありません" :
    low5 ? "まもなく電源オフ" : "電池残量が少ない";
  const char *body = critical ? "電源を切ります" :
    low5 ? "充電してください（5%）" : "充電してください（15%）";
  bsh_notification_set(popup, summary, body, "battery-level-10-symbolic");
  if (critical) {
    bsh_notification_extend(popup, 10);
    hs->battery_critical_popup = popup;
    hs->battery_popup_timer = g_timeout_add_seconds(12, battery_critical_popup_free, hs);
  } else {
    g_timeout_add_seconds(6, battery_popup_free, popup);
  }
}

static gboolean battery_poweroff(gpointer data)
{
  struct bsh_homescreen *hs = data;
  hs->battery_timer = 0;
  /* Re-read immediately before requesting poweroff, including charger state. */
  bsh_standby_refresh_power(hs->standby);
  if (hs->battery_policy.pending) {
    hs->battery_policy.pending = FALSE;
    hs->battery_policy.requested = TRUE;
    if (!g_getenv("BANANUI_TEST_POWER_SUPPLY_DIR")) {
      if (!bsh_power_request("poweroff\n")) {
        hs->battery_policy.requested = FALSE;
        hs->battery_policy.have_first = FALSE;
      }
    } else {
      g_message("Test power supply: poweroff request suppressed");
    }
  }
  battery_wake_lock(FALSE);
  return G_SOURCE_REMOVE;
}

static void battery_sample(BshStandby *standby, int capacity, gboolean charging,
                           struct bsh_homescreen *hs)
{
  g_autofree char *path = bsh_shell_ini_path();
  g_autoptr(GKeyFile) file = g_key_file_new();
  g_autoptr(GError) error = NULL;
  g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, NULL);
  gboolean enabled = g_key_file_get_boolean(file, "power", "critical-poweroff", &error);
  if (error) { enabled = TRUE; g_clear_error(&error); }
  int threshold = g_key_file_get_integer(file, "power", "critical-percent", &error);
  if (error || threshold < 0 || threshold > 100) threshold = 2;
  guint actions = bsh_battery_policy_sample(&hs->battery_policy, capacity, charging,
                                            enabled, threshold, g_get_monotonic_time());
  if (actions & BSH_BATTERY_CANCEL) {
    if (hs->battery_timer) { g_source_remove(hs->battery_timer); hs->battery_timer = 0; }
    battery_wake_lock(FALSE);
    if (hs->battery_popup_timer) { g_source_remove(hs->battery_popup_timer); hs->battery_popup_timer = 0; }
    g_clear_object(&hs->battery_critical_popup);
    bsh_standby_message(standby, "電源オフを取り消しました");
  }
  if (actions & (BSH_BATTERY_WARN15 | BSH_BATTERY_WARN5 | BSH_BATTERY_START)) {
    const char *message = actions & BSH_BATTERY_START ? "電池残量がありません。電源を切ります" :
      actions & BSH_BATTERY_WARN5 ? "まもなく電源が切れます。充電してください（5%）" :
      "電池残量が少なくなっています（15%）";
    bsh_shell_wake(bsh_shell_get_default());
    BshNotificationManager *manager = bsh_shell_get_default()->notification_manager;
    if (manager && (actions & BSH_BATTERY_WARN15))
      bsh_notification_manager_add_battery_warning(manager, "電池残量が少なくなっています（15%）");
    if (manager && (actions & BSH_BATTERY_WARN5))
      bsh_notification_manager_add_battery_warning(manager, "まもなく電源が切れます。充電してください（5%）");
    if (actions & BSH_BATTERY_WARN15) battery_popup(hs, FALSE, FALSE);
    if (actions & BSH_BATTERY_WARN5) battery_popup(hs, TRUE, FALSE);
    if (actions & BSH_BATTERY_START) battery_popup(hs, FALSE, TRUE);
    bsh_standby_message(standby, message);
  }
  if (actions & BSH_BATTERY_START) {
    battery_wake_lock(TRUE);
    hs->battery_timer = g_timeout_add_seconds(10, battery_poweroff, hs);
  }
}

static gboolean battery_initial_sample(gpointer data)
{
  struct bsh_homescreen *hs = data;
  hs->battery_start = 0;
  bsh_standby_refresh_power(hs->standby);
  return G_SOURCE_REMOVE;
}

static void sync_cellular(struct bsh_homescreen *hs)
{
	BshCellularManager *cm = bsh_cellular_manager_get_default();
	g_autoptr(GPtrArray) slots = bsh_cellular_manager_get_sim_slots(cm);
	/* No wroomd: the radio status poll fills the cellular state. */
	if (!slots->len && !bsh_cellular_manager_uses_mm()) return;
	for (guint i = 0; i < slots->len; i++) {
		WroomdDBusWroomdSlot *slot = g_ptr_array_index(slots, i);
		if (!wroomd_dbus_wroomd_slot_get_card_present(slot) ||
		    !wroomd_dbus_wroomd_slot_get_priority(slot)) continue;
		gboolean registered = !g_strcmp0(wroomd_dbus_wroomd_slot_get_network_state(slot), "registered");
		bsh_standby_set_cellular(hs->standby,
			registered ? wroomd_dbus_wroomd_slot_get_network_operator(slot) : "圏外",
			registered ? (int)wroomd_dbus_wroomd_slot_get_signal(slot) : -1);
		bsh_standby_set_cellular_technology(hs->standby,
			registered ? wroomd_dbus_wroomd_slot_get_network_technology(slot) : NULL);
		return;
	}
	bsh_standby_set_cellular(hs->standby, "", -1);
	bsh_standby_set_cellular_technology(hs->standby, NULL);
}

static void standby_changed(BshStandby *standby, struct bsh_homescreen *hs)
{
	if (hs->wnd) bRequestFrame(hs->wnd);
}

static void notifications_changed(BshNotificationManager *manager, struct bsh_homescreen *hs)
{
	guint count = bsh_notification_manager_count(manager);
	hs->notice_selected = count ? MIN(hs->notice_selected, count - 1) : 0;
	if (hs->wnd) bRequestFrame(hs->wnd);
}

/* Launch outside the key handler: layer-window creation can dispatch Wayland. */
static gboolean run_pending_action(gpointer data)
{
	struct bsh_homescreen *hs = data;
	BshShell *shell = bsh_shell_get_default();
	g_autoptr(GError) error = NULL;
	gboolean launched = FALSE;
	hs->pending_action = 0;
	if (hs->pending_notice) {
		bsh_app_launch_cancel();
		gboolean launch_queued;
		launched = bsh_notification_manager_activate(shell->notification_manager,
							 hs->pending_notice, &launch_queued, &error);
		hs->pending_notice = 0;
		if (launch_queued)
			return G_SOURCE_REMOVE;
	} else if (hs->pending_shortcut && hs->pending_shortcut[0] &&
		   !strchr(hs->pending_shortcut, '/')) {
		g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new(hs->pending_shortcut);
		if (app) {
			g_clear_pointer(&hs->pending_shortcut, g_free);
			bsh_app_launch(app);
			return G_SOURCE_REMOVE;
		}
		g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
				    "対応するアプリが見つかりません");
	} else {
		g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
				    "ショートカットが設定されていません");
	}
	g_clear_pointer(&hs->pending_shortcut, g_free);
	if (launched) homescreen_hide(hs);
	else bsh_standby_message(hs->standby, error ? error->message : "開けませんでした");
	return G_SOURCE_REMOVE;
}

static void queue_action(struct bsh_homescreen *hs, guint notice, const char *shortcut)
{
	if (hs->pending_action) return;
	hs->pending_notice = notice;
	hs->pending_shortcut = g_strdup(shortcut);
	hs->pending_action = g_idle_add(run_pending_action, hs);
}

static char *applist_ids(void);
static void regenerate_applist(GAppInfoMonitor *monitor, struct bsh_homescreen *hs);

static inline bCard *get_selected_card(struct bsh_homescreen *hs)
{
	struct app_list_page *page = hs->selected->page->data;
	return page->card;
}

/*
 * Going home closes the apps, so whatever still has a window is in the background on
 * purpose (a suspended Java app) or did not close: list it at the bottom of the home
 * screen, so that nothing runs unseen.
 */
static char *running_text(void)
{
	BshShell *shell = bsh_shell_get_default();
	g_autoptr(GPtrArray) names = NULL;
	if (!shell->window_manager)
		return NULL;
	names = window_manager_running_apps(shell->window_manager);
	if (!names->len)
		return NULL;
	g_ptr_array_add(names, NULL);
	return g_strjoinv("、", (char **)names->pdata);
}

static void render_running(struct bsh_homescreen *hs, const char *text)
{
	g_autofree char *line = NULL;
	cairo_t *cr = hs->wnd->renderer;
	PangoLayout *layout;
	PangoFontDescription *font;
	int w, h;

	if (!text)
		return;
	layout = pango_cairo_create_layout(cr);
	font = pango_font_description_from_string("Sans 10");
	pango_layout_set_font_description(layout, font);
	pango_layout_set_width(layout, (hs->wnd->width - 16) * PANGO_SCALE);
	pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
	line = g_strdup_printf("実行中: %s", text);
	pango_layout_set_text(layout, line, -1);
	pango_layout_get_pixel_size(layout, &w, &h);
	cairo_set_source_rgba(cr, .1, .25, .45, .9);
	cairo_rectangle(cr, 0, hs->wnd->height - h - 38, hs->wnd->width, h + 8);
	cairo_fill(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_move_to(cr, 8, hs->wnd->height - h - 34);
	pango_cairo_show_layout(cr, layout);
	pango_font_description_free(font);
	g_object_unref(layout);
}

static void render_toast(struct bsh_homescreen *hs)
{
	if (!hs->toast) return;
	cairo_t *cr = hs->wnd->renderer;
	cairo_set_source_rgba(cr, .02, .08, .12, .95);
	cairo_rectangle(cr, 4, hs->wnd->height - 100, hs->wnd->width - 8, 85);
	cairo_fill(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	g_autoptr(PangoLayout) layout = pango_cairo_create_layout(cr);
	PangoFontDescription *font = pango_font_description_from_string("Sans 12");
	pango_layout_set_font_description(layout, font);
	pango_font_description_free(font);
	pango_layout_set_width(layout, (hs->wnd->width - 24) * PANGO_SCALE);
	pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
	pango_layout_set_height(layout, -3);
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	pango_layout_set_text(layout, hs->toast, -1);
	cairo_move_to(cr, 12, hs->wnd->height - 90);
	pango_cairo_show_layout(cr, layout);
}

static void render_splash(struct bsh_homescreen *hs)
{
	cairo_t *cr = hs->wnd->renderer;
	int w, h;
	cairo_set_source_rgb(cr, 0.2, 0.2, 0.2);
	cairo_paint(cr);
	g_autoptr(PangoLayout) layout = pango_cairo_create_layout(cr);
	PangoFontDescription *font = pango_font_description_from_string("Sans Bold 16");
	pango_layout_set_font_description(layout, font);
	pango_font_description_free(font);
	pango_layout_set_width(layout, (hs->wnd->width - 24) * PANGO_SCALE);
	pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
	pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
	pango_layout_set_height(layout, -2);
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	pango_layout_set_text(layout, hs->splash, -1);
	pango_layout_get_pixel_size(layout, &w, &h);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_move_to(cr, 12, hs->wnd->height / 2 - h);
	pango_cairo_show_layout(cr, layout);
	font = pango_font_description_from_string("Sans 11");
	pango_layout_set_font_description(layout, font);
	pango_font_description_free(font);
	pango_layout_set_text(layout, "起動しています…", -1);
	cairo_set_source_rgb(cr, .8, .8, .8);
	cairo_move_to(cr, 12, hs->wnd->height / 2 + 8);
	pango_cairo_show_layout(cr, layout);
}

static void stop_animation(struct bsh_homescreen *hs)
{
	if (hs->animation_timer) {
		g_source_remove(hs->animation_timer);
		hs->animation_timer = 0;
	}
}

static gboolean animate_next_frame(gpointer data)
{
	struct bsh_homescreen *hs = data;
	hs->animation_timer = 0;
	if (hs->active && hs->wnd && hs->state == HOMESCREEN_HOME)
		bRequestFrame(hs->wnd);
	return G_SOURCE_REMOVE;
}

static int homescreen_render(void *param, void *data)
{
	struct bsh_homescreen *hs = data;
	BshNotificationManager *manager = bsh_shell_get_default()->notification_manager;
	if (!hs->wnd)
		return 1;
	stop_animation(hs);
	if (hs->splash && hs->active) {
		/* A launch is pending: a plain screen that the app's window replaces. */
		bsh_standby_flash_pause(hs->standby);
		hs->home_drawn = false;
		render_splash(hs);
		render_toast(hs);
		return 1;
	}
	if (!hs->active || hs->state != HOMESCREEN_HOME) bsh_standby_flash_pause(hs->standby);
	/* The window keeps its canvas between frames for the standby; everything else
	 * starts from a transparent one. */
	if (hs->state != HOMESCREEN_HOME) {
		hs->home_drawn = false;
		cairo_save(hs->wnd->renderer);
		cairo_set_operator(hs->wnd->renderer, CAIRO_OPERATOR_CLEAR);
		cairo_paint(hs->wnd->renderer);
		cairo_restore(hs->wnd->renderer);
	}
	if (hs->state == HOMESCREEN_HOME || hs->state == HOMESCREEN_NOTIFICATIONS) {
		guint count = bsh_notification_manager_count(manager);
		if (hs->state == HOMESCREEN_HOME) {
			g_autoptr(GDateTime) now = g_date_time_new_now_local();
			guint interval = bsh_standby_frame_interval(hs->standby);
			/* Moving only for a while after a wake or a key saves power;
			 * the frame after that is a still one. */
			gboolean animating = hs->active && !hs->sleeping && interval &&
				g_get_monotonic_time() < hs->animate_until;
			bsh_standby_set_animating(hs->standby, animating);
			const BshStoredNotification *latest = bsh_notification_manager_get(manager, 0);
			g_autofree char *running = running_text();
			g_autofree char *key = g_strdup_printf("%s\x1f%s", running ? running : "",
				hs->toast ? hs->toast : "");
			bool reuse = hs->home_drawn && !g_strcmp0(key, hs->home_key);
			cairo_rectangle_t damage;
			cairo_save(hs->wnd->renderer);
			gboolean partial = bsh_standby_draw_update(hs->standby, hs->wnd->renderer,
				hs->wnd->width, hs->wnd->height, now, count,
				latest ? latest->summary : "", reuse, &damage);
			/* Within the clip of a partial frame. */
			render_running(hs, running);
			render_toast(hs);
			cairo_restore(hs->wnd->renderer);
			if (partial)
				bLayerSetDamage(hs->wnd, damage.x, damage.y, damage.width, damage.height);
			hs->home_drawn = true;
			g_free(hs->home_key);
			hs->home_key = g_steal_pointer(&key);
			/* One timer per presented frame. With no Wayland frame callbacks
			 * (blanked/occluded output), this never becomes a busy loop. */
			if (hs->active && animating)
				hs->animation_timer = g_timeout_add(interval, animate_next_frame, hs);
			return 1;
		} else {
			g_autofree BshStandbyNotice *rows = g_new0(BshStandbyNotice, count);
			for (guint i = 0; i < count; i++) {
				const BshStoredNotification *entry = bsh_notification_manager_get(manager, i);
				rows[i] = (BshStandbyNotice) { entry->app_name, entry->summary, entry->body };
			}
			bsh_standby_draw_notices(hs->standby, hs->wnd->renderer,
				hs->wnd->width, hs->wnd->height, rows, count, hs->notice_selected);
		}
		render_toast(hs);
		return 1;
	}
	if (hs->active && hs->state != HOMESCREEN_WINDOWLIST) {
		/* TODO show a real wallpaper */
		cairo_set_source_rgb(hs->wnd->renderer, 0.2, 0.2, 0.2);
		cairo_paint(hs->wnd->renderer);
	}
	if(hs->animated){
		bRenderCard(hs->wnd, hs->animated);
	}
	switch(hs->state){
		case HOMESCREEN_HOME:
		case HOMESCREEN_NOTIFICATIONS:
			bRenderCard(hs->wnd, hs->home_card);
			break;
		case HOMESCREEN_OVERVIEW:
			bRenderCard(hs->wnd, hs->overview_card);
			break;
		case HOMESCREEN_WINDOWLIST:
			break;
		case HOMESCREEN_APPS:
			bRenderCard(hs->wnd, hs->apps_card);
			if(hs->selected){
				bRenderCard(hs->wnd, get_selected_card(hs));
			}
			break;
	}
	render_toast(hs);
	if(hs->animated && bAnimationComplete(hs->animated)){
		hs->animated = NULL;
	}
	return 1;
}

gboolean homescreen_visible(struct bsh_homescreen *hs)
{
	return hs->wnd != NULL;
}

static int homescreen_open(struct bsh_homescreen *hs);

static void window_switcher_start(struct bsh_homescreen *hs)
{
	hs->state = HOMESCREEN_WINDOWLIST;
	bTranslateCard(hs->overview_card, -hs->wnd->width, 0, 0.2);
	hs->animated = hs->overview_card;
	bRequestFrame(hs->wnd);
}

static void set_selected_app(struct bsh_homescreen *hs,
		struct app_list_app *app)
{
	if (hs->selected)
		bBindStyle(hs->selected->box, "shell applist app");
	hs->selected = app;
	if (app) {
		bBindStyle(app->box, "shell applist app :selected");
		bSetText(hs->app_title,
			 g_app_info_get_display_name(app->app_info));
	}
}

static void handle_direction_key(struct bsh_homescreen *hs,
		xkb_keysym_t sym)
{
	struct app_list_app *app = hs->selected;
	struct app_list_page *page;
	unsigned int x, y;
	if(!app) return;
	page = app->page->data;
	x = app->x;
	y = app->y;
	if(sym == XKB_KEY_Up){
		if(y > 0){
			y--;
		}
		else if(app->page->next){
			/* pages are stored in reverse order */
			page = app->page->next->data;
			y = NUM_APP_ROWS_PER_PAGE-1;
			/*
			 * this page wouldn't exist if the previous page
			 * weren't full
			 */
			g_assert(page->apps[y][x].box);
		}
		else {
			/* find nearset app on last page with x <= app->x */
			page = hs->pages->data;
			for(y = NUM_APP_ROWS_PER_PAGE-1; ; y--){
				for(x = app->x; ; x--){
					if(page->apps[y][x].box)
						goto found;
					if(x == 0) break;
				}
				g_assert(y != 0); /* empty page? */
			}
		}
	}
	else if(sym == XKB_KEY_Down){
		if(y < NUM_APP_ROWS_PER_PAGE-1 && page->apps[y+1][0].box){
			y++;
		}
		else if(app->page->prev){
			/* pages are stored in reverse order */
			page = app->page->prev->data;
			y = 0;
		}
		else {
			/* go to first page */
			page = g_list_last(hs->pages)->data;
			y = 0;
			/* no row can be longer than the first row */
			g_assert(page->apps[y][x].box);
		}
		/* find nearest app with x <= app->x */
		for(x = app->x; ; x--){
			if(page->apps[y][x].box) break;
			g_assert(x != 0); /* empty page? */
		}
	}
	else if(sym == XKB_KEY_Left){
		if(x > 0){
			x--;
		}
		else if(y > 0){
			x = NUM_APP_COLUMNS-1;
			y--;
		}
		else if(app->page->next){
			/* pages are stored in reverse order */
			page = app->page->next->data;
			x = NUM_APP_COLUMNS-1;
			y = NUM_APP_ROWS_PER_PAGE-1;
			/*
			 * this page wouldn't exist if the previous page
			 * weren't full
			 */
			g_assert(page->apps[y][x].box);
		}
		else {
			/* find last app on last page */
			page = hs->pages->data;
			for(y = NUM_APP_ROWS_PER_PAGE-1; ; y--){
				for(x = NUM_APP_COLUMNS-1; ; x--){
					if(page->apps[y][x].box)
						goto found;
					if(x == 0) break;
				}
				g_assert(y != 0); /* empty page? */
			}
		}
	}
	else if(sym == XKB_KEY_Right){
		if(x < NUM_APP_COLUMNS-1 && page->apps[y][x+1].box){
			x++;
		}
		else if(y < NUM_APP_ROWS_PER_PAGE-1 && page->apps[y+1][0].box){
			x = 0;
			y++;
		}
		else if(app->page->prev){
			/* pages are stored in reverse order */
			page = app->page->prev->data;
			y = 0;
			x = 0;
			g_assert(page->apps[y][x].box); /* empty page? */
		}
		else {
			/* go to first page */
			page = g_list_last(hs->pages)->data;
			y = 0;
			x = 0;
			g_assert(page->apps[y][x].box); /* empty page? */
		}
	}
found:
	bAnimateCardWith(page->card, hs->apps_card);
	set_selected_app(hs, &page->apps[y][x]);
	bRequestFrame(hs->wnd);
}

static void handle_launch(struct bsh_homescreen *hs)
{
	if (hs->selected)
		bsh_app_launch(G_DESKTOP_APP_INFO(hs->selected->app_info));
}

static int homescreen_handle_key(void *param, void *data)
{
	BshShell *shell = bsh_shell_get_default();
	struct bsh_homescreen *hs = data;
	bKeyEvent normalized = *(bKeyEvent *)param;
	bKeyEvent *ev = &normalized;
	bDeviceRole role = bDeviceKeyRole(ev->keycode - 8);
	/* Virtual keyboards may assign arbitrary keycodes in their keymap. */
	if (role == B_DEVICE_NONE && ev->sym >= XKB_KEY_F1 && ev->sym <= XKB_KEY_F12)
		role = bDeviceKeyRole(ev->sym <= XKB_KEY_F10 ? KEY_F1 + ev->sym - XKB_KEY_F1 :
			KEY_F11 + ev->sym - XKB_KEY_F11);
	if (role >= B_DEVICE_0 && role <= B_DEVICE_9)
		ev->sym = XKB_KEY_0 + role - B_DEVICE_0;
	else switch (role) {
	case B_DEVICE_UP: ev->sym = XKB_KEY_Up; break;
	case B_DEVICE_DOWN: ev->sym = XKB_KEY_Down; break;
	case B_DEVICE_LEFT: ev->sym = XKB_KEY_Left; break;
	case B_DEVICE_RIGHT: ev->sym = XKB_KEY_Right; break;
	case B_DEVICE_OK: ev->sym = XKB_KEY_Return; break;
	case B_DEVICE_CLEAR: ev->sym = BANANUI_KEY_Back; break;
	case B_DEVICE_END: ev->sym = BANANUI_KEY_EndCall; break;
	case B_DEVICE_STAR: ev->sym = BANANUI_KEY_Star; break;
	case B_DEVICE_POUND: ev->sym = BANANUI_KEY_Pound; break;
	default: break;
	}

	/* The window may already be hidden (an app mapped over it) while a key
	 * sent to it is still being delivered: there is nothing left to drive. */
	if (!hs->wnd)
		return 1;

	if(hs->state == HOMESCREEN_HOME){
		if (bsh_app_launch_pending() && (ev->sym == BANANUI_KEY_Back ||
		    ev->sym == BANANUI_KEY_EndCall)) {
			bsh_app_launch_cancel();
			return 1;
		}
		if (role == B_DEVICE_SOFT_LEFT) {
			queue_action(hs, 0, bsh_standby_shortcut(hs->standby, FALSE));
		} else if (role == B_DEVICE_SOFT_RIGHT) {
			queue_action(hs, 0, bsh_standby_shortcut(hs->standby, TRUE));
		} else if (ev->sym == XKB_KEY_Up) {
			/* Up: the quick settings; Down: the notifications, which the standby
			 * shows at the bottom of the screen. */
			bsh_app_launch_cancel();
			settings_show(shell->settings);
		} else if (ev->sym == XKB_KEY_Down) {
			hs->state = HOMESCREEN_NOTIFICATIONS;
			hs->notice_selected = 0;
			bRequestFrame(hs->wnd);
		} else if (ev->sym == XKB_KEY_1 ||
			ev->sym == XKB_KEY_2 ||
			ev->sym == XKB_KEY_3 ||
			ev->sym == XKB_KEY_4 ||
			ev->sym == XKB_KEY_5 ||
			ev->sym == XKB_KEY_6 ||
			ev->sym == XKB_KEY_7 ||
			ev->sym == XKB_KEY_8 ||
			ev->sym == XKB_KEY_9 ||
			ev->sym == BANANUI_KEY_Star ||
			ev->sym == XKB_KEY_0 ||
			ev->sym == BANANUI_KEY_Pound)
		{
			bsh_app_launch_cancel();
			bsh_dialer_show(shell->dialer);
			bsh_dialer_key(shell->dialer, ev->sym);
		}
		else if(ev->sym == XKB_KEY_Return)
		{
			g_autofree char *ids = applist_ids();
			if (g_strcmp0(ids, hs->applist_ids) != 0)
				regenerate_applist(NULL, hs);
			/* The app list appears at once: no slide or fade. */
			bFadeCard(hs->home_card, 0, 0);

			bTranslateCard(hs->apps_card, 0, 0, 0);
			bFadeCard(hs->apps_card, 1, 0);

			if(hs->selected){
				bAnimateCardWith(get_selected_card(hs),
						hs->apps_card);
			}
			hs->animated = NULL;
			hs->state = HOMESCREEN_APPS;
			bRequestFrame(hs->wnd);
		}
	}
	else if (hs->state == HOMESCREEN_NOTIFICATIONS) {
		BshNotificationManager *manager = shell->notification_manager;
		guint count = bsh_notification_manager_count(manager);
		const BshStoredNotification *entry = bsh_notification_manager_get(manager, hs->notice_selected);
		/* Up from the first notification leaves the list, the way Down entered it. */
		if (ev->sym == XKB_KEY_Up && !hs->notice_selected) hs->state = HOMESCREEN_HOME;
		else if (ev->sym == XKB_KEY_Up) hs->notice_selected--;
		else if (ev->sym == XKB_KEY_Down && hs->notice_selected + 1 < count) hs->notice_selected++;
		else if (entry && ev->sym == XKB_KEY_Return) queue_action(hs, entry->id, NULL);
		else if (entry && (role == B_DEVICE_SOFT_LEFT || ev->sym == XKB_KEY_Delete))
			bsh_notification_manager_dismiss(manager, entry->id);
		else if (ev->sym == BANANUI_KEY_Back || ev->sym == BANANUI_KEY_EndCall ||
			 role == B_DEVICE_SOFT_RIGHT)
			hs->state = HOMESCREEN_HOME;
		bRequestFrame(hs->wnd);
	}
	else if (hs->state == HOMESCREEN_WINDOWLIST) {
		if(ev->sym == XKB_KEY_Up){
			window_manager_close(shell->window_manager);
		} else if (ev->sym == XKB_KEY_Right) {
			window_manager_go_next(shell->window_manager);
		} else if(ev->sym == XKB_KEY_Left) {
			window_manager_go_prev(shell->window_manager);
		} else if (ev->sym == XKB_KEY_Down) {
			homescreen_show(hs);
		} else if (ev->sym == XKB_KEY_Return) {
			if (window_manager_has_window(shell->window_manager)) {
				bsh_app_launch_cancel();
				bTranslateCard(hs->home_card, 0, 0, 0);
				bFadeCard(hs->home_card, 1, 0);
				hs->state = HOMESCREEN_HOME;
				homescreen_hide(hs);
			}
		} else if (ev->sym == BANANUI_KEY_Back || ev->sym == BANANUI_KEY_EndCall) {
			bTranslateCard(hs->overview_card, 0, 0, 0.2);
			hs->state = HOMESCREEN_OVERVIEW;
			bRequestFrame(hs->wnd);
		}
	}
	else if (hs->state == HOMESCREEN_OVERVIEW) {
		if(ev->sym == XKB_KEY_Up){
			/*
			 * When overview is triggered from homescreen,
			 * we want to go back to homescreen state.
			 * Otherwise we want to hide our window.
			 */
			if(hs->active){
				homescreen_show(hs);
			}
			bsh_app_launch_cancel();
			settings_show(shell->settings);
			if(!hs->active) {
				homescreen_hide(hs);
			}
		}
		else if(ev->sym == XKB_KEY_Down){
			homescreen_show(hs);
		}
		else if(ev->sym == XKB_KEY_Right){
			g_idle_add_once((GSourceOnceFunc)window_switcher_start, hs);
		}
		else if(ev->sym == BANANUI_KEY_Back || ev->sym == BANANUI_KEY_EndCall){
			if(hs->active){
				homescreen_show(hs);
			}
			else {
				homescreen_hide(hs);
			}
		}
	}
	else if(hs->state == HOMESCREEN_APPS){
		if(ev->sym == XKB_KEY_Left ||
				ev->sym == XKB_KEY_Right ||
				ev->sym == XKB_KEY_Up ||
				ev->sym == XKB_KEY_Down)
		{
			handle_direction_key(hs, ev->sym);
		}
		else if(ev->sym == XKB_KEY_Return)
		{
			handle_launch(hs);
			/* homescreen might be gone by now */
			return 0;
		}
		else if(ev->sym == BANANUI_KEY_Back ||
				ev->sym == BANANUI_KEY_EndCall)
		{
			/* back to the home screen at once, as homescreen_show */
			bFadeCard(hs->apps_card, 0, 0);

			bTranslateCard(hs->home_card, 0, 0, 0);
			bFadeCard(hs->home_card, 1, 0);

			hs->animated = NULL;

			if(hs->pages){
				struct app_list_page *first_page =
					g_list_last(hs->pages)->data;
				set_selected_app(hs, &first_page->apps[0][0]);
			}
			hs->state = HOMESCREEN_HOME;
			bRequestFrame(hs->wnd);
		}
	}
	return 1;
}

/* The display went off: stop reading the radio state until it is back. */
void homescreen_sleep(struct bsh_homescreen *hs)
{
	hs->sleeping = true;
	bsh_standby_flash_pause(hs->standby);
	stop_animation(hs);
	bsh_radio_status_set_active(hs->radio, FALSE);
	bsh_cellular_manager_set_power_save(bsh_cellular_manager_get_default(), TRUE);
}

/* Restart the standby animation: the screen came on, or a key was pressed. */
void homescreen_wake(struct bsh_homescreen *hs)
{
	hs->sleeping = false;
	bsh_radio_status_set_active(hs->radio, TRUE);
	bsh_cellular_manager_set_power_save(bsh_cellular_manager_get_default(), FALSE);
	guint seconds = bsh_standby_animation_seconds(hs->standby);
	hs->animate_until = seconds ?
		g_get_monotonic_time() + seconds * G_USEC_PER_SEC : G_MAXINT64;
	if (hs->active && hs->wnd && hs->state == HOMESCREEN_HOME && !hs->animation_timer)
		bRequestFrame(hs->wnd);
}

void homescreen_hide(struct bsh_homescreen *hs)
{
	bWindow *wnd = hs->wnd;
	stop_animation(hs);
	bsh_standby_flash_pause(hs->standby);
	hs->active = false;
	if(!wnd) return;
	g_debug("Closing homescreen");
	hs->wnd = NULL;
	bDestroyWindow(wnd); /* does not return if inside event handler */
}

static int homescreen_open(struct bsh_homescreen *hs)
{
	if(hs->wnd) return 0;
	/* Creating the window dispatches Wayland events. One of them (the app in
	 * front closing, say) can show the homescreen again: that nested call
	 * must not make a second window, which would be left over on top. */
	if(hs->opening) return -1;
	hs->opening = true;
	/* The standby paints every pixel; the overview over an app does not. */
	hs->wnd = (hs->active ? bCreateOpaqueLayerWindow : bCreateLayerWindow)(
			"bananui-shell homescreen",
			hs->output, 0, 0, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
			30, 0, 0, 0,
			ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM,
			-1, 1);
	hs->opening = false;
	if(!hs->wnd){
		g_critical("Failed to open homescreen window");
		return -1;
	}

	bRegisterEventHandler(&hs->wnd->keydown, homescreen_handle_key, hs);
	bRegisterEventHandler(&hs->wnd->redraw, homescreen_render, hs);
	hs->home_drawn = false;
	bLayerSetKeepCanvas(hs->wnd, 1);
	return 0;
}

void homescreen_show(struct bsh_homescreen *hs)
{
	BshShell *shell = bsh_shell_get_default();
	if (!hs->notification_handler && shell->notification_manager)
		hs->notification_handler = g_signal_connect(shell->notification_manager, "changed",
			G_CALLBACK(notifications_changed), hs);

	settings_hide_now(shell->settings);
	
	g_debug("Opening homescreen");
	hs->active = true;
	homescreen_wake(hs);

	if(homescreen_open(hs) < 0) return;

	/* The home screen appears at once: no slide or fade (it got in the way). */
	switch (hs->state) {
	case HOMESCREEN_NOTIFICATIONS:
		hs->state = HOMESCREEN_HOME;
		break;
	case HOMESCREEN_APPS:
		bFadeCard(hs->apps_card, 0, 0);
		/* fallthrough */
	case HOMESCREEN_OVERVIEW:
		bFadeCard(hs->overview_card, 0, 0);
		/* fallthrough */
	case HOMESCREEN_WINDOWLIST:
		hs->state = HOMESCREEN_HOME;
		break;
	default:
		break;
	}
	hs->animated = NULL;
	bTranslateCard(hs->home_card, 0, 0, 0);
	bFadeCard(hs->home_card, 1, 0);

	bRequestFrame(hs->wnd);
}

void homescreen_show_overview(struct bsh_homescreen *hs)
{
	BshShell *shell = bsh_shell_get_default();

	settings_hide_now(shell->settings);
	if(hs->wnd && hs->state == HOMESCREEN_OVERVIEW) return;

	g_debug("Opening overview");

	if(homescreen_open(hs) < 0) return;

	hs->state = HOMESCREEN_OVERVIEW;
	bsh_standby_flash_pause(hs->standby);
	bTranslateCard(hs->overview_card, 0, 0, 0);
	bFadeCard(hs->overview_card, 0, 0);
	bFadeCard(hs->overview_card, 1, 0.15);

	bRequestFrame(hs->wnd);
}

static void destroy_page(void *ptr)
{
	struct app_list_page *page = ptr;
	for (guint y = 0; y < NUM_APP_ROWS_PER_PAGE; y++)
		for (guint x = 0; x < NUM_APP_COLUMNS; x++)
			g_clear_object(&page->apps[y][x].app_info);
	bDestroyCard(page->card);
	g_free(page);
}

static void app_create_widgets(struct app_list_app *app, bBox *row)
{
	bBox *iconbox = NULL;
	bContent *icon = NULL;
	GIcon *gicon = g_app_info_get_icon(app->app_info);
	app->box = bBuildBox(bDefaultTheme(NULL),
			     "shell applist app",
			     1,
			     &iconbox);
	if (!app->box) {
		/* placeholder */
		app->box = bCreateBox("shell applist app");
		bAddBox(row, app->box);
		return;
	}
	bAddBox(row, app->box);
	if (!iconbox)
		return;
	if (G_IS_THEMED_ICON(gicon)) {
		const char * const *names =
			g_themed_icon_get_names(G_THEMED_ICON(gicon));
		for (; *names && !icon; names++) {
			icon = bCreateIcon(*names, 56);
		}
	}
	else if (G_IS_FILE_ICON(gicon)) {
		GFile *file = g_file_icon_get_file(G_FILE_ICON(gicon));
		char *path = g_file_get_path(file);
		icon = bCreateIcon(path, 56);
		if (!icon)
			g_warning("Failed to load image %s\n", path);
		g_free(path);
	}
	if (!icon) {
		icon = bCreateIcon("image-missing", 56);
		if (!icon) {
			g_warning("Failed to load image-missing icon");
			return;
		}
	}
	bAddContent(iconbox, icon);
}

/* An app is offered unless it needs a part this phone lacks (X-Bananui-Requires). */
static gboolean app_offered(GAppInfo *app)
{
	g_autofree char *part = G_IS_DESKTOP_APP_INFO(app) ?
		g_desktop_app_info_get_string(G_DESKTOP_APP_INFO(app), "X-Bananui-Requires") : NULL;
	return g_app_info_should_show(app) && !bDeviceLacks(part);
}

/* The ids of the apps to show, in order. GLib hides an app whose Exec program is not
 * installed, and installing that program later (after its desktop file) changes no
 * desktop file, so the monitor never fires for it. */
static char *applist_ids(void)
{
	GList *apps = g_app_info_get_all();
	GString *ids = g_string_new(NULL);
	for (GList *app = apps; app; app = app->next) {
		if (app_offered(G_APP_INFO(app->data)))
			g_string_append_printf(ids, "%s\n", g_app_info_get_id(G_APP_INFO(app->data)));
	}
	g_list_free_full(apps, g_object_unref);
	return g_string_free(ids, FALSE);
}

static void regenerate_applist(GAppInfoMonitor *monitor,
		struct bsh_homescreen *hs)
{
	struct app_list_page *page = NULL;
	struct app_list_app *first_app = NULL;
	GList *apps, *app;
	bBox *rows = NULL, *row = NULL;
	unsigned int x = 0, y = 0;

	set_selected_app(hs, NULL);
	hs->animated = NULL;
	g_clear_list(&hs->pages, destroy_page);

	g_free(hs->applist_ids);
	hs->applist_ids = applist_ids();
	apps = g_app_info_get_all();
	for (app = apps; app; app = app->next) {
		if (!app_offered(G_APP_INFO(app->data)))
			continue;
		if (!page) {
			page = g_new0(struct app_list_page, 1);
			page->card = bBuildCard(bDefaultTheme(NULL),
						"shell applist page",
						1,
						&rows);
			if (!page->card)
				page->card = bCreateCard("shell applist page");
			if (!rows)
				bAddBox(page->card->box,
					rows = bCreateBox("shell applist apps"));
			hs->pages = g_list_prepend(hs->pages, page);
			x = 0;
			y = 0;
		}
		if (x == 0) {
			bAddBox(rows, row = bCreateBox("shell applist row"));
		}
		page->apps[y][x].page = hs->pages;
		page->apps[y][x].x = x;
		page->apps[y][x].y = y;
		page->apps[y][x].app_info = g_object_ref(G_APP_INFO(app->data));
		app_create_widgets(&page->apps[y][x], row);
		if (!first_app)
			first_app = &page->apps[y][x];
		x++;
		if (x >= NUM_APP_COLUMNS) {
			x = 0;
			y++;
			if (y >= NUM_APP_ROWS_PER_PAGE) {
				page = NULL;
			}
		}
	}
	if (first_app)
		set_selected_app(hs, first_app);
	if (hs->wnd)
		bRequestFrame(hs->wnd);
	g_list_free_full(apps, g_object_unref);
}

static void handle_clock_update(GnomeWallClock *clock,
		GParamSpec *pspec, struct bsh_homescreen *hs)
{
	if(hs->wnd) bRequestFrame(hs->wnd);
	/* The panel's own timer counts awake time: it misses a set clock and a sleep. */
	refresh_top_panel(bsh_shell_get_default()->top_panel);
}

static void
refresh (struct bsh_homescreen *hs)
{
  sync_cellular(hs);
  if (hs->wnd)
    bRequestFrame (hs->wnd);
}

static void
handle_slots (BshCellularManager    *cm,
              GParamSpec            *pspec,
              struct bsh_homescreen *hs)
{
  g_autoptr(GPtrArray) slots = bsh_cellular_manager_get_sim_slots (cm);
  unsigned int         i;

  g_debug ("Slots updated");

  if (!hs->showed_slot_dialog && bsh_cellular_manager_is_modem_locked (cm)) {
    BshSlotDialog *dlg = bsh_slot_dialog_new (hs->output, FALSE);
    bsh_slot_dialog_show (dlg);
    g_object_unref (dlg);
    hs->showed_slot_dialog = true;
  }

  /* The slot widgets only report changes: take the state wroomd already has. */
  sync_cellular (hs);

  if (!hs->cellular_info)
    return;

  bDestroyBoxChildren (hs->cellular_info);

  for (i = 0; i < slots->len; i++) {
    WroomdDBusWroomdSlot *slot = g_ptr_array_index (slots, i);
    BshSlotWidget        *widget =
      bsh_slot_widget_new (slot, BSH_SLOT_WIDGET_FLAG_NONE);

    g_signal_connect_swapped (widget, "updated", G_CALLBACK(refresh), hs);

    bAddBox (hs->cellular_info, bsh_slot_widget_into_box (widget));
  }

  if (hs->wnd)
    bRequestFrame (hs->wnd);
}

static void overview_add_hint(struct bsh_homescreen *hs, const char *sym,
		const char *label)
{
	bBox *row, *sym_box, *label_box;
	bAddBox(hs->overview_hints,
		row = bCreateBox("shell overview hint"));
	bAddBox(row,
		sym_box = bCreateBox("shell overview hint icon"));
	if(sym[0] == '@')
		bAddContent(sym_box, bCreateIcon(sym+1, 16));
	else
		bAddContent(sym_box, bCreateText(sym));
	bAddBox(row,
		label_box = bCreateBox("shell overview hint label"));
	bAddContent(label_box, bCreateText(label));
}

struct bsh_homescreen *create_homescreen(struct wl_output *output)
{
	BshCellularManager *cm = bsh_cellular_manager_get_default();
	bBox *home_boxes[2] = { 0 }, *apps_boxes[1] = { 0 };
	struct bsh_homescreen *hs = g_new0(struct bsh_homescreen, 1);

	hs->output = output;
	battery_wake_lock(FALSE);
	hs->standby = bsh_standby_new(NULL, NULL, TRUE);
	g_signal_connect(hs->standby, "power-sample", G_CALLBACK(battery_sample), hs);
	hs->battery_start = g_idle_add(battery_initial_sample, hs);
	set_top_panel_standby(bsh_shell_get_default()->top_panel, hs->standby);
	hs->radio = bsh_radio_status_new(hs->standby);
	hs->standby_handler = g_signal_connect(hs->standby, "changed", G_CALLBACK(standby_changed), hs);

	hs->wall_clock = gnome_wall_clock_new();
	g_object_set(hs->wall_clock, "time-only", TRUE, NULL);

	hs->home_card = bBuildCard(bDefaultTheme(NULL),
				   "shell homescreen",
				   2,
				   home_boxes);
	if (!hs->home_card)
		g_error("Failed to build home card");
	hs->cellular_info = home_boxes[1];

	hs->slot_handler = g_signal_connect(cm, "notify::slots",
			G_CALLBACK(handle_slots), hs);
	handle_slots(cm, NULL, hs);
	g_signal_connect(hs->wall_clock, "notify::clock",
			G_CALLBACK(handle_clock_update), hs);

	hs->overview_card = bBuildCard(bDefaultTheme(NULL),
				       "shell overview",
				       1,
				       &hs->overview_hints);
	if (!hs->overview_card)
		g_error("Failed to build overview card");
	overview_add_hint(hs, "@go-up-symbolic", "Settings");
	overview_add_hint(hs, "@go-next-symbolic", "See open apps");
	overview_add_hint(hs, "@go-down-symbolic", "Home");

	hs->apps_card = bBuildCard(bDefaultTheme(NULL),
				   "shell applist",
				   1,
				   apps_boxes);
	if (!hs->apps_card)
		g_error("Failed to build apps card");
	if (apps_boxes[0])
		bAddContent(apps_boxes[0],
			    hs->app_title = bCreateText("No apps"));

	regenerate_applist(NULL, hs);

	hs->monitor = g_app_info_monitor_get();
	g_signal_connect(hs->monitor, "changed",
			G_CALLBACK(regenerate_applist), hs);

	hs->state = HOMESCREEN_HOME;
	bFadeCard(hs->home_card, 1, 0);
	bFadeCard(hs->apps_card, 0, 0);
	bFadeCard(hs->overview_card, 0, 0);

	return hs;
}

void destroy_homescreen(struct bsh_homescreen *hs)
{
	stop_animation(hs);
	if (hs->battery_start) g_source_remove(hs->battery_start);
	if (hs->battery_timer) { g_source_remove(hs->battery_timer); battery_wake_lock(FALSE); }
	if (hs->battery_popup_timer) g_source_remove(hs->battery_popup_timer);
	g_clear_object(&hs->battery_critical_popup);
	BshCellularManager *cm = bsh_cellular_manager_get_default();
	if (hs->toast_timer) g_source_remove(hs->toast_timer);
	g_free(hs->toast);
	g_free(hs->home_key);
	BshNotificationManager *manager = bsh_shell_get_default()->notification_manager;
	if (hs->pending_action) g_source_remove(hs->pending_action);
	g_free(hs->pending_shortcut);
	if (hs->notification_handler && manager) g_signal_handler_disconnect(manager, hs->notification_handler);
	g_signal_handler_disconnect(hs->standby, hs->standby_handler);
	g_clear_pointer(&hs->radio, bsh_radio_status_free);
	bsh_standby_stop(hs->standby);
	g_clear_object(&hs->standby);
	g_clear_list(&hs->pages, destroy_page);
	g_object_unref(hs->wall_clock);
	g_signal_handler_disconnect(cm, hs->slot_handler);
	homescreen_hide(hs);
	bDestroyCard(hs->home_card);
	bDestroyCard(hs->overview_card);
	bDestroyCard(hs->apps_card);
	g_object_unref(hs->monitor);
	g_free(hs->applist_ids);
	g_free(hs);
}

static gboolean clear_toast(gpointer data)
{
    struct bsh_homescreen *hs = data;
    hs->toast_timer = 0;
    g_clear_pointer(&hs->toast, g_free);
    if (hs->wnd) bRequestFrame(hs->wnd);
    return G_SOURCE_REMOVE;
}
void homescreen_toast(struct bsh_homescreen *hs, const char *text)
{
    if (hs->toast_timer) g_source_remove(hs->toast_timer);
    g_free(hs->toast); hs->toast = g_strdup(text);
    hs->toast_timer = g_timeout_add_seconds(5, clear_toast, hs);
    if (hs->wnd) bRequestFrame(hs->wnd);
}
void homescreen_splash(struct bsh_homescreen *hs, const char *name)
{
    if (!g_strcmp0(hs->splash, name)) return;
    g_free(hs->splash); hs->splash = g_strdup(name);
    if (hs->wnd) bRequestFrame(hs->wnd);
}

void homescreen_refresh(struct bsh_homescreen *hs)
{
	if (hs && hs->wnd)
		bRequestFrame(hs->wnd);
}

bool homescreen_is_active(struct bsh_homescreen *hs)
{
    return hs && hs->active;
}
