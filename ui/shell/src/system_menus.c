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
#include <bananui/bananui.h>
#include <linux/input-event-codes.h>
#include "app_launch.h"
#include "cellular_manager.h"
#include "homescreen.h"
#include "im_draw.h"
#include "im_shortcuts.h"
#include "input_method_private.h"
#include "layerwindow.h"
#include "micromidp_ctl.h"
#include "power_request.h"
#include "shell.h"
#include "system_menus.h"
#include "window_manager.h"

/* The power, manner, microMIDP and task switcher menus. */
struct im_menus {
	/* Manner mode chooser (the side key): 通常 / マナー / サイレント */
	bWindow *manner_window;
	int manner_choice, manner_current;
	bWindow *power_window;
	unsigned int power_timer;
	int power_choice;
	bool power_down, power_long;
	bWindow *mm_window;	/* microMIDP: 終了/中断/キャンセル */
	int mm_choice;
	bool mm_ready;
	bWindow *switch_window;	/* task switcher (the "switcher" shortcut, F3) */
	GPtrArray *switch_names;
	int switch_choice;
	guint switch_timer;
};

struct im_menus *im_menus_new(void)
{
	return g_new0(struct im_menus, 1);
}

/* Menu keys are consumed by the input grab; text focus stays with the client. */
/* microMIDP: the dialog a short press of the power (end) key opens over a running
 * Java app. See micromidp_ctl.c; the choices drive micromidp over its control FIFO. */
static int im_mm_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->mm_window;
	/* The digits choose directly; the end key again also ends the app. */
	const char *items[] = { "1 終了", "2 中断", "3 キャンセル" };
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	for (int i = 0; i < 3; i++) {
		if (m->mm_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, i * 32, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, items[i], i * 32 + 4, 16, NULL);
	}
	return 1;
}

static void im_mm_ready(gpointer data)
{
	struct bsh_input_method *im = data;
	im->menus->mm_ready = true;
}

static void im_mm_suspended(gpointer data)
{
	im_go_home(NULL);
}

static void im_mm_close(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	m->mm_ready = false;
	g_clear_pointer(&m->mm_window, bDestroyWindow);
}

static void im_mm_open(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	m->mm_choice = 2;
	m->mm_ready = false;
	m->mm_window = bCreateLayerWindow("bananui micromidp", NULL, 0, 96,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!m->mm_window)
		return;
	bRegisterEventHandler(&m->mm_window->redraw, im_mm_render, im);
	bRequestFrame(m->mm_window);
	mmctl_dialog_start(im_mm_ready, im);
}

static void im_mm_cancel(struct bsh_input_method *im)
{
	im_mm_close(im);
	mmctl_dialog_cancel();
}

/* 0 終了, 1 中断, 2 キャンセル. Ending and cancelling work at any time (exit thaws
 * the VM itself); suspending waits until micromidp has stopped for the dialog. */
static void im_mm_choose(struct bsh_input_method *im, int choice)
{
	if (choice == 1 && !im->menus->mm_ready)
		return;
	im_mm_close(im);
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

/* While the dialog is up every key but power belongs to it. */
static bool im_mm_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	if (!down)
		return true;
	if (key == KEY_UP || key == KEY_DOWN) {
		m->mm_choice = (m->mm_choice + (key == KEY_DOWN ? 1 : 2)) % 3;
		bRequestFrame(m->mm_window);
	} else if (key == KEY_BACKSPACE || key == KEY_ESC) {
		im_mm_cancel(im);
	} else if (key >= KEY_1 && key <= KEY_3) {
		im_mm_choose(im, key - KEY_1);
	} else if (key == KEY_ENTER && m->mm_ready) {
		im_mm_choose(im, m->mm_choice);
	}
	return true;
}

/* Task switcher: the running apps, numbered, most recently used first. The
 * switcher key again moves down; Enter or a digit switches; Back or EndCall closes. */
#define SWITCH_ROWS 8
static int im_switch_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->switch_window;
	guint n = m->switch_names->len;
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	cairo_set_source_rgb(wnd->renderer, .7, .7, .7);
	im_candidate_draw_text(wnd, n ? "アプリ切替" : "起動中のアプリはありません", 4, 16, NULL);
	int first = m->switch_choice >= SWITCH_ROWS ? m->switch_choice - SWITCH_ROWS + 1 : 0;
	for (int i = first; i < (int)n && i < first + SWITCH_ROWS; i++) {
		int y = (i - first + 1) * 32;
		if (m->switch_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, y, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		g_autofree char *label = i < 9 ?
			g_strdup_printf("%d %s", i + 1, (char *)g_ptr_array_index(m->switch_names, i)) :
			g_strdup_printf("  %s", (char *)g_ptr_array_index(m->switch_names, i));
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, label, y + 4, 16, NULL);
	}
	return 1;
}

static void im_switch_close(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	if (m->switch_timer) {
		g_source_remove(m->switch_timer);
		m->switch_timer = 0;
	}
	g_clear_pointer(&m->switch_window, bDestroyWindow);
	g_clear_pointer(&m->switch_names, g_ptr_array_unref);
}

static gboolean im_switch_timeout(gpointer data)
{
	struct bsh_input_method *im = data;
	im->menus->switch_timer = 0;
	im_switch_close(im);
	return G_SOURCE_REMOVE;
}

void im_switch_open(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	BshShell *shell = bsh_shell_get_default();
	m->switch_names = window_manager_switcher_names(shell->window_manager);
	guint rows = MAX(1, MIN(m->switch_names->len, SWITCH_ROWS)) + 1;
	/* The first entry is the app in front: start on the one behind it. */
	m->switch_choice = m->switch_names->len > 1 &&
		!homescreen_visible(shell->homescreen) ? 1 : 0;
	m->switch_window = bCreateLayerWindow("bananui switcher", NULL, 0, rows * 32,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!m->switch_window) {
		g_clear_pointer(&m->switch_names, g_ptr_array_unref);
		return;
	}
	bRegisterEventHandler(&m->switch_window->redraw, im_switch_render, im);
	bRequestFrame(m->switch_window);
	if (!m->switch_names->len)
		m->switch_timer = g_timeout_add(1500, im_switch_timeout, im);
}

static void im_switch_choose(struct bsh_input_method *im, int choice)
{
	BshShell *shell = bsh_shell_get_default();
	if (choice < 0 || choice >= (int)im->menus->switch_names->len)
		return;
	im_switch_close(im);
	bsh_app_launch_cancel();
	if (window_manager_switch_to(shell->window_manager, choice) &&
	    homescreen_visible(shell->homescreen))
		homescreen_hide(shell->homescreen);
}

static bool im_switch_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	guint n = m->switch_names->len;
	if (!down)
		return true;
	if (n && (key == KEY_DOWN || im_shortcut_is(im, key, "switcher"))) {
		m->switch_choice = (m->switch_choice + 1) % n;
		bRequestFrame(m->switch_window);
	} else if (n && key == KEY_UP) {
		m->switch_choice = (m->switch_choice + n - 1) % n;
		bRequestFrame(m->switch_window);
	} else if (key >= KEY_1 && key <= KEY_9) {
		im_switch_choose(im, key - KEY_1);
	} else if (key == KEY_ENTER) {
		im_switch_choose(im, m->switch_choice);
	} else if (key == KEY_BACKSPACE || key == KEY_ESC) {
		im_switch_close(im);
	}
	return true;
}

/* feedbackd profiles, as the settings app names them */
static const char *const manner_values[] = { "full", "quiet", "silent" };
static const char *const manner_labels[] = { "通常", "マナー", "サイレント" };

static int im_manner_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->manner_window;
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	cairo_set_source_rgb(wnd->renderer, .7, .7, .7);
	im_candidate_draw_text(wnd, "マナーモード", 4, 16, NULL);
	for (int i = 0; i < 3; i++) {
		int y = (i + 1) * 32;
		if (m->manner_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, y, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		g_autofree char *label = g_strdup_printf("%d %s%s", i + 1, manner_labels[i],
			i == m->manner_current ? "　✓" : "");
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, label, y + 4, 16, NULL);
	}
	return 1;
}

static void im_manner_got(GObject *source, GAsyncResult *result, gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, NULL);
	g_autoptr(GVariant) value = NULL;
	if (!reply || !m->manner_window) return;
	g_variant_get(reply, "(v)", &value);
	if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) return;
	for (int i = 0; i < 3; i++)
		if (g_str_equal(g_variant_get_string(value, NULL), manner_values[i]))
			m->manner_current = m->manner_choice = i;
	bRequestFrame(m->manner_window);
}

void im_manner_open(struct bsh_input_method *im)
{
	struct im_menus *m = im->menus;
	GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (m->manner_window) {
		/* The side key again moves down, like the switcher key. */
		m->manner_choice = (m->manner_choice + 1) % 3;
		bRequestFrame(m->manner_window);
		g_clear_object(&bus);
		return;
	}
	m->manner_choice = 0;
	m->manner_current = -1;
	m->manner_window = bCreateLayerWindow("bananui manner", NULL, 0, 128,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!m->manner_window) {
		g_clear_object(&bus);
		return;
	}
	bRegisterEventHandler(&m->manner_window->redraw, im_manner_render, im);
	bRequestFrame(m->manner_window);
	if (bus) {
		g_dbus_connection_call(bus, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback",
			"org.freedesktop.DBus.Properties", "Get",
			g_variant_new("(ss)", "org.sigxcpu.Feedback", "Profile"), G_VARIANT_TYPE("(v)"),
			G_DBUS_CALL_FLAGS_NONE, 2000, NULL, im_manner_got, im);
		g_object_unref(bus);
	}
}

static void im_manner_choose(struct bsh_input_method *im, int choice)
{
	g_clear_pointer(&im->menus->manner_window, bDestroyWindow);
	if (choice < 0 || choice > 2) return;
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

static bool im_manner_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_menus *m = im->menus;
	if (!down)
		return true;
	if (key == KEY_DOWN || key == KEY_CAMERA) {
		m->manner_choice = (m->manner_choice + 1) % 3;
		bRequestFrame(m->manner_window);
	} else if (key == KEY_UP) {
		m->manner_choice = (m->manner_choice + 2) % 3;
		bRequestFrame(m->manner_window);
	} else if (key >= KEY_1 && key <= KEY_3) {
		im_manner_choose(im, key - KEY_1);
	} else if (key == KEY_ENTER) {
		im_manner_choose(im, m->manner_choice);
	} else if (key == KEY_BACKSPACE || key == KEY_ESC) {
		im_manner_choose(im, -1);
	}
	return true;
}

static int im_power_render(void *param, void *data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	bWindow *wnd = m->power_window;
	const char *items[] = { "電源を切る", "再起動", "キャンセル" };
	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	for (int i = 0; i < 3; i++) {
		if (m->power_choice == i) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, i * 32, wnd->width, 32);
			cairo_fill(wnd->renderer);
		}
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, items[i], i * 32 + 4, 16, NULL);
	}
	return 1;
}

static gboolean im_power_show(gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_menus *m = im->menus;
	m->power_timer = 0;
	m->power_long = true;
	m->power_choice = 2;
	if (m->mm_window)
		im_mm_cancel(im);
	if (!m->power_window)
		m->power_window = bCreateLayerWindow("bananui power", NULL, 0, 96,
			ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
			ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (m->power_window) {
		bRegisterEventHandler(&m->power_window->redraw, im_power_render, im);
		bRequestFrame(m->power_window);
	}
	return G_SOURCE_REMOVE;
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
			if (m->power_timer) {
				g_source_remove(m->power_timer);
				m->power_timer = 0;
			}
			if (!m->power_long) {
				if (m->switch_window)
					im_switch_close(im);
				else if (m->power_window)
					g_clear_pointer(&m->power_window, bDestroyWindow);
				else if (m->manner_window)
					im_manner_choose(im, -1);
				else if (m->mm_window)
					im_mm_choose(im, 0); /* end key twice: end the app */
				else if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()))
					bsh_cellular_manager_hangup_calls(bsh_cellular_manager_get_default());
				else if (mmctl_dialog_available() &&
						!homescreen_visible(bsh_shell_get_default()->homescreen) &&
						window_manager_focused_app_id_is(
							bsh_shell_get_default()->window_manager, MMCTL_APP_ID))
					im_mm_open(im);
				else
					g_idle_add_once(im_end_app, NULL);
			}
		}
		return true;
	}
	if (m->mm_window)
		return im_mm_key(im, key, down);
	if (m->manner_window)
		return im_manner_key(im, key, down);
	if (m->switch_window)
		return im_switch_key(im, key, down);
	if (!m->power_window)
		return false;
	if (!down)
		return true;
	if (key == KEY_UP || key == KEY_DOWN) {
		m->power_choice = (m->power_choice + (key == KEY_DOWN ? 1 : 2)) % 3;
		bRequestFrame(m->power_window);
	} else if (key == KEY_ENTER || key == KEY_BACKSPACE || key == KEY_ESC) {
		if (key == KEY_ENTER && m->power_choice < 2) {
			const char *request = m->power_choice ? "reboot\n" : "poweroff\n";
			bsh_power_request(request);
		}
		g_clear_pointer(&m->power_window, bDestroyWindow);
	}
	return true;
}
