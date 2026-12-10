/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The menu over a window without a compositor: it draws on an image, and the text it
 * draws is recorded. */
#include <bananui/bananui.h>
#include <linux/input-event-codes.h>
#include "bsh_wayland.h"
#include "im_draw.h"
#include "layerwindow.h"
#include "list_menu.h"

static bWindow *window;
static int height, chosen, calls;
static GString *drawn;

bWindow *bCreateLayerWindow(const char *namespace, struct wl_output *output, int w, int h,
		int layer, int margin_top, int margin_left, int margin_bottom, int margin_right,
		unsigned int anchor, int exclusive_zone, unsigned int keyboard_interactivity)
{
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 192, h);
	window = g_new0(bWindow, 1);
	window->width = 192;
	window->height = height = h;
	window->renderer = cairo_create(surface);
	cairo_surface_destroy(surface);
	return window;
}

void bDestroyWindow(bWindow *wnd)
{
	g_assert_true(wnd == window);
	cairo_destroy(wnd->renderer);
	g_clear_pointer(&window, g_free);
}

void bRequestFrame(bWindow *wnd)
{
	g_assert_true(wnd == window);
}

/* "label" or, in the selected row, "[label]" */
void im_candidate_draw_text(bWindow *wnd, const char *text, int y, int size, const char *extra)
{
	cairo_surface_t *surface = cairo_get_target(wnd->renderer);
	cairo_surface_flush(surface);
	const guint32 *row = (const guint32 *)(cairo_image_surface_get_data(surface) +
			y * cairo_image_surface_get_stride(surface));
	gboolean selected = (row[0] & 0xff) > 0x80;
	g_string_append_printf(drawn, selected ? "[%s]" : "%s", text);
	g_string_append_c(drawn, '|');
}

static void assert_drawn(const char *expected)
{
	g_string_truncate(drawn, 0);
	bTriggerEvent(window->redraw, NULL);
	g_assert_cmpstr(drawn->str, ==, expected);
}

static void choose(int index, gpointer data)
{
	BshListMenu **menu = data;
	chosen = index;
	calls++;
	if (menu) g_clear_pointer(menu, bsh_list_menu_close);
}

static void press(BshListMenu *menu, uint32_t key)
{
	int before = calls;
	g_assert_true(bsh_list_menu_key(menu, key, TRUE));
	if (calls == before) /* still open: the release does nothing */
		g_assert_true(bsh_list_menu_key(menu, key, FALSE));
}

static const char *const abc[] = { "a", "b", "c" };

static void test_move(void)
{
	BshListMenu *menu = bsh_list_menu_open(NULL, abc, 3, 2, FALSE, choose, NULL);
	g_assert_cmpint(height, ==, 96);
	assert_drawn("a|b|[c]|");
	press(menu, KEY_DOWN);
	assert_drawn("[a]|b|c|");
	press(menu, KEY_UP);
	assert_drawn("a|b|[c]|");
	press(menu, KEY_UP);
	assert_drawn("a|[b]|c|");
	calls = 0;
	press(menu, KEY_ENTER);
	g_assert_cmpint(calls, ==, 1);
	g_assert_cmpint(chosen, ==, 1);
	/* The callback did not close it: still usable. */
	bsh_list_menu_select(menu, 0);
	assert_drawn("[a]|b|c|");
	bsh_list_menu_close(menu);
	g_assert_null(window);
}

static void test_digits(void)
{
	BshListMenu *menu = bsh_list_menu_open("t", abc, 3, 0, TRUE, choose, &menu);
	g_assert_cmpint(height, ==, 128);
	assert_drawn("t|[1 a]|2 b|3 c|");
	calls = 0;
	press(menu, KEY_4);
	press(menu, KEY_0);
	g_assert_cmpint(calls, ==, 0);
	press(menu, KEY_3);
	g_assert_cmpint(calls, ==, 1);
	g_assert_cmpint(chosen, ==, 2);
	g_assert_null(menu);
	g_assert_null(window);

	menu = bsh_list_menu_open(NULL, abc, 3, 0, FALSE, choose, &menu);
	press(menu, KEY_2);
	g_assert_cmpint(calls, ==, 1);
	bsh_list_menu_close(menu);
}

static void test_cancel(void)
{
	static const uint32_t keys[] = { KEY_BACKSPACE, KEY_ESC };
	for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
		BshListMenu *menu = bsh_list_menu_open(NULL, abc, 3, 1, TRUE, choose, &menu);
		calls = 0;
		press(menu, keys[i]);
		g_assert_cmpint(calls, ==, 1);
		g_assert_cmpint(chosen, ==, -1);
		g_assert_null(menu);
	}
}

static void test_items(void)
{
	static const char *const ten[] = { "a", "b", "c", "d", "e", "f", "g", "h", "i", "j" };
	BshListMenu *menu = bsh_list_menu_open("t", ten, 10, 0, TRUE, choose, NULL);
	/* Eight rows at most, scrolled to the choice; only 1-9 have a digit. */
	g_assert_cmpint(height, ==, 9 * 32);
	assert_drawn("t|[1 a]|2 b|3 c|4 d|5 e|6 f|7 g|8 h|");
	press(menu, KEY_UP);
	assert_drawn("t|3 c|4 d|5 e|6 f|7 g|8 h|9 i|[  j]|");
	/* Fewer items: the choice stays inside. */
	bsh_list_menu_set_items(menu, abc, 3);
	assert_drawn("t|1 a|2 b|[3 c]|");
	bsh_list_menu_set_items(menu, (const char *const[]){ "x", "y", "z" }, 3);
	assert_drawn("t|1 x|2 y|[3 z]|");
	/* None: only cancelling is left. */
	bsh_list_menu_set_items(menu, NULL, 0);
	assert_drawn("t|");
	calls = 0;
	press(menu, KEY_DOWN);
	press(menu, KEY_ENTER);
	press(menu, KEY_1);
	g_assert_cmpint(calls, ==, 0);
	press(menu, KEY_ESC);
	g_assert_cmpint(chosen, ==, -1);
	bsh_list_menu_close(menu);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	drawn = g_string_new(NULL);
	g_test_add_func("/list-menu/move", test_move);
	g_test_add_func("/list-menu/digits", test_digits);
	g_test_add_func("/list-menu/cancel", test_cancel);
	g_test_add_func("/list-menu/items", test_items);
	return g_test_run();
}
