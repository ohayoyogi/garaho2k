/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The real table of key_router.c over stub handlers: each logs its name and consumes the
 * key only when it is the one named in taker. */
#include <linux/input-event-codes.h>
#include "im_clear.h"
#include "im_kana.h"
#include "im_mode.h"
#include "im_shortcuts.h"
#include "im_symbols.h"
#include "input_method_private.h"
#include "key_router.h"
#include "system_menus.h"

static GString *calls;
static const char *taker;
static bool opening;

bool im_menus_opening(struct bsh_input_method *im)
{
	return opening;
}

void im_clear_cancel(struct bsh_input_method *im)
{
	g_assert_not_reached();
}

static bool called(const char *name, uint32_t key, bool down)
{
	g_string_append_printf(calls, "%s%s%s", calls->len ? " " : "", down ? "+" : "-", name);
	return !g_strcmp0(taker, name);
}

#define STUB(function, name) \
	bool function(struct bsh_input_method *im, uint32_t key, bool down) \
	{ return called(name, key, down); }
STUB(im_compose_key, "compose")
STUB(im_dialog_key, "dialog")
STUB(im_power_key, "power")
STUB(im_symbols_key, "symbols")
STUB(im_mode_key, "mode")
STUB(im_shortcut_key, "shortcut")
STUB(im_editing_key, "editing")
STUB(im_back_pending, "back")
STUB(im_kana_pound_key, "pound")
STUB(im_post_key, "post")
STUB(im_handle_kana_key, "kana")
int im_handle_key(struct bsh_input_method *im, uint32_t time, uint32_t key, bool down)
{
	return called("keymap", key, down);
}

/* Device code 1000 + action: the release must be found by the device's code. */
static void expect(GHashTable *pressed, uint32_t action, bool down, const char *who,
		   bool consumed, const char *log)
{
	taker = who;
	g_string_truncate(calls, 0);
	/* A release with another action: the one of the press counts. */
	bool ret = bsh_key_router_dispatch(NULL, pressed, 0, 1000 + action,
			down ? action : KEY_UNKNOWN, down);
	g_assert_cmpstr(calls->str, ==, log);
	g_assert_cmpint(ret, ==, consumed);
}

#define ALL(s) s "compose " s "dialog " s "power " s "symbols " s "mode " s "shortcut " \
	s "editing " s "back " s "pound " s "post " s "kana " s "keymap"

static void test_order(void)
{
	static const char *const names[] = { "dialog", "power", "symbols", "mode", "shortcut",
		"editing", "back", "pound", "post", "kana", "keymap" };
	g_autoptr(GHashTable) pressed = g_hash_table_new(NULL, NULL);

	expect(pressed, KEY_A, true, NULL, false, ALL("+"));
	/* Whoever consumes the key ends the walk. */
	for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree char *log = g_strdup(ALL("+"));
		g_autofree char *name = g_strconcat("+", names[i], NULL);
		*(strstr(log, name) + strlen(name)) = 0;
		expect(pressed, KEY_A, true, names[i], true, log);
	}
}

static void test_release(void)
{
	g_autoptr(GHashTable) pressed = g_hash_table_new(NULL, NULL);
	const char *to_power = "+compose +dialog +power";
	const char *to_shortcut = "+compose +dialog +power +symbols +mode +shortcut";
	const char *to_editing = "+compose +dialog +power +symbols +mode +shortcut +editing";
	const char *to_kana = "+compose +dialog +power +symbols +mode +shortcut +editing +back +pound +post +kana";

	/* The handler that took the press gets the release. */
	expect(pressed, KEY_BACKSPACE, true, "dialog", true, "+compose +dialog");
	expect(pressed, KEY_BACKSPACE, false, "dialog", true, "-dialog");
	expect(pressed, KEY_POWER, true, "power", true, to_power);
	expect(pressed, KEY_POWER, false, "power", true, "-dialog -power");
	for (uint32_t key = KEY_F3; key <= KEY_F7; key++) {
		expect(pressed, key, true, "shortcut", true, to_shortcut);
		expect(pressed, key, false, "shortcut", true, "-dialog -shortcut");
	}
	expect(pressed, KEY_BACKSPACE, true, "editing", true, to_editing);
	expect(pressed, KEY_BACKSPACE, false, "editing", true, "-dialog -editing");

	/* A consumed press consumes its release, without running the keymap's. */
	expect(pressed, KEY_NUMERIC_STAR, true, "kana", true, to_kana);
	expect(pressed, KEY_NUMERIC_STAR, false, NULL, true, "-dialog");
	/* The keymap's own keys: press and release. */
	expect(pressed, KEY_UP, true, "keymap", true, ALL("+"));
	expect(pressed, KEY_UP, false, NULL, true, "-dialog -keymap");
	/* Forwarded press, forwarded release; the keymap may still take the release. */
	expect(pressed, KEY_UP, true, NULL, false, ALL("+"));
	expect(pressed, KEY_UP, false, NULL, false, "-dialog -keymap");
	expect(pressed, KEY_UP, true, NULL, false, ALL("+"));
	expect(pressed, KEY_UP, false, "keymap", true, "-dialog -keymap");
	/* Clear that went to the app is not the editing handler's on release. */
	expect(pressed, KEY_BACKSPACE, true, NULL, false, ALL("+"));
	expect(pressed, KEY_BACKSPACE, false, NULL, false, "-dialog -keymap");
	g_assert_cmpuint(g_hash_table_size(pressed), ==, 0);
}

static void test_unpaired(void)
{
	g_autoptr(GHashTable) pressed = g_hash_table_new(NULL, NULL);

	/* A release whose press was not seen is offered to everyone and not remembered. */
	expect(pressed, KEY_A, false, NULL, false, ALL("-"));
	g_assert_cmpuint(g_hash_table_size(pressed), ==, 0);
	/* A press that only woke the screen: its release reaches no app. */
	bsh_key_router_swallow(pressed, 1000 + KEY_A, KEY_A);
	expect(pressed, KEY_A, false, NULL, true, "-dialog");
	bsh_key_router_swallow(pressed, 1000 + KEY_POWER, KEY_POWER);
	expect(pressed, KEY_POWER, false, "power", true, "-dialog -power");
}

static void test_menu_opening(void)
{
	g_autoptr(GHashTable) pressed = g_hash_table_new(NULL, NULL);

	expect(pressed, KEY_A, true, NULL, false, ALL("+"));
	opening = true;
	expect(pressed, KEY_1, true, NULL, true, "");
	expect(pressed, KEY_ENTER, true, NULL, true, "");
	expect(pressed, KEY_ENTER, false, NULL, true, "");
	expect(pressed, KEY_A, true, NULL, true, "");
	expect(pressed, KEY_A, false, "dialog", false, "");
	opening = false;
	expect(pressed, KEY_1, true, NULL, true, "");
	expect(pressed, KEY_1, false, NULL, true, "");
	g_assert_cmpuint(g_hash_table_size(pressed), ==, 0);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	calls = g_string_new(NULL);
	g_test_add_func("/key-router/order", test_order);
	g_test_add_func("/key-router/release", test_release);
	g_test_add_func("/key-router/unpaired", test_unpaired);
	g_test_add_func("/key-router/menu-opening", test_menu_opening);
	int result = g_test_run();
	g_string_free(calls, TRUE);
	return result;
}
