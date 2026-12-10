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
#ifndef _WINDOW_MANAGER_H_
#define _WINDOW_MANAGER_H_

#include <gio/gio.h>

struct bsh_window_manager;

int window_manager_open_app(struct bsh_window_manager *wm,
		GAppInfo *app);
void window_manager_go_next(struct bsh_window_manager *wm);
void window_manager_go_prev(struct bsh_window_manager *wm);
void window_manager_close(struct bsh_window_manager *wm);
gboolean window_manager_has_window(struct bsh_window_manager *wm);
/* Going home ends the apps: ask every window except keep_app_id's (may be NULL) to close. */
void window_manager_close_opener_of(struct bsh_window_manager *wm, const char *app_id);
gboolean window_manager_close_focused(struct bsh_window_manager *wm);
void window_manager_close_all(struct bsh_window_manager *wm, const char *keep_app_id);
/* The apps that still have a window, for the home screen: "名前" per window, with
 * "（中断中）" for a suspended micromidp. Free with g_ptr_array_unref. */
GPtrArray *window_manager_running_apps(struct bsh_window_manager *wm);
/* Task switcher (F3): names in switching order, with matching guint64 IDs appended to ids. */
GPtrArray *window_manager_switcher_names(struct bsh_window_manager *wm, GArray *ids);
/* Cancel any pending launch and raise the window if the ID is still live. */
gboolean window_manager_switch_to(struct bsh_window_manager *wm, guint64 id);
struct bsh_window_manager *create_window_manager(void);
gboolean window_manager_app_active(struct bsh_window_manager *wm, const char *desktop_id);
/* microMIDP: whether the activated (focused) toplevel has this app_id. */
gboolean window_manager_focused_app_id_is(struct bsh_window_manager *wm,
		const char *app_id);

gboolean window_manager_focus_app_id(struct bsh_window_manager *wm, const char *app_id);

#endif
