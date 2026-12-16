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
#define G_LOG_DOMAIN "bsh-window-manager"

#include <stdlib.h>
#include <gio/gdesktopappinfo.h>
#include "bsh_wayland.h"
#include "shell.h"
#include "util.h"
#include "window_manager.h"
#include "micromidp_ctl.h"
#include "homescreen.h"
#include "app_launch.h"
#include "input_method.h"
#include "softkey_server.h"

/* The data folder: content opened from it ends with it on the end key. */
#define FILE_MANAGER_APP_ID "org.bananui.Files"
#define FLASHLITE_APP_ID "org.bananui.FlashLitePlayer"
#define BROWSER_APP_ID "io.github.keypad_browser.KeypadBrowser"

static guint64 next_toplevel_id;

struct wm_toplevel {
	guint64 id;
	struct bsh_window_manager *wm;
	struct zwlr_foreign_toplevel_handle_v1 *handle;
	char *app_id, *title;
	GList *link;
	unsigned int activated : 1;
	unsigned int mapped : 1;
	/* The shell asked it to close (going home, say); apps may take a moment. */
	unsigned int closing : 1;
	/* End already showed standby for this Flash session, even if closed arrives late. */
	unsigned int ended_to_home : 1;
	/* For a window another app opened (a file opened from データフォルダ, say): the
	 * app in front when it first mapped, to return to when it closes. */
	struct wm_toplevel *opener;
};

struct bsh_window_manager {
	GList *toplevels;
	struct wm_toplevel *last_activated;
};

static void update_softkey_focus(struct bsh_window_manager *wm)
{
    BshShell *shell = bsh_shell_get_default();
    for (GList *l = wm->toplevels; l; l = l->next) {
        struct wm_toplevel *top = l->data;
        if (top->activated && top->mapped) {
            softkey_server_focus(shell->softkey_server, top->app_id, top->title);
            return;
        }
    }
    softkey_server_focus(shell->softkey_server, NULL, NULL);
}

static void handle_toplevel_title(void *data,
		struct zwlr_foreign_toplevel_handle_v1 *handle,
		const char *title)
{
	struct wm_toplevel *toplevel = data;
	g_free(toplevel->title);
	toplevel->title = g_strdup(title);
}

static void handle_toplevel_app_id(void *data,
		struct zwlr_foreign_toplevel_handle_v1 *handle,
		const char *app_id)
{
	struct wm_toplevel *toplevel = data;
	g_free(toplevel->app_id);
	toplevel->app_id = g_strdup(app_id);
}

static void handle_toplevel_output_enter(void *data,
		struct zwlr_foreign_toplevel_handle_v1 *handle,
		struct wl_output *output)
{
}

static void handle_toplevel_output_leave(void *data,
		struct zwlr_foreign_toplevel_handle_v1 *handle,
		struct wl_output *output)
{
}

static void handle_toplevel_state(void *data,
		struct zwlr_foreign_toplevel_handle_v1 *handle,
		struct wl_array *states)
{
	struct wm_toplevel *toplevel = data;
	struct bsh_window_manager *wm = toplevel->wm;
	enum zwlr_foreign_toplevel_handle_v1_state *state;
	unsigned int activated = 0;
	wl_array_for_each(state, states) {
		if(*state == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED){
			activated = 1;
		}
	}
	if(activated && !toplevel->activated){
		g_debug("Toplevel now activated");
		wm->last_activated = toplevel;
		wm->toplevels = g_list_remove_link(wm->toplevels,
				toplevel->link);
		wm->toplevels = g_list_concat(toplevel->link,
				wm->toplevels);
	}
	toplevel->activated = activated;
}

static void handle_toplevel_done(void *data,
		struct zwlr_foreign_toplevel_handle_v1 *handle)
{
	struct wm_toplevel *toplevel = data;
    gboolean first = !toplevel->mapped;
    gboolean pending = bsh_app_launch_pending();
    gboolean abandoned = first && bsh_app_launch_ignore_mapped(toplevel->app_id);
    toplevel->mapped = TRUE;
    update_softkey_focus(toplevel->wm);
    if (abandoned && toplevel->activated &&
        !homescreen_visible(bsh_shell_get_default()->homescreen)) {
        /* The compositor may have activated the late window itself. Restore
         * the most recently used mapped window that was already present. */
        for (GList *l = toplevel->wm->toplevels; l; l = l->next) {
            struct wm_toplevel *other = l->data;
            if (other == toplevel || !other->mapped || other->closing) continue;
            zwlr_foreign_toplevel_handle_v1_activate(other->handle,
                bsh_wayland_get_wl_seat(bsh_wayland_get_default()));
            break;
        }
    }
	bsh_app_launch_mapped(toplevel->app_id);
    /* External launches should also reveal their newly mapped window. During
     * a tracked launch only its matching window may uncover the home screen. */
    if (first && !pending && !abandoned) {
        struct bsh_homescreen *hs = bsh_shell_get_default()->homescreen;
        /* Opened by the app in front (not from the home screen or a daemon): the most
         * recently used other window, while no shell screen covers the apps. */
        if (!homescreen_visible(hs) && !homescreen_is_active(hs)) {
            for (GList *tl = toplevel->wm->toplevels; tl; tl = tl->next) {
                struct wm_toplevel *other = tl->data;
                if (other == toplevel || !other->mapped || other->closing) continue;
                toplevel->opener = other;
                g_debug("%s opened by %s", toplevel->app_id, other->app_id);
                break;
            }
        }
        homescreen_hide(hs);
    }
    homescreen_refresh(bsh_shell_get_default()->homescreen);
}

static gboolean flashlite_has_opener(const struct wm_toplevel *toplevel)
{
	const struct wm_toplevel *opener = toplevel->opener;

	return opener && opener->mapped && !opener->closing &&
		g_strcmp0(toplevel->app_id, FLASHLITE_APP_ID) == 0 &&
		(g_strcmp0(opener->app_id, BROWSER_APP_ID) == 0 ||
		 g_strcmp0(opener->app_id, FILE_MANAGER_APP_ID) == 0);
}

static void handle_toplevel_closed(void *data,
		struct zwlr_foreign_toplevel_handle_v1 *handle)
{
	BshShell *shell = bsh_shell_get_default();
	BshWayland *wl = bsh_wayland_get_default();
	struct wm_toplevel *toplevel = data;
	struct bsh_window_manager *wm = toplevel->wm;

	/* labwc can send deactivation before the closed event. */
	bool was_active = wm->last_activated == toplevel;
	if (was_active)
		wm->last_activated = NULL;

	wm->toplevels = g_list_delete_link(wm->toplevels, toplevel->link);
	for (GList *tl = wm->toplevels; tl; tl = tl->next) {
		struct wm_toplevel *other = tl->data;
		/* Keep the chain: a window opened by this one now counts as opened by
		 * whoever opened this (データフォルダ -> J2ME launcher -> micromidp). */
		if (other->opener == toplevel) {
			/* Flash returns to and ends only its direct opener. */
			other->opener = g_strcmp0(other->app_id, FLASHLITE_APP_ID) == 0
				? NULL : toplevel->opener;
		}
	}
	update_softkey_focus(wm);
	zwlr_foreign_toplevel_handle_v1_destroy(handle);
	if (was_active)
		bsh_input_method_focus_gone(shell->input_method);
	if (was_active && !toplevel->ended_to_home) {
		/* Clear or a normal SWF exit returns to the original page or file list. */
		GList *tl = flashlite_has_opener(toplevel) ? NULL : wm->toplevels;
		g_debug("Active toplevel closed (app_id %s)", toplevel->app_id);
		for(; tl; tl = tl->next){
			struct wm_toplevel *next = tl->data;
			if (next->mapped && !next->closing && g_strcmp0(toplevel->app_id, next->app_id) == 0) {
				g_debug("Activating toplevel with same app_id");
				zwlr_foreign_toplevel_handle_v1_activate(
						next->handle,
						bsh_wayland_get_wl_seat(wl));
				break;
			}
		}
		if(!tl && toplevel->opener && !toplevel->opener->closing){
			g_debug("Returning to opener (app_id %s)", toplevel->opener->app_id);
			zwlr_foreign_toplevel_handle_v1_activate(
					toplevel->opener->handle,
					bsh_wayland_get_wl_seat(wl));
		} else if(!tl){
			g_debug("Could not find toplevel with same app_id");
			homescreen_show(shell->homescreen);
		}
	}
	g_free(toplevel->app_id);
	g_free(toplevel->title);
	g_free(toplevel);
	homescreen_refresh(shell->homescreen);
}

struct zwlr_foreign_toplevel_handle_v1_listener toplevel_listener = {
	.title = handle_toplevel_title,
	.app_id = handle_toplevel_app_id,
	.output_enter = handle_toplevel_output_enter,
	.output_leave = handle_toplevel_output_leave,
	.state = handle_toplevel_state,
	.done = handle_toplevel_done,
	.closed = handle_toplevel_closed,
};

static void handle_toplevel(void *data,
		struct zwlr_foreign_toplevel_manager_v1 *manager,
		struct zwlr_foreign_toplevel_handle_v1 *handle)
{
	struct bsh_window_manager *wm = data;
	struct wm_toplevel *toplevel = g_malloc0(sizeof(struct wm_toplevel));
	g_debug("Got toplevel");
	toplevel->wm = wm;
	toplevel->id = ++next_toplevel_id;
	toplevel->handle = handle;
	wm->toplevels = toplevel->link =
		g_list_prepend(wm->toplevels, toplevel);
	zwlr_foreign_toplevel_handle_v1_add_listener(handle,
			&toplevel_listener, toplevel);
}

static const struct zwlr_foreign_toplevel_manager_v1_listener
foreign_toplevel_manager_listener = {
	.toplevel = handle_toplevel,
};

int window_manager_open_app(struct bsh_window_manager *wm,
		GAppInfo *app)
{
	BshWayland *wl = bsh_wayland_get_default();
	GList *tl;
	for(tl = wm->toplevels; tl; tl = tl->next){
		struct wm_toplevel *toplevel = tl->data;
		/* A window that is closing would vanish: start the app again. */
		if (toplevel->closing || !bsh_app_matches(app, toplevel->app_id)) continue;

		g_debug("Found matching window (app_id %s)",
				toplevel->app_id);
		zwlr_foreign_toplevel_handle_v1_activate(toplevel->handle,
				bsh_wayland_get_wl_seat(wl));
		/* microMIDP: re-opening the Java app while it is suspended (中断)
		 * brings the same process back instead of starting another one. */
		if (g_strcmp0(toplevel->app_id, MMCTL_APP_ID) == 0)
			mmctl_resume_if_suspended();
		return 1;
	}
	return 0;
}

gboolean window_manager_focused_app_id_is(struct bsh_window_manager *wm,
		const char *app_id)
{
	for (GList *tl = wm->toplevels; tl; tl = tl->next) {
		struct wm_toplevel *toplevel = tl->data;
		if (toplevel->activated && toplevel->app_id &&
				g_str_equal(toplevel->app_id, app_id))
			return TRUE;
	}
	return FALSE;
}

void window_manager_go_prev(struct bsh_window_manager *wm)
{
	BshWayland *wl = bsh_wayland_get_default();
	struct wm_toplevel *toplevel;
	GList *tl;

	for (tl = wm->toplevels; tl; tl = tl->next) {
		if (!tl->next) {
			toplevel = tl->data;
			zwlr_foreign_toplevel_handle_v1_activate(
				toplevel->handle,
				bsh_wayland_get_wl_seat(wl));
			wm->toplevels = g_list_remove_link(
				wm->toplevels,
				toplevel->link);
			wm->toplevels = g_list_concat(
				toplevel->link,
				wm->toplevels);
			break;
		}
	}
}

void window_manager_go_next(struct bsh_window_manager *wm)
{
	BshWayland *wl = bsh_wayland_get_default();
	struct wm_toplevel *toplevel;

	if (!wm->toplevels || !wm->toplevels->next)
		return;

	toplevel = wm->toplevels->data;
	wm->toplevels = g_list_remove_link(
		wm->toplevels,
		toplevel->link);
	wm->toplevels = g_list_reverse(wm->toplevels);
	wm->toplevels = g_list_concat(
		toplevel->link,
		wm->toplevels);
	wm->toplevels = g_list_reverse(wm->toplevels);

	toplevel = wm->toplevels->data;
	zwlr_foreign_toplevel_handle_v1_activate(
		toplevel->handle,
		bsh_wayland_get_wl_seat(wl));
}

void window_manager_close(struct bsh_window_manager *wm)
{
	struct wm_toplevel *toplevel;

	if (!wm->toplevels)
		return;

	toplevel = wm->toplevels->data;
	toplevel->closing = 1;
	zwlr_foreign_toplevel_handle_v1_close(toplevel->handle);
}

/* Content opened from データフォルダ ends with the folder: close the window's opener when
 * it is the file manager. Only the file manager: an app another app happened to open over
 * it (an alarm, say) does not take its opener along. */
static void close_file_manager_opener(struct wm_toplevel *toplevel)
{
	struct wm_toplevel *o;
	int depth = 0;

	/* Up the chain of openers to the file manager, if there is one; a launcher in
	 * between (the J2ME manager) closes with it. */
	for (o = toplevel->opener; o && depth < 8; o = o->opener, depth++) {
		if (g_strcmp0(o->app_id, FILE_MANAGER_APP_ID) == 0)
			break;
	}
	if (!o || depth >= 8)
		return;
	for (o = toplevel->opener, depth = 0; o && depth < 8; o = o->opener, depth++) {
		gboolean last = g_strcmp0(o->app_id, FILE_MANAGER_APP_ID) == 0;
		if (!o->closing) {
			g_debug("Closing %s, which opened %s", o->app_id, toplevel->app_id);
			o->closing = 1;
			zwlr_foreign_toplevel_handle_v1_close(o->handle);
		}
		if (last)
			break;
	}
}

/* The end key ended or suspended app_id without closing its window here (micromidp's
 * dialog): close the data folder it was opened from, as for any other content. */
void window_manager_close_opener_of(struct bsh_window_manager *wm, const char *app_id)
{
	for (GList *tl = wm->toplevels; tl; tl = tl->next) {
		struct wm_toplevel *toplevel = tl->data;
		if (g_strcmp0(toplevel->app_id, app_id) == 0)
			close_file_manager_opener(toplevel);
	}
}

/* End goes straight to standby. Neither Flash nor its opener should restore
 * another window when the compositor eventually reports them closed. */
void window_manager_end_focused(struct bsh_window_manager *wm)
{
	for (GList *tl = wm->toplevels; tl; tl = tl->next) {
		struct wm_toplevel *toplevel = tl->data;

		if (!toplevel->activated || toplevel->closing)
			continue;
		g_debug("Closing the app in front: %s", toplevel->app_id);
		toplevel->closing = 1;
		zwlr_foreign_toplevel_handle_v1_close(toplevel->handle);
		if (g_strcmp0(toplevel->app_id, FLASHLITE_APP_ID) == 0) {
			toplevel->ended_to_home = 1;
			if (flashlite_has_opener(toplevel)) {
				struct wm_toplevel *opener = toplevel->opener;
				opener->closing = opener->ended_to_home = 1;
				zwlr_foreign_toplevel_handle_v1_close(opener->handle);
			}
		} else {
			close_file_manager_opener(toplevel);
		}
		return;
	}
}

void window_manager_close_all(struct bsh_window_manager *wm, const char *keep_app_id)
{
	for (GList *tl = wm->toplevels; tl; tl = tl->next) {
		struct wm_toplevel *toplevel = tl->data;

		if (keep_app_id && g_strcmp0(toplevel->app_id, keep_app_id) == 0)
			continue;
		g_debug("Going home: closing %s", toplevel->app_id);
		toplevel->closing = 1;
		zwlr_foreign_toplevel_handle_v1_close(toplevel->handle);
	}
}

/* The task switcher: the mapped apps, most recently used first, and their names. */
static gboolean switchable(struct wm_toplevel *toplevel)
{
	return toplevel->mapped && toplevel->app_id && !toplevel->closing;
}

static GPtrArray *running_app_names(struct bsh_window_manager *wm, GArray *ids)
{
	GPtrArray *names = g_ptr_array_new_with_free_func(g_free);

	for (GList *tl = wm->toplevels; tl; tl = tl->next) {
		struct wm_toplevel *toplevel = tl->data;
		g_autoptr(GDesktopAppInfo) info = NULL;
		const char *name;

		if (!switchable(toplevel))
			continue;
		if (ids)
			g_array_append_val(ids, toplevel->id);
		info = bsh_get_desktop_app_info_for_app_id(toplevel->app_id);
		name = info ? g_app_info_get_display_name(G_APP_INFO(info)) : toplevel->app_id;
		if (g_str_equal(toplevel->app_id, MMCTL_APP_ID) && mmctl_is_suspended())
			g_ptr_array_add(names, g_strdup_printf("%s（中断中）", name));
		else
			g_ptr_array_add(names, g_strdup(name));
	}
	return names;
}

GPtrArray *window_manager_running_apps(struct bsh_window_manager *wm)
{
	return running_app_names(wm, NULL);
}

GPtrArray *window_manager_switcher_names(struct bsh_window_manager *wm, GArray *ids)
{
	return running_app_names(wm, ids);
}

gboolean window_manager_switch_to(struct bsh_window_manager *wm, guint64 id)
{
	for (GList *tl = wm->toplevels; tl; tl = tl->next) {
		struct wm_toplevel *toplevel = tl->data;

		if (!switchable(toplevel) || toplevel->id != id)
			continue;
		bsh_app_launch_cancel();
		zwlr_foreign_toplevel_handle_v1_activate(toplevel->handle,
				bsh_wayland_get_wl_seat(bsh_wayland_get_default()));
		/* Most recently used first, as the list is shown. */
		wm->toplevels = g_list_remove_link(wm->toplevels, toplevel->link);
		wm->toplevels = g_list_concat(toplevel->link, wm->toplevels);
		if (g_strcmp0(toplevel->app_id, MMCTL_APP_ID) == 0)
			mmctl_resume_if_suspended();
		return TRUE;
	}
	return FALSE;
}

gboolean window_manager_has_window(struct bsh_window_manager *wm)
{
	if (!wm->toplevels)
		return FALSE;

	return TRUE;
}

struct bsh_window_manager *create_window_manager(void)
{
	BshWayland *wl = bsh_wayland_get_default();
	struct bsh_window_manager *wm = g_malloc0(sizeof(struct bsh_window_manager));

	zwlr_foreign_toplevel_manager_v1_add_listener(
			bsh_wayland_get_zwlr_foreign_toplevel_manager_v1(wl),
			&foreign_toplevel_manager_listener, wm);

	return wm;
}

/* Used to pass the configured side key through to its foreground app. */
gboolean window_manager_app_active(struct bsh_window_manager *wm, const char *desktop_id)
{
    if (!wm) return FALSE;
    for (GList *tl = wm->toplevels; tl; tl = tl->next) {
        struct wm_toplevel *top = tl->data;
        if (!top->activated || !top->app_id) continue;
        g_autoptr(GDesktopAppInfo) info = bsh_get_desktop_app_info_for_app_id(top->app_id);
        if (info && g_strcmp0(g_app_info_get_id(G_APP_INFO(info)), desktop_id) == 0) return TRUE;
    }
    return FALSE;
}

gboolean window_manager_focus_app_id(struct bsh_window_manager *wm, const char *app_id)
{
  if (!wm || !app_id) return FALSE;
  for (GList *l = wm->toplevels; l; l = l->next) {
    struct wm_toplevel *top = l->data;
    if (!top->closing && top->mapped && g_strcmp0(top->app_id, app_id) == 0) {
      zwlr_foreign_toplevel_handle_v1_activate(top->handle,
          bsh_wayland_get_wl_seat(bsh_wayland_get_default()));
      wl_display_flush(bsh_shell_get_default()->disp);
      return TRUE;
    }
  }
  return FALSE;
}
