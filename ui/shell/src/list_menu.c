/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <bananui/bananui.h>
#include <linux/input-event-codes.h>
#include "bsh_wayland.h"
#include "im_draw.h"
#include "layerwindow.h"
#include "list_menu.h"

#define ROW 32
#define MAX_ROWS 8

struct _BshListMenu {
	bWindow *window;
	char *title;
	GPtrArray *items;
	int choice, rows;
	gboolean digit_select;
	BshListMenuChoose choose;
	gpointer data;
};

static int render(void *param, void *data)
{
	BshListMenu *menu = data;
	bWindow *wnd = menu->window;
	int first = MAX(0, menu->choice - menu->rows + 1), y = 0;

	cairo_set_source_rgb(wnd->renderer, .08, .08, .08);
	cairo_paint(wnd->renderer);
	if (menu->title) {
		cairo_set_source_rgb(wnd->renderer, .7, .7, .7);
		im_candidate_draw_text(wnd, menu->title, 4, 16, NULL);
		y = ROW;
	}
	for (int i = first; i < (int)menu->items->len && i < first + menu->rows; i++, y += ROW) {
		const char *item = g_ptr_array_index(menu->items, i);
		g_autofree char *label = !menu->digit_select ? g_strdup(item) :
			i < 9 ? g_strdup_printf("%d %s", i + 1, item) : g_strdup_printf("  %s", item);
		if (i == menu->choice) {
			cairo_set_source_rgb(wnd->renderer, .2, .35, .65);
			cairo_rectangle(wnd->renderer, 0, y, wnd->width, ROW);
			cairo_fill(wnd->renderer);
		}
		cairo_set_source_rgb(wnd->renderer, 1, 1, 1);
		im_candidate_draw_text(wnd, label, y + 4, 16, NULL);
	}
	return 1;
}

static void set_items(BshListMenu *menu, const char *const *items, int n)
{
	g_clear_pointer(&menu->items, g_ptr_array_unref);
	menu->items = g_ptr_array_new_with_free_func(g_free);
	for (int i = 0; i < n; i++)
		g_ptr_array_add(menu->items, g_strdup(items[i]));
	menu->choice = CLAMP(menu->choice, 0, MAX(0, n - 1));
}

BshListMenu *bsh_list_menu_open(const char *title, const char *const *items, int n,
				int initial, gboolean digit_select,
				BshListMenuChoose choose, gpointer data)
{
	BshListMenu *menu = g_new0(BshListMenu, 1);

	menu->title = g_strdup(title);
	menu->choice = initial;
	menu->rows = CLAMP(n, 1, MAX_ROWS);
	menu->digit_select = digit_select;
	menu->choose = choose;
	menu->data = data;
	set_items(menu, items, n);
	menu->window = bCreateLayerWindow("bananui menu", NULL, 0,
		(menu->rows + (title ? 1 : 0)) * ROW,
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, 0, 0, 0, 0,
		ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
		ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0);
	if (!menu->window) {
		bsh_list_menu_close(menu);
		return NULL;
	}
	bRegisterEventHandler(&menu->window->redraw, render, menu);
	bRequestFrame(menu->window);
	return menu;
}

gboolean bsh_list_menu_key(BshListMenu *menu, uint32_t key, gboolean down)
{
	int n = menu->items->len;

	if (!down)
		return TRUE;
	if (key == KEY_BACKSPACE || key == KEY_ESC)
		menu->choose(-1, menu->data);
	else if (n && (key == KEY_UP || key == KEY_DOWN))
		bsh_list_menu_select(menu, (menu->choice + (key == KEY_DOWN ? 1 : n - 1)) % n);
	else if (n && key == KEY_ENTER)
		menu->choose(menu->choice, menu->data);
	else if (menu->digit_select && key >= KEY_1 && key <= KEY_9 && (int)(key - KEY_1) < n)
		menu->choose(key - KEY_1, menu->data);
	/* menu may be gone now */
	return TRUE;
}

void bsh_list_menu_set_items(BshListMenu *menu, const char *const *items, int n)
{
	set_items(menu, items, n);
	bRequestFrame(menu->window);
}

void bsh_list_menu_select(BshListMenu *menu, int index)
{
	menu->choice = index;
	bRequestFrame(menu->window);
}

void bsh_list_menu_close(BshListMenu *menu)
{
	g_clear_pointer(&menu->window, bDestroyWindow);
	g_ptr_array_unref(menu->items);
	g_free(menu->title);
	g_free(menu);
}
