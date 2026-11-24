/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-keymap.h - mapping from keys to browser actions */
#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef enum {
  KB_ACTION_NONE = 0,
  /* navigation keys */
  KB_ACTION_UP,
  KB_ACTION_DOWN,
  KB_ACTION_LEFT,
  KB_ACTION_RIGHT,
  KB_ACTION_SELECT,
  KB_ACTION_SOFT_LEFT,
  KB_ACTION_SOFT_RIGHT,
  KB_ACTION_BACK,
  /* shortcuts */
  KB_ACTION_MENU,
  KB_ACTION_GO_BACK,
  KB_ACTION_GO_FORWARD,
  KB_ACTION_RELOAD,
  KB_ACTION_ADDRESS,
  KB_ACTION_BOOKMARKS,
  KB_ACTION_HISTORY,
  KB_ACTION_PAGE_UP,
  KB_ACTION_PAGE_DOWN,
  KB_ACTION_TOP,
  KB_ACTION_BOTTOM,
  KB_ACTION_ZOOM_IN,
  KB_ACTION_ZOOM_OUT,
  KB_ACTION_ZOOM_RESET,
  KB_ACTION_POINTER_TOGGLE,
  KB_ACTION_TABS,
  KB_ACTION_NEW_TAB,
  KB_ACTION_NEXT_TAB,
  KB_ACTION_CLOSE_TAB,
  KB_ACTION_ADD_BOOKMARK,
  KB_ACTION_IMAGES_TOGGLE,
  KB_ACTION_QUIT,
  KB_N_ACTIONS
} KbAction;

typedef struct _KbKeymap KbKeymap;

/* A key: an X keysym value (as used by GDK and xkbcommon) plus modifier
 * mask (GDK_CONTROL_MASK etc.; only Shift, Control and Alt are compared). */
typedef struct {
  guint keyval;
  guint mods;
} KbKey;

const char *kb_action_to_name (KbAction action);
KbAction    kb_action_from_name (const char *name);

KbKeymap *kb_keymap_new (void);          /* empty */
KbKeymap *kb_keymap_new_default (void);  /* built-in defaults */
void      kb_keymap_free (KbKeymap *map);

/* Parse one key spec such as "F1", "asterisk", "<Control>l" or "Ctrl+L".
 * Returns FALSE when the name is unknown. */
gboolean  kb_key_parse (const char *spec, KbKey *out);

/* Bind keys to an action from a list "Key1;Key2". An empty list unbinds the
 * action. Unknown keys are reported in @error but the known ones are bound. */
gboolean  kb_keymap_set_binding (KbKeymap   *map,
                                 KbAction    action,
                                 const char *keys,
                                 GError    **error);

/* Override bindings with the entries of @group in @kf.  Each key is an
 * action name, each value a ';'-separated list of keys. */
gboolean  kb_keymap_load_keyfile (KbKeymap   *map,
                                  GKeyFile   *kf,
                                  const char *group,
                                  GError    **error);

KbAction  kb_keymap_lookup (const KbKeymap *map, guint keyval, guint mods);

/* First key bound to @action as a short label (e.g. "5", "*"), or NULL. */
char     *kb_keymap_label_for (const KbKeymap *map, KbAction action);

G_END_DECLS
