/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_LIST_MENU_H
#define BSH_LIST_MENU_H

#include <glib.h>
#include <stdint.h>

/* A short list at the bottom of the screen: Up and Down move round it, Enter chooses,
 * Back cancels. The shell's key grab feeds it; the app below keeps the focus. */
typedef struct _BshListMenu BshListMenu;

/* index is -1 when cancelled. The menu stays open until bsh_list_menu_close(), which
 * the callback may call. */
typedef void (*BshListMenuChoose)(int index, gpointer data);

/* title may be NULL. With digit_select the items are numbered and 1-9 choose directly. */
BshListMenu *bsh_list_menu_open(const char *title, const char *const *items, int n,
				int initial, gboolean digit_select,
				BshListMenuChoose choose, gpointer data);
/* TRUE = consumed: always, as every key belongs to an open menu. */
gboolean bsh_list_menu_key(BshListMenu *menu, uint32_t key, gboolean down);
/* Replace the items; the window keeps its size and scrolls. */
void bsh_list_menu_set_items(BshListMenu *menu, const char *const *items, int n);
void bsh_list_menu_select(BshListMenu *menu, int index);
void bsh_list_menu_close(BshListMenu *menu);

#endif
