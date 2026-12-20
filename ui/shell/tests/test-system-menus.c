/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <glib/gstdio.h>
#include <linux/input-event-codes.h>
#include "app_launch.h"
#include "bsh_wayland.h"
#include "cellular_manager.h"
#include "homescreen.h"
#include "im_clear.h"
#include "im_draw.h"
#include "im_kana.h"
#include "im_mode.h"
#include "im_shortcuts.h"
#include "im_symbols.h"
#include "input_method.h"
#include "input_method_private.h"
#include "key_router.h"
#include "layerwindow.h"
#include "micromidp_ctl.h"
#include "power_request.h"
#include "screen_record.h"
#include "shell.h"
#include "softkey_server.h"
#include "system_menus.h"
#include "touchpad.h"
#include "util.h"
#include "window_manager.h"

#define FILE_MANAGER_APP_ID "org.bananui.Files"
#define FLASHLITE_APP_ID "org.bananui.FlashLitePlayer"
#define BROWSER_APP_ID "io.github.keypad_browser.KeypadBrowser"

struct toplevel {
	const struct zwlr_foreign_toplevel_handle_v1_listener *listener;
	void *data;
	bool close_requested;
};

static BshShell shell;
static struct bsh_input_method im;
static GHashTable *pressed;
static bool home_visible, fail_create;
static gboolean launch_pending;
static guint creates, windows, handler_calls, forwarded, cancels, hides, closes, toasts;
static guint cancels_at_activate, hides_at_activate;
static void (*during_create)(void);
static const struct zwlr_foreign_toplevel_manager_v1_listener *manager_listener;
static int manager_proxy;
static void *manager_data;
static struct wl_proxy *activated;

static void route(uint32_t key, bool down)
{
	if (!bsh_key_router_dispatch(&im, pressed, 0, key, key, down))
		forwarded++;
}

static void tap(uint32_t key)
{
	route(key, true);
	route(key, false);
}

bWindow *bCreateLayerWindow(const char *namespace, struct wl_output *output, int w, int h,
		int layer, int margin_top, int margin_left, int margin_bottom, int margin_right,
		unsigned int anchor, int exclusive_zone, unsigned int keyboard_interactivity)
{
	creates++;
	if (during_create) {
		void (*dispatch)(void) = during_create;
		during_create = NULL;
		dispatch();
	}
	if (fail_create)
		return NULL;
	windows++;
	return g_new0(bWindow, 1);
}

void bDestroyWindow(bWindow *wnd)
{
	windows--;
	g_free(wnd);
}

void bRequestFrame(bWindow *wnd) {}
void bRegisterEventHandler(bEventHandler **list, bEventCallback cb, void *userdata) {}
void im_candidate_draw_text(bWindow *wnd, const char *text, int y, int size, const char *extra) {}

#define KEY_STUB(name) \
	bool name(struct bsh_input_method *im, uint32_t key, bool down) \
	{ handler_calls++; return false; }
KEY_STUB(im_compose_key)
KEY_STUB(im_dialog_key)
KEY_STUB(im_symbols_key)
KEY_STUB(im_mode_key)
KEY_STUB(im_editing_key)
KEY_STUB(im_back_pending)
KEY_STUB(im_kana_pound_key)
KEY_STUB(im_post_key)
KEY_STUB(im_handle_kana_key)

int im_handle_key(struct bsh_input_method *im, uint32_t time, uint32_t key, bool down)
{
	handler_calls++;
	return false;
}

void im_clear_cancel(struct bsh_input_method *im) {}
BshShell *bsh_shell_get_default(void) { return &shell; }
BshWayland *bsh_wayland_get_default(void) { return NULL; }
struct wl_seat *bsh_wayland_get_wl_seat(BshWayland *self) { return NULL; }

struct zwlr_foreign_toplevel_manager_v1 *
bsh_wayland_get_zwlr_foreign_toplevel_manager_v1(BshWayland *self)
{
	return (void *)&manager_proxy;
}

int wl_proxy_add_listener(struct wl_proxy *proxy, void (**implementation)(void), void *data)
{
	if (proxy == (void *)&manager_proxy) {
		manager_listener = (const void *)implementation;
		manager_data = data;
	} else {
		struct toplevel *top = (void *)proxy;
		top->listener = (const void *)implementation;
		top->data = data;
	}
	return 0;
}

uint32_t wl_proxy_get_version(struct wl_proxy *proxy) { return 1; }

struct wl_proxy *wl_proxy_marshal_flags(struct wl_proxy *proxy, uint32_t opcode,
		const struct wl_interface *interface, uint32_t version, uint32_t flags, ...)
{
	if (opcode == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_ACTIVATE) {
		cancels_at_activate = cancels;
		hides_at_activate = hides;
		activated = proxy;
	} else if (opcode == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_CLOSE) {
		struct toplevel *top = (void *)proxy;
		top->close_requested = true;
		closes++;
	}
	return NULL;
}

GDesktopAppInfo *bsh_get_desktop_app_info_for_app_id(const char *app_id) { return NULL; }
gboolean bsh_app_matches(GAppInfo *app, const char *app_id) { return FALSE; }
gboolean bsh_app_launch_pending(void) { return launch_pending; }
gboolean bsh_app_launch_ignore_mapped(const char *app_id) { return FALSE; }
void bsh_app_launch_mapped(const char *app_id) {}
void bsh_app_launch_cancel(void) { cancels++; }
void bsh_app_launch(GDesktopAppInfo *app) { g_assert_not_reached(); }
void bsh_screen_record_toggle(void) { g_assert_not_reached(); }
void bsh_touchpad_toggle(void) { g_assert_not_reached(); }
void bsh_input_method_focus_gone(struct bsh_input_method *im) {}
void softkey_server_focus(struct softkey_server *server, const char *app_id, const char *title) {}
gboolean homescreen_visible(struct bsh_homescreen *hs) { return home_visible; }
bool homescreen_is_active(struct bsh_homescreen *hs) { return home_visible; }
void homescreen_hide(struct bsh_homescreen *hs) { hides++; home_visible = false; }
void homescreen_show(struct bsh_homescreen *hs) { home_visible = true; }
void homescreen_refresh(struct bsh_homescreen *hs) {}
void homescreen_toast(struct bsh_homescreen *hs, const char *text) { toasts++; }
BshCellularManager *bsh_cellular_manager_get_default(void) { return NULL; }
gboolean bsh_cellular_manager_has_calls(BshCellularManager *self) { return FALSE; }
void bsh_cellular_manager_hangup_calls(BshCellularManager *self) { g_assert_not_reached(); }
gboolean bsh_dialer_visible(BshDialer *self) { return FALSE; }
void bsh_dialer_hide(BshDialer *self) {}
gboolean mmctl_dialog_available(void) { return FALSE; }
gboolean mmctl_is_suspended(void) { return FALSE; }
void mmctl_resume_if_suspended(void) {}
void mmctl_dialog_start(void (*ready)(gpointer data), gpointer data) { g_assert_not_reached(); }
void mmctl_dialog_suspend(void (*done)(gpointer data), gpointer data) { g_assert_not_reached(); }
void mmctl_dialog_cancel(void) { g_assert_not_reached(); }
void mmctl_dialog_exit(void) { g_assert_not_reached(); }
gboolean bsh_power_request(const char *request) { g_assert_not_reached(); }

GDBusConnection *g_bus_get_sync(GBusType bus_type, GCancellable *cancellable, GError **error)
{
	return NULL;
}

static void map(struct toplevel *top, const char *name)
{
	struct zwlr_foreign_toplevel_handle_v1 *handle = (void *)top;
	top->close_requested = false;
	manager_listener->toplevel(manager_data, (void *)&manager_proxy, handle);
	top->listener->app_id(top->data, handle, name);
	top->listener->done(top->data, handle);
}

static void set_active(struct toplevel *top, bool active)
{
	uint32_t state = ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED;
	struct wl_array states = { .size = active ? sizeof(state) : 0, .data = &state };
	top->listener->state(top->data, (void *)top, &states);
}

static void unmap(struct toplevel *top)
{
	set_active(top, false);
	top->listener->closed(top->data, (void *)top);
}

static void setup(void)
{
	shell.window_manager = create_window_manager();
	im.menus = im_menus_new();
	im.shortcuts = im_shortcuts_new();
	pressed = g_hash_table_new(NULL, NULL);
	home_visible = true;
	fail_create = false;
	launch_pending = TRUE;
	creates = windows = handler_calls = forwarded = cancels = hides = closes = toasts = 0;
	cancels_at_activate = hides_at_activate = 0;
	activated = NULL;
}

static void teardown(void)
{
	g_assert_cmpuint(windows, ==, 0);
	g_assert_cmpuint(g_hash_table_size(pressed), ==, 0);
	g_assert_null(g_main_context_find_source_by_user_data(NULL, &im));
	g_hash_table_unref(pressed);
	g_free(im.menus);
	g_free(im.shortcuts);
	g_free(shell.window_manager);
}

static void test_active_close(gconstpointer data)
{
	struct toplevel top;
	setup();
	map(&top, "A");
	home_visible = false;
	set_active(&top, true);
	if (GPOINTER_TO_INT(data))
		set_active(&top, false);
	top.listener->closed(top.data, (void *)&top);
	g_assert_true(home_visible);

	/* A later inactive window can reuse the Wayland handle. */
	map(&top, "B");
	home_visible = false;
	unmap(&top);
	g_assert_false(home_visible);
	teardown();
}

static void test_close_after_switch(void)
{
	struct toplevel a, b;
	setup();
	map(&a, "A");
	map(&b, "B");
	home_visible = false;
	set_active(&a, true);
	set_active(&b, true);
	unmap(&a);
	g_assert_false(home_visible);
	unmap(&b);
	g_assert_true(home_visible);
	teardown();
}

static void map_opened(struct toplevel *opener, const char *opener_id,
		struct toplevel *top, const char *app_id)
{
	map(opener, opener_id);
	set_active(opener, true);
	home_visible = false;
	launch_pending = FALSE;
	map(top, app_id);
	set_active(opener, false);
	set_active(top, true);
}

static void end_app(void)
{
	tap(KEY_POWER);
	while (g_main_context_iteration(NULL, FALSE)) {}
}

static void test_end_flashlite(gconstpointer opener_id)
{
	struct toplevel other_player, other_opener, opener, player;
	setup();
	map(&other_player, FLASHLITE_APP_ID);
	map(&other_opener, opener_id);
	map_opened(&opener, opener_id, &player, FLASHLITE_APP_ID);
	end_app();
	g_assert_cmpuint(closes, ==, 2);
	g_assert_true(player.close_requested);
	g_assert_true(opener.close_requested);
	g_assert_false(other_player.close_requested);
	g_assert_false(other_opener.close_requested);
	g_assert_true(home_visible);
	g_assert_null(activated);

	/* The player stays active and its closed event has not arrived. */
	end_app();
	g_assert_cmpuint(closes, ==, 2);
	unmap(&player);
	g_assert_null(activated);
	/* Even if the compositor briefly focuses the opener, do not restore
	 * another instance or cover the user's next app with standby again. */
	set_active(&opener, true);
	home_visible = false;
	unmap(&opener);
	g_assert_null(activated);
	g_assert_false(home_visible);
	unmap(&other_opener);
	unmap(&other_player);
	teardown();
}

static void test_flashlite_return(gconstpointer opener_id)
{
	struct toplevel other_player, opener, player;
	setup();
	map(&other_player, FLASHLITE_APP_ID);
	map_opened(&opener, opener_id, &player, FLASHLITE_APP_ID);
	tap(KEY_BACKSPACE);
	g_assert_cmpuint(forwarded, ==, 2);
	/* Clear is handled by the player, which exits normally. */
	unmap(&player);
	g_assert_true(activated == (void *)&opener);
	g_assert_cmpuint(closes, ==, 0);
	g_assert_false(home_visible);
	unmap(&opener);
	unmap(&other_player);
	teardown();
}

static void test_flashlite_chain(gconstpointer data)
{
	struct toplevel files, browser, player;
	setup();
	map_opened(&files, FILE_MANAGER_APP_ID, &browser, BROWSER_APP_ID);
	map(&player, FLASHLITE_APP_ID);
	set_active(&browser, false);
	set_active(&player, true);
	if (GPOINTER_TO_INT(data))
		unmap(&browser);
	end_app();
	g_assert_true(home_visible);
	g_assert_true(player.close_requested);
	g_assert_false(files.close_requested);
	if (!GPOINTER_TO_INT(data)) {
		g_assert_true(browser.close_requested);
		unmap(&browser);
	}
	player.listener->closed(player.data, (void *)&player);
	g_assert_null(activated);
	unmap(&files);
	teardown();
}

static void test_end_standby(void)
{
	struct toplevel browser, player;
	setup();
	map_opened(&browser, BROWSER_APP_ID, &player, FLASHLITE_APP_ID);
	home_visible = true;
	end_app();
	g_assert_cmpuint(closes, ==, 0);
	g_assert_true(home_visible);
	unmap(&player);
	unmap(&browser);
	teardown();
}

static void test_end_other_app(void)
{
	struct toplevel browser, app;
	setup();
	map_opened(&browser, BROWSER_APP_ID, &app, "A");
	end_app();
	g_assert_cmpuint(closes, ==, 1);
	g_assert_true(app.close_requested);
	g_assert_false(browser.close_requested);
	g_assert_true(home_visible);
	unmap(&app);
	g_assert_true(home_visible);
	unmap(&browser);
	teardown();
}

static void test_switch_reordered(void)
{
	struct toplevel a, b;
	setup();
	map(&a, "A");
	map(&b, "B");
	im_switch_open(&im);
	set_active(&a, true);
	tap(KEY_ENTER);
	g_assert_true(activated == (void *)&b);
	g_assert_cmpuint(cancels_at_activate, ==, 1);
	g_assert_cmpuint(hides_at_activate, ==, 0);
	g_assert_cmpuint(cancels, ==, 1);
	g_assert_cmpuint(hides, ==, 1);
	unmap(&a);
	unmap(&b);
	teardown();
}

enum { CLOSED, CLOSING, REPLACED };

static void test_switch_missing(gconstpointer data)
{
	int state = GPOINTER_TO_INT(data);
	struct toplevel a, b;
	setup();
	map(&a, "A");
	map(&b, "B");
	im_switch_open(&im);
	if (state == CLOSING) {
		window_manager_close(shell.window_manager);
		g_assert_cmpuint(closes, ==, 1);
	} else {
		unmap(&b);
		/* Reuse both the app ID and the fake Wayland handle. */
		if (state == REPLACED)
			map(&b, "B");
	}
	tap(KEY_1);
	g_assert_null(activated);
	g_assert_cmpuint(cancels, ==, 0);
	g_assert_cmpuint(hides, ==, 0);
	g_assert_cmpuint(windows, ==, 0);
	unmap(&a);
	if (state != CLOSED)
		unmap(&b);
	teardown();
}

static void nested_keys(void)
{
	guint before = handler_calls;
	tap(KEY_F3);
	tap(KEY_CAMERA);
	tap(KEY_F3);
	tap(KEY_CAMERA);
	tap(KEY_1);
	route(KEY_ENTER, true);
	tap(KEY_POWER);
	g_assert_cmpuint(handler_calls, ==, before);
	g_assert_cmpuint(forwarded, ==, 0);
}

static void test_repeated_open(gconstpointer data)
{
	uint32_t key = GPOINTER_TO_UINT(data);
	struct toplevel top;
	setup();
	map(&top, "A");
	during_create = nested_keys;
	tap(key);
	g_assert_cmpuint(creates, ==, 1);
	g_assert_cmpuint(windows, ==, 1);
	guint before = handler_calls;
	route(KEY_ENTER, false);
	g_assert_cmpuint(handler_calls, ==, before);
	g_assert_cmpuint(forwarded, ==, 0);
	tap(KEY_ESC);
	while (g_main_context_iteration(NULL, FALSE)) {}
	g_assert_cmpuint(cancels, ==, 0);
	g_assert_cmpuint(closes, ==, 0);
	unmap(&top);
	teardown();
}

static void tap_power(void)
{
	tap(KEY_POWER);
}

static void test_nested_short_power(void)
{
	struct toplevel top;
	setup();
	map(&top, "A");
	set_active(&top, true);
	home_visible = false;
	during_create = tap_power;
	tap(KEY_CAMERA);
	while (g_main_context_iteration(NULL, FALSE)) {}
	g_assert_cmpuint(cancels, ==, 0);
	g_assert_cmpuint(closes, ==, 0);
	tap(KEY_ESC);
	unmap(&top);
	teardown();
}

static void release_power_and_hold(void)
{
	route(KEY_POWER, false);
	route(KEY_F5, false);
}

static void test_pending_releases(void)
{
	struct toplevel top;
	setup();
	map(&top, "A");
	set_active(&top, true);
	home_visible = false;
	route(KEY_POWER, true);
	route(KEY_F5, true);
	during_create = release_power_and_hold;
	tap(KEY_CAMERA);
	while (g_main_context_iteration(NULL, FALSE)) {}
	g_assert_cmpuint(closes, ==, 0);
	g_assert_cmpuint(cancels, ==, 0);
	g_assert_cmpuint(toasts, ==, 0);
	g_assert_cmpuint(windows, ==, 1);
	/* A fresh power press still starts its timer. */
	route(KEY_POWER, true);
	g_assert_nonnull(g_main_context_find_source_by_user_data(NULL, &im));
	route(KEY_POWER, false);
	unmap(&top);
	teardown();
}

static void release_power(void)
{
	route(KEY_POWER, false);
}

static void test_power_overlay(void)
{
	struct toplevel top;
	setup();
	map(&top, "A");
	im_switch_open(&im);
	route(KEY_POWER, true);
	during_create = release_power;
	GSource *timer = g_main_context_find_source_by_user_data(NULL, &im);
	g_assert_nonnull(timer);
	g_source_set_ready_time(timer, 0);
	g_main_context_iteration(NULL, FALSE);
	g_assert_cmpuint(windows, ==, 2);
	/* Short power closes the switcher first, leaving the power menu open. */
	tap(KEY_POWER);
	g_assert_cmpuint(windows, ==, 1);
	tap(KEY_POWER);
	g_assert_cmpuint(windows, ==, 0);
	g_assert_cmpuint(cancels, ==, 0);
	unmap(&top);
	teardown();
}

static void test_create_failure(void)
{
	struct toplevel top;
	setup();
	map(&top, "A");
	fail_create = true;
	im_switch_open(&im);
	g_assert_cmpuint(windows, ==, 0);
	fail_create = false;
	im_switch_open(&im);
	im_switch_open(&im);
	g_assert_cmpuint(creates, ==, 2);
	g_assert_cmpuint(windows, ==, 1);
	tap(KEY_ESC);
	unmap(&top);
	teardown();
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_autofree char *config = g_dir_make_tmp("test-system-menus-XXXXXX", NULL);
	g_assert_nonnull(config);
	g_autofree char *dir = g_build_filename(config, "bananui", NULL);
	g_autofree char *file = g_build_filename(dir, "shell.ini", NULL);
	g_assert_true(g_setenv("XDG_CONFIG_HOME", config, TRUE));
	g_assert_cmpint(g_mkdir(dir, 0700), ==, 0);
	g_assert_true(g_file_set_contents(file, "[shortcuts]\nmail=switcher\nside=manner\n"
			"user1=toast:short\nuser1-long=toast:long\n", -1, NULL));

	g_test_add_data_func("/window-manager/close/active", GINT_TO_POINTER(0), test_active_close);
	g_test_add_data_func("/window-manager/close/deactivated", GINT_TO_POINTER(1), test_active_close);
	g_test_add_func("/window-manager/close/after-switch", test_close_after_switch);
	g_test_add_data_func("/system-menus/end/flashlite-browser", BROWSER_APP_ID, test_end_flashlite);
	g_test_add_data_func("/system-menus/end/flashlite-files", FILE_MANAGER_APP_ID, test_end_flashlite);
	g_test_add_data_func("/system-menus/clear/flashlite-browser", BROWSER_APP_ID, test_flashlite_return);
	g_test_add_data_func("/system-menus/clear/flashlite-files", FILE_MANAGER_APP_ID, test_flashlite_return);
	g_test_add_data_func("/system-menus/end/flashlite-chain", GINT_TO_POINTER(0), test_flashlite_chain);
	g_test_add_data_func("/system-menus/end/flashlite-opener-gone", GINT_TO_POINTER(1), test_flashlite_chain);
	g_test_add_func("/system-menus/end/standby", test_end_standby);
	g_test_add_func("/system-menus/end/other-app", test_end_other_app);
	g_test_add_func("/system-menus/switch/reordered", test_switch_reordered);
	g_test_add_data_func("/system-menus/switch/closed", GINT_TO_POINTER(CLOSED), test_switch_missing);
	g_test_add_data_func("/system-menus/switch/closing", GINT_TO_POINTER(CLOSING), test_switch_missing);
	g_test_add_data_func("/system-menus/switch/replaced", GINT_TO_POINTER(REPLACED), test_switch_missing);
	g_test_add_data_func("/system-menus/open/switcher", GUINT_TO_POINTER(KEY_F3), test_repeated_open);
	g_test_add_data_func("/system-menus/open/manner", GUINT_TO_POINTER(KEY_CAMERA), test_repeated_open);
	g_test_add_func("/system-menus/open/short-power", test_nested_short_power);
	g_test_add_func("/system-menus/open/pending-releases", test_pending_releases);
	g_test_add_func("/system-menus/open/power-overlay", test_power_overlay);
	g_test_add_func("/system-menus/open/failure", test_create_failure);
	int result = g_test_run();
	g_remove(file);
	g_rmdir(dir);
	g_rmdir(config);
	return result;
}
