/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-keymap.c - mapping from keys to browser actions */
#include "kb-keymap.h"

#include <gdk/gdk.h>
#include <xkbcommon/xkbcommon.h>
#include <string.h>

#define KB_MOD_MASK (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK)

typedef struct {
  KbKey key;
  KbAction action;
} Binding;

struct _KbKeymap {
  GArray *bindings; /* Binding */
};

static const char *const action_names[KB_N_ACTIONS] = {
  [KB_ACTION_NONE] = "none",
  [KB_ACTION_UP] = "up",
  [KB_ACTION_DOWN] = "down",
  [KB_ACTION_LEFT] = "left",
  [KB_ACTION_RIGHT] = "right",
  [KB_ACTION_SELECT] = "select",
  [KB_ACTION_SOFT_LEFT] = "soft-left",
  [KB_ACTION_SOFT_RIGHT] = "soft-right",
  [KB_ACTION_BACK] = "back",
  [KB_ACTION_MENU] = "menu",
  [KB_ACTION_GO_BACK] = "go-back",
  [KB_ACTION_GO_FORWARD] = "go-forward",
  [KB_ACTION_RELOAD] = "reload",
  [KB_ACTION_ADDRESS] = "address",
  [KB_ACTION_BOOKMARKS] = "bookmarks",
  [KB_ACTION_HISTORY] = "history",
  [KB_ACTION_PAGE_UP] = "page-up",
  [KB_ACTION_PAGE_DOWN] = "page-down",
  [KB_ACTION_TOP] = "top",
  [KB_ACTION_BOTTOM] = "bottom",
  [KB_ACTION_ZOOM_IN] = "zoom-in",
  [KB_ACTION_ZOOM_OUT] = "zoom-out",
  [KB_ACTION_ZOOM_RESET] = "zoom-reset",
  [KB_ACTION_POINTER_TOGGLE] = "pointer-toggle",
  [KB_ACTION_TABS] = "tabs",
  [KB_ACTION_NEW_TAB] = "new-tab",
  [KB_ACTION_NEXT_TAB] = "next-tab",
  [KB_ACTION_CLOSE_TAB] = "close-tab",
  [KB_ACTION_ADD_BOOKMARK] = "add-bookmark",
  [KB_ACTION_IMAGES_TOGGLE] = "images-toggle",
  [KB_ACTION_QUIT] = "quit",
};

/* Defaults. The KYF31 and many feature phones send F1/F2 for the soft keys;
 * desktop-friendly alternatives are bound as well. */
static const struct { KbAction action; const char *keys; } default_bindings[] = {
  { KB_ACTION_UP, "Up;KP_Up" },
  { KB_ACTION_DOWN, "Down;KP_Down" },
  { KB_ACTION_LEFT, "Left;KP_Left" },
  { KB_ACTION_RIGHT, "Right;KP_Right" },
  { KB_ACTION_SELECT, "Return;KP_Enter;XF86Select" },
  /* Phones such as the Kyocera KYF31 send XF86KbdLcdMenu1/2 for the soft keys. */
  { KB_ACTION_SOFT_LEFT, "F1;XF86KbdLcdMenu1;Menu" },
  { KB_ACTION_SOFT_RIGHT, "F2;XF86KbdLcdMenu2;Escape" },
  { KB_ACTION_BACK, "BackSpace;XF86Back" },
  { KB_ACTION_ZOOM_OUT, "1;KP_1;XF86Numeric1;<Control>minus" },
  { KB_ACTION_PAGE_UP, "2;KP_2;XF86Numeric2;Page_Up;F3" },
  { KB_ACTION_ZOOM_IN, "3;KP_3;XF86Numeric3;<Control>plus;<Control>equal" },
  { KB_ACTION_GO_BACK, "4;KP_4;XF86Numeric4;<Alt>Left" },
  { KB_ACTION_ADDRESS, "5;KP_5;XF86Numeric5;<Control>l" },
  { KB_ACTION_GO_FORWARD, "6;KP_6;XF86Numeric6;<Alt>Right" },
  { KB_ACTION_TOP, "7;KP_7;XF86Numeric7;Home" },
  { KB_ACTION_PAGE_DOWN, "8;KP_8;XF86Numeric8;Page_Down;F4" },
  { KB_ACTION_BOTTOM, "9;KP_9;XF86Numeric9;End" },
  { KB_ACTION_BOOKMARKS, "0;KP_0;XF86Numeric0;<Control>b" },
  { KB_ACTION_POINTER_TOGGLE, "asterisk;KP_Multiply;XF86NumericStar" },
  { KB_ACTION_RELOAD, "numbersign;XF86NumericPound;F5;<Control>r" },
  { KB_ACTION_NEW_TAB, "<Control>t" },
  { KB_ACTION_CLOSE_TAB, "<Control>w" },
  { KB_ACTION_NEXT_TAB, "<Control>Tab" },
  { KB_ACTION_HISTORY, "<Control>h" },
  { KB_ACTION_ADD_BOOKMARK, "<Control>d" },
  { KB_ACTION_QUIT, "<Control>q" },
};

const char *
kb_action_to_name (KbAction action)
{
  if (action < 0 || action >= KB_N_ACTIONS)
    return NULL;
  return action_names[action];
}

KbAction
kb_action_from_name (const char *name)
{
  if (!name)
    return KB_ACTION_NONE;
  for (int i = 1; i < KB_N_ACTIONS; i++)
    if (g_ascii_strcasecmp (name, action_names[i]) == 0)
      return i;
  return KB_ACTION_NONE;
}

KbKeymap *
kb_keymap_new (void)
{
  KbKeymap *map = g_new0 (KbKeymap, 1);
  map->bindings = g_array_new (FALSE, FALSE, sizeof (Binding));
  return map;
}

KbKeymap *
kb_keymap_new_default (void)
{
  KbKeymap *map = kb_keymap_new ();
  for (gsize i = 0; i < G_N_ELEMENTS (default_bindings); i++)
    kb_keymap_set_binding (map, default_bindings[i].action, default_bindings[i].keys, NULL);
  return map;
}

void
kb_keymap_free (KbKeymap *map)
{
  if (!map)
    return;
  g_array_unref (map->bindings);
  g_free (map);
}

/* Accepts "<Control>x", "Ctrl+x", "ctrl-x" style modifiers. */
gboolean
kb_key_parse (const char *spec, KbKey *out)
{
  g_autofree char *s = g_strstrip (g_strdup (spec ? spec : ""));
  const char *p = s;
  guint mods = 0;

  if (!*p)
    return FALSE;

  for (;;) {
    if (*p == '<') {
      const char *end = strchr (p, '>');
      if (!end)
        return FALSE;
      g_autofree char *m = g_ascii_strdown (p + 1, end - p - 1);
      if (!strcmp (m, "control") || !strcmp (m, "ctrl") || !strcmp (m, "primary"))
        mods |= GDK_CONTROL_MASK;
      else if (!strcmp (m, "shift"))
        mods |= GDK_SHIFT_MASK;
      else if (!strcmp (m, "alt") || !strcmp (m, "mod1"))
        mods |= GDK_ALT_MASK;
      else
        return FALSE;
      p = end + 1;
      continue;
    }
    /* "Ctrl+X" form; a lone "+" or "-" is a key name of its own. */
    const char *sep = strpbrk (p, "+-");
    if (sep && sep != p && sep[1]) {
      g_autofree char *m = g_ascii_strdown (p, sep - p);
      guint bit = 0;
      if (!strcmp (m, "control") || !strcmp (m, "ctrl"))
        bit = GDK_CONTROL_MASK;
      else if (!strcmp (m, "shift"))
        bit = GDK_SHIFT_MASK;
      else if (!strcmp (m, "alt"))
        bit = GDK_ALT_MASK;
      if (bit) {
        mods |= bit;
        p = sep + 1;
        continue;
      }
    }
    break;
  }

  guint keyval = 0;
  /* A raw keysym value, for keys GDK has no name for. */
  if (g_ascii_strncasecmp (p, "0x", 2) == 0 && p[2]) {
    char *end = NULL;
    guint64 v = g_ascii_strtoull (p + 2, &end, 16);
    if (*end || v == 0 || v > 0x1fffffff)
      return FALSE;
    if (out) {
      out->keyval = (guint) v;
      out->mods = mods;
    }
    return TRUE;
  }
  keyval = gdk_keyval_from_name (p);
  /* GDK's name table lacks newer keysyms (XF86NumericStar, XF86KbdLcdMenu1,
   * ...) that phone keypads send; GDK keyvals are X keysyms, so xkbcommon
   * can name them. */
  if (keyval == GDK_KEY_VoidSymbol || keyval == 0)
    keyval = xkb_keysym_from_name (p, XKB_KEYSYM_NO_FLAGS);
  if (keyval == GDK_KEY_VoidSymbol || keyval == 0) {
    /* Allow "*" / "#" / "+" written literally. */
    keyval = 0;
    if (g_utf8_strlen (p, -1) == 1 && g_unichar_isgraph (g_utf8_get_char (p)))
      keyval = gdk_unicode_to_keyval (g_utf8_get_char (p));
    if (keyval == 0)
      return FALSE;
  }
  /* Letters are matched case-insensitively. */
  keyval = gdk_keyval_to_lower (keyval);
  if (out) {
    out->keyval = keyval;
    out->mods = mods;
  }
  return TRUE;
}

gboolean
kb_keymap_set_binding (KbKeymap   *map,
                       KbAction    action,
                       const char *keys,
                       GError    **error)
{
  g_auto (GStrv) parts = NULL;
  g_autoptr (GString) bad = NULL;

  g_return_val_if_fail (action > KB_ACTION_NONE && action < KB_N_ACTIONS, FALSE);

  for (guint i = 0; i < map->bindings->len;) {
    if (g_array_index (map->bindings, Binding, i).action == action)
      g_array_remove_index (map->bindings, i);
    else
      i++;
  }

  parts = g_strsplit (keys ? keys : "", ";", -1);
  for (int i = 0; parts[i]; i++) {
    Binding b = { .action = action };
    g_strstrip (parts[i]);
    if (!*parts[i])
      continue;
    if (!kb_key_parse (parts[i], &b.key)) {
      if (!bad)
        bad = g_string_new (NULL);
      g_string_append_printf (bad, "%s'%s'", bad->len ? ", " : "", parts[i]);
      continue;
    }
    /* A key belongs to one action: the newest binding wins. */
    for (guint j = 0; j < map->bindings->len;) {
      Binding *o = &g_array_index (map->bindings, Binding, j);
      if (o->key.keyval == b.key.keyval && o->key.mods == b.key.mods)
        g_array_remove_index (map->bindings, j);
      else
        j++;
    }
    g_array_append_val (map->bindings, b);
  }

  if (bad) {
    g_set_error (error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE,
                 "unknown key name(s) for %s: %s", kb_action_to_name (action), bad->str);
    return FALSE;
  }
  return TRUE;
}

gboolean
kb_keymap_load_keyfile (KbKeymap   *map,
                        GKeyFile   *kf,
                        const char *group,
                        GError    **error)
{
  g_auto (GStrv) keys = NULL;
  g_autoptr (GString) errs = NULL;

  if (!g_key_file_has_group (kf, group))
    return TRUE;
  keys = g_key_file_get_keys (kf, group, NULL, NULL);
  for (int i = 0; keys && keys[i]; i++) {
    g_autoptr (GError) e = NULL;
    KbAction a = kb_action_from_name (keys[i]);
    g_autofree char *v = g_key_file_get_string (kf, group, keys[i], NULL);

    if (a == KB_ACTION_NONE) {
      if (!errs)
        errs = g_string_new (NULL);
      g_string_append_printf (errs, "%sunknown action '%s'", errs->len ? "; " : "", keys[i]);
      continue;
    }
    if (!kb_keymap_set_binding (map, a, v, &e)) {
      if (!errs)
        errs = g_string_new (NULL);
      g_string_append_printf (errs, "%s%s", errs->len ? "; " : "", e->message);
    }
  }
  if (errs) {
    g_set_error_literal (error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE, errs->str);
    return FALSE;
  }
  return TRUE;
}

KbAction
kb_keymap_lookup (const KbKeymap *map, guint keyval, guint mods)
{
  guint kv = gdk_keyval_to_lower (keyval);
  guint m = mods & KB_MOD_MASK;

  /* Shift is often implied by the symbol itself ('*', '#', '+'), so retry
   * without it before giving up. */
  for (int pass = 0; pass < 2; pass++) {
    for (guint i = 0; i < map->bindings->len; i++) {
      const Binding *b = &g_array_index (map->bindings, Binding, i);
      if (b->key.keyval == kv && b->key.mods == m)
        return b->action;
    }
    if (!(m & GDK_SHIFT_MASK))
      break;
    m &= ~GDK_SHIFT_MASK;
  }
  return KB_ACTION_NONE;
}

char *
kb_keymap_label_for (const KbKeymap *map, KbAction action)
{
  for (guint i = 0; i < map->bindings->len; i++) {
    const Binding *b = &g_array_index (map->bindings, Binding, i);
    gunichar c;
    if (b->action != action || b->key.mods)
      continue;
    c = gdk_keyval_to_unicode (b->key.keyval);
    if (c && g_unichar_isprint (c)) {
      char buf[8] = { 0 };
      g_unichar_to_utf8 (c, buf);
      return g_strdup (buf);
    }
    return g_strdup (gdk_keyval_name (b->key.keyval));
  }
  return NULL;
}
