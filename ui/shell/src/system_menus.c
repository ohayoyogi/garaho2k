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
#include <gio/gio.h>
#include <linux/input-event-codes.h>
#include "cellular_manager.h"
#include "homescreen.h"
#include "im_shortcuts.h"
#include "input_method_private.h"
#include "list_menu.h"
#include "micromidp_ctl.h"
#include "power_request.h"
#include "shell.h"
#include "system_menus.h"
#include "window_manager.h"

/* A menu that is open gets all keys but power. The power menu can open over the manner
 * chooser or the switcher, so there may be two: the first in this order has the keys. */
enum { MENU_MM, MENU_MANNER, MENU_SWITCHER, MENU_POWER, MENUS };

struct im_menus {
	BshListMenu *open[MENUS];
	bool opening;
	bool mm_ready;			/* micromidp has stopped for its dialog */
	GArray *switch_ids;
	guint switch_timer;		/* closes the empty switcher */
	guint power_timer;
	bool power_down, power_long;
};

struct im_menus *im_menus_new(void)
{
	return g_new0(struct im_menus, 1);
}

bool im_menus_opening(struct bsh_input_method *im)
{
	return im->menus->opening;
}

static bool open_menu(struct bsh_input_method *im, int which, const char *title,
		const char *const *items, int n, int initial, gboolean digit_select,
		BshListMenuChoose choose)
{
	struct im_menus *m = im->menus;
	if (m->opening || m->open[which])
		return false;
	m->opening = true;
	m->open[which] = bsh_list_menu_open(title, items, n, initial, digit_select, choose, im);
	m->opening = false;
	return m->open[which] != NULL;
}

static void close_menu(struct bsh_input_method *im, int which)
{
	if (which == MENU_SWITCHER)
		g_clear_pointer(&im->menus->switch_ids, g_array_unref);
	g_clear_pointer(&im->menus->open[which], bsh_list_menu_close);
}

/* microMIDP: the dialog a short press of the power (end) key opens over a running
 * Java app. See micromidp_ctl.c; the choices drive micromidp over its control FIFO. */
static void im_mm_ready(gpointer data)
{
	struct bsh_input_method *im = data;
	im->menus->mm_ready = true;
}

static void im_mm_suspended(gpointer data)
{
	im_go_home(NULL);
}

/* 0 終了, 1 中断, 2 キャンセル. Ending and cancelling work at any time (exit thaws
 * the VM itself); suspending waits until micromidp has stopped for the dialog. */
static void im_mm_choose(int choice, gpointer data)
{
	struct bsh_input_method *im = data;
	if (choice == 1 && !im->menus->mm_ready)
		return;
	im->menus->mm_ready = false;
	close_menu(im, MENU_MM);
	/* Ending or suspending the Java app goes to the standby: a JAR opened from
	 * データフォルダ ends the folder too, like any content opened from it. */
	if (choice == 0 || choice == 1)
		window_manager_close_opener_of(bsh_shell_get_default()->window_manager, MMCTL_APP_ID);
	if (choice == 0)
		mmctl_dialog_exit();
	else if (choice == 1)
		mmctl_dialog_suspend(im_mm_suspended, im);
	else
		mmctl_dialog_cancel();
}

static void im_mm_open(struct bsh_input_method *im)
{
	static const char *const items[] = { "終了", "中断", "キャンセル" };
	im->menus->mm_ready = false;
	if (open_menu(im, MENU_MM, NULL, items, 3, 2, TRUE, im_mm_choose))
		mmctl_dialog_start(im_mm_ready, im);
}

/* Task switcher: the running apps, numbered, most recently used first. The
 * switcher key again moves down; Enter or a digit switches; Back or EndCall closes. */
static void im_switch_choose(int choice, gpointer data)
{
	struct bsh_input_method *im = data;
	BshShell *shell = bsh_shell_get_default();
	guint64 id = choice < 0 ? 0 : g_array_index(im->menus->switch_ids, guint64, choice);
	g_clear_handle_id(&im->menus->switch_timer, g_source_remove);
	close_menu(im, MENU_SWITCHER);
	if (choice < 0)
		return;
	if (window_manager_switch_to(shell->window_manager, id) &&
	    homescreen_visible(shell->homescreen))
		homescreen_hide(shell->homescreen);
}

static gboolean im_switch_timeout(gpointer data)
{
	struct bsh_input_method *im = data;
	im->menus->switch_timer = 0;
	im_switch_choose(-1, im);
	return G_SOURCE_REMOVE;
}

void im_switch_open(struct bsh_input_method *im)
{
	BshShell *shell = bsh_shell_get_default();
	g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(guint64));
	g_autoptr(GPtrArray) names = window_manager_switcher_names(shell->window_manager, ids);
	/* The first entry is the app in front: start on the one behind it. */
	int initial = names->len > 1 && !homescreen_visible(shell->homescreen) ? 1 : 0;
	if (open_menu(im, MENU_SWITCHER,
		names->len ? "アプリ切替" : "起動中のアプリはありません",
		(const char *const *)names->pdata, names->len, initial, TRUE, im_switch_choose)) {
		im->menus->switch_ids = g_steal_pointer(&ids);
		if (!names->len)
			im->menus->switch_timer = g_timeout_add(1500, im_switch_timeout, im);
	}
}

/* Manner mode chooser (the side key): feedbackd profiles, as the settings app names them */
static const char *const manner_values[] = { "full", "quiet", "silent" };
static const char *const manner_labels[] = { "通常", "マナー", "サイレント" };

static void im_manner_got(GObject *source, GAsyncResult *result, gpointer data)
{
	struct bsh_input_method *im = data;
	BshListMenu *menu = im->menus->open[MENU_MANNER];
	g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, NULL);
	g_autoptr(GVariant) value = NULL;
	if (!reply || !menu) return;
	g_variant_get(reply, "(v)", &value);
	if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) return;
	for (int i = 0; i < 3; i++) {
		if (!g_str_equal(g_variant_get_string(value, NULL), manner_values[i])) continue;
		const char *items[] = { manner_labels[0], manner_labels[1], manner_labels[2] };
		g_autofree char *current = g_strconcat(manner_labels[i], "　✓", NULL);
		items[i] = current;
		bsh_list_menu_set_items(menu, items, 3);
		bsh_list_menu_select(menu, i);
	}
}

static void im_manner_choose(int choice, gpointer data)
{
	close_menu(data, MENU_MANNER);
	if (choice < 0) return;
	GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (!bus) return;
	g_dbus_connection_call(bus, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback",
		"org.freedesktop.DBus.Properties", "Set",
		g_variant_new("(ssv)", "org.sigxcpu.Feedback", "Profile",
			g_variant_new_string(manner_values[choice])),
		NULL, G_DBUS_CALL_FLAGS_NONE, 2000, NULL, NULL, NULL);
	g_object_unref(bus);
	g_autofree char *toast = g_strdup_printf("%sにしました", manner_labels[choice]);
	homescreen_toast(bsh_shell_get_default()->homescreen, toast);
}

void im_manner_open(struct bsh_input_method *im)
{
	BshListMenu **menu = &im->menus->open[MENU_MANNER];
	if (*menu) {
		/* The side key again moves down, like the switcher key. */
		bsh_list_menu_key(*menu, KEY_DOWN, TRUE);
		return;
	}
	if (!open_menu(im, MENU_MANNER, "マナーモード", manner_labels, 3, 0, TRUE, im_manner_choose))
		return;
	g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (bus)
		g_dbus_connection_call(bus, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback",
			"org.freedesktop.DBus.Properties", "Get",
			g_variant_new("(ss)", "org.sigxcpu.Feedback", "Profile"), G_VARIANT_TYPE("(v)"),
			G_DBUS_CALL_FLAGS_NONE, 2000, NULL, im_manner_got, im);
}

static void im_power_choose(int choice, gpointer data)
{
	if (choice == 0 || choice == 1)
		bsh_power_request(choice ? "reboot\n" : "poweroff\n");
	close_menu(data, MENU_POWER);
}

static gboolean im_power_show(gpointer data)
{
	static const char *const items[] = { "電源を切る", "再起動", "キャンセル" };
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	m->power_timer = 0;
	m->power_long = true;
	if (m->open[MENU_MM])
		im_mm_choose(2, im);
	if (m->open[MENU_POWER])
		bsh_list_menu_select(m->open[MENU_POWER], 2);
	else
		open_menu(im, MENU_POWER, NULL, items, 3, 2, FALSE, im_power_choose);
	return G_SOURCE_REMOVE;
}

/* A short press of the power (end) key: the first of these that applies. */
static void im_power_short(struct bsh_input_method *im)
{
	BshListMenu **open = im->menus->open;
	BshShell *shell = bsh_shell_get_default();
	BshCellularManager *cellular = bsh_cellular_manager_get_default();

	if (open[MENU_SWITCHER])
		im_switch_choose(-1, im);
	else if (open[MENU_POWER])
		im_power_choose(-1, im);
	else if (open[MENU_MANNER])
		im_manner_choose(-1, im);
	else if (open[MENU_MM])
		im_mm_choose(0, im); /* end key twice: end the app */
	else if (bsh_cellular_manager_has_calls(cellular))
		bsh_cellular_manager_hangup_calls(cellular);
	else if (mmctl_dialog_available() && !homescreen_visible(shell->homescreen) &&
			window_manager_focused_app_id_is(shell->window_manager, MMCTL_APP_ID))
		im_mm_open(im);
	else
		g_idle_add_once(im_end_app, NULL);
}

bool im_power_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	if (key == KEY_POWER) {
		if (down && !m->power_down) {
			m->power_down = true;
			m->power_long = false;
			m->power_timer = g_timeout_add(1500, im_power_show, im);
		} else if (!down && m->power_down) {
			m->power_down = false;
			g_clear_handle_id(&m->power_timer, g_source_remove);
			if (!m->power_long && !m->opening)
				im_power_short(im);
		}
		return true;
	}
	for (int i = 0; i < MENUS; i++) {
		if (!m->open[i])
			continue;
		if (i == MENU_MM && key == KEY_ENTER && !m->mm_ready)
			return true;
		/* The key that opened the menu moves down. */
		if ((i == MENU_MANNER && key == KEY_CAMERA) ||
		    (i == MENU_SWITCHER && im_shortcut_is(im, key, "switcher")))
			key = KEY_DOWN;
		return bsh_list_menu_key(m->open[i], key, down);
	}
	return false;
}
