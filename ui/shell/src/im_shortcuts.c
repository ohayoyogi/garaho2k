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
#include <gio/gdesktopappinfo.h>
#include <linux/input-event-codes.h>
#include "app_launch.h"
#include "cellular_manager.h"
#include "homescreen.h"
#include "im_shortcuts.h"
#include "input_method_private.h"
#include "screen_record.h"
#include "shell.h"
#include "system_menus.h"
#include "touchpad.h"
#include "window_manager.h"

#define SHORTCUTS 11
struct im_shortcuts {
	/* f1, f2, f3, side, mail, mail-long, browser, browser-long, f1-long, f2-long, f3-long */
	char *shortcuts[SHORTCUTS];
	/* A key with a hold action (mail and browser on the standby, engraved F1-F3 with
	 * fN-long set) is down: its short action waits for the release. */
	uint32_t hold_key;
	unsigned int hold_timer;
	bool hold_long;
};

void im_go_home(gpointer data)
{
	bsh_app_launch_cancel();
	if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()))
		return;
	BshShell *shell = bsh_shell_get_default();
	bsh_dialer_hide(shell->dialer);
	/* Home only shows the standby; the apps keep running (F3 switches to them). */
	homescreen_show(shell->homescreen);
}

/* The end key: close the app in front and show the standby at once. A Flash Lite
 * player opened by the browser returns to the browser when it closes. */
void im_end_app(gpointer data)
{
	BshShell *shell = bsh_shell_get_default();

	bsh_app_launch_cancel();
	if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()))
		return;
	if (bsh_dialer_visible(shell->dialer)) {
		bsh_dialer_hide(shell->dialer);
		return;
	}
	if (!homescreen_visible(shell->homescreen) &&
	    window_manager_end_focused(shell->window_manager))
		return;
	homescreen_show(shell->homescreen);
}

/* Whether key is the engraved F1-F3 or side key assigned to action in shell.ini. */
bool im_shortcut_is(struct bsh_input_method *im, uint32_t key, const char *action)
{
	int i = key >= KEY_F5 && key <= KEY_F7 ? (int)(key - KEY_F5) : key == KEY_CAMERA ? 3 :
		key == KEY_F3 ? 4 : key == KEY_F4 ? 6 : -1;
	return i >= 0 && !g_strcmp0(im->shortcuts->shortcuts[i], action);
}

struct im_shortcuts *im_shortcuts_new(void)
{
	return g_new0(struct im_shortcuts, 1);
}

void im_load_shortcuts(struct bsh_input_method *im)
{
	struct im_shortcuts *s = im->shortcuts;
	g_autofree char *user = g_build_filename(g_get_user_config_dir(), "bananui", "shell.ini", NULL);
	const char *paths[] = { user, "/etc/bananui/shell.ini" };
	GKeyFile *file = g_key_file_new();
	for (int j = 0; j < SHORTCUTS; j++) g_clear_pointer(&s->shortcuts[j], g_free);
	s->shortcuts[0] = g_strdup("home");
	for (guint i = 0; i < G_N_ELEMENTS(paths); i++) {
		if (!g_key_file_load_from_file(file, paths[i], G_KEY_FILE_NONE, NULL)) continue;
		static const char *const names[SHORTCUTS] = { "user1", "user2", "user3", "side",
			"mail", "mail-long", "browser", "browser-long", "user1-long", "user2-long", "user3-long" };
		static const char *const aliases[SHORTCUTS] = { "f1", "f2", "f3", NULL,
			NULL, NULL, NULL, NULL, "f1-long", "f2-long", "f3-long" };
		for (int j = 0; j < SHORTCUTS; j++) {
			const char *key = names[j];
			char *value = g_key_file_get_string(file, "shortcuts", key, NULL);
			if (!value) value = g_key_file_get_string(file, "keys", key, NULL);
			if (!value && aliases[j]) value = g_key_file_get_string(file, "shortcuts", aliases[j], NULL);
			if (!value && aliases[j]) value = g_key_file_get_string(file, "keys", aliases[j], NULL);
			if (!value) continue;
			g_strstrip(value);
			if (g_str_equal(value, "home") || g_str_equal(value, "none") ||
				g_str_equal(value, "switcher") || g_str_equal(value, "manner") ||
				g_str_equal(value, "record") || g_str_equal(value, "touchpad") ||
				(g_str_has_prefix(value, "launch:") && value[7]) ||
				(g_str_has_prefix(value, "toast:") && value[6]))
				{ g_free(s->shortcuts[j]); s->shortcuts[j] = value; }
			else {
				g_warning("Invalid shortcut %s", key);
				g_free(value);
			}
		}
		break;
	}
	g_key_file_unref(file);
}

static void im_launch_shortcut(gpointer data)
{
    char *id = data;
    GDesktopAppInfo *app = g_desktop_app_info_new(id);
    if (app) {
        bsh_app_launch(app);
        g_object_unref(app);
    } else {
        BshShell *shell = bsh_shell_get_default();
        homescreen_show(shell->homescreen);
        homescreen_toast(shell->homescreen, "アプリを起動できませんでした");
    }
    g_free(id);
}

static void im_run_shortcut(struct bsh_input_method *im, const char *action)
{
	if (!action || g_str_equal(action, "none")) return;
	if (g_str_equal(action, "home")) g_idle_add_once(im_go_home, NULL);
	else if (g_str_equal(action, "switcher")) im_switch_open(im);
	else if (g_str_equal(action, "manner")) im_manner_open(im);
	else if (g_str_equal(action, "record")) bsh_screen_record_toggle();
	else if (g_str_equal(action, "touchpad")) bsh_touchpad_toggle();
	else if (g_str_has_prefix(action, "launch:"))
		g_idle_add_once(im_launch_shortcut, g_strdup(action + 7));
	else if (g_str_has_prefix(action, "toast:"))
		homescreen_toast(bsh_shell_get_default()->homescreen, action + 6);
}

static bool im_hold_slots(uint32_t key, int *short_i, int *long_i);

static gboolean im_hold_fired(gpointer data)
{
	struct bsh_input_method *im = data;
	struct im_shortcuts *s = im->shortcuts;
	s->hold_timer = 0;
	s->hold_long = true;
	int short_i, long_i;
	if (im_hold_slots(s->hold_key, &short_i, &long_i))
		im_run_shortcut(im, s->shortcuts[long_i]);
	return G_SOURCE_REMOVE;
}

/* The shortcuts a short press and a hold of key run, if key can be held. */
static bool im_hold_slots(uint32_t key, int *short_i, int *long_i)
{
	if (key == KEY_F3 || key == KEY_F4) {
		*short_i = key == KEY_F3 ? 4 : 6;
		*long_i = *short_i + 1;
	} else if (key >= KEY_F5 && key <= KEY_F7) {
		*short_i = key - KEY_F5;
		*long_i = 8 + *short_i;
	} else {
		return false;
	}
	return true;
}

/* Mail and browser keys on the standby: a press runs mail/browser, a hold of 0.6 s
 * mail-long/browser-long. In apps they stay app keys unless the IME handles them.
 * Engraved F1-F3 with fN-long set work the same way everywhere. */
static bool im_hold_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_shortcuts *s = im->shortcuts;
	int i, long_i;
	if (!im_hold_slots(key, &i, &long_i)) return false;
	if (down) {
		if (s->hold_key) return s->hold_key == key; /* autorepeat */
		bool engraved = key >= KEY_F5;
		if (!engraved && !homescreen_is_active(bsh_shell_get_default()->homescreen)) return false;
		im_load_shortcuts(im);
		if (engraved ? !s->shortcuts[long_i] : !s->shortcuts[i] && !s->shortcuts[long_i])
			return false;
		s->hold_key = key;
		s->hold_long = false;
		s->hold_timer = g_timeout_add(600, im_hold_fired, im);
		return true;
	}
	if (s->hold_key != key) return false;
	s->hold_key = 0;
	if (s->hold_timer) {
		g_source_remove(s->hold_timer);
		s->hold_timer = 0;
	}
	if (!s->hold_long && !im_menus_opening(im)) im_run_shortcut(im, s->shortcuts[i]);
	return true;
}

bool im_shortcut_key(struct bsh_input_method *im, uint32_t key, bool down)
{
	struct im_shortcuts *s = im->shortcuts;
	const char *action;
	if (im_hold_key(im, key, down)) return true;
	if (key != KEY_CAMERA && (key < KEY_F5 || key > KEY_F7)) return false;
	if (down) im_load_shortcuts(im);
	/* Engraved F1-F3 send KEY_F5-F7; the side (manner) key sends KEY_CAMERA. */
	if (key >= KEY_F5 && key <= KEY_F7)
		action = s->shortcuts[key - KEY_F5];
	else if (key == KEY_CAMERA)
		action = s->shortcuts[3];
	else
		return false;
	if (key == KEY_CAMERA && !homescreen_is_active(bsh_shell_get_default()->homescreen) &&
	    action && g_str_has_prefix(action, "launch:") &&
	    window_manager_app_active(bsh_shell_get_default()->window_manager, action + 7)) return false;
	/* The camera uses the side key as its shutter. */
	if (key == KEY_CAMERA && !homescreen_is_active(bsh_shell_get_default()->homescreen) &&
	    action && g_str_equal(action, "manner") &&
	    (window_manager_app_active(bsh_shell_get_default()->window_manager, "kyf31-camera.desktop") ||
	     window_manager_app_active(bsh_shell_get_default()->window_manager, "org.bananui.Camera.desktop")))
		return false;
	if (down) im_run_shortcut(im, action);
	return true;
}
