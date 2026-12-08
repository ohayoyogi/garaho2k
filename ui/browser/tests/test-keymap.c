/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for key name parsing and keymap files. */
#include <gdk/gdk.h>
#include "kb-keymap.h"
#include "kb-config.h"
#include <string.h>

static void
test_parse (void)
{
  KbKey k;
  g_assert_true (kb_key_parse ("F1", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_F1);
  g_assert_cmpuint (k.mods, ==, 0);
  g_assert_true (kb_key_parse ("asterisk", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_asterisk);
  g_assert_true (kb_key_parse ("*", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_asterisk);
  g_assert_true (kb_key_parse ("#", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_numbersign);
  g_assert_true (kb_key_parse ("5", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_5);
  g_assert_true (kb_key_parse ("<Control>L", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_l);
  g_assert_cmpuint (k.mods, ==, GDK_CONTROL_MASK);
  g_assert_true (kb_key_parse ("Ctrl+Shift+t", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_t);
  g_assert_cmpuint (k.mods, ==, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
  g_assert_true (kb_key_parse ("-", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_minus);
  g_assert_true (kb_key_parse ("  Return ", &k));
  g_assert_cmpuint (k.keyval, ==, GDK_KEY_Return);
  g_assert_true (kb_key_parse ("0x100812b8", &k));
  g_assert_cmpuint (k.keyval, ==, 0x100812b8);
  g_assert_false (kb_key_parse ("0xzz", &k));
  /* names GDK does not know */
  g_assert_true (kb_key_parse ("XF86NumericStar", &k));
  g_assert_cmpuint (k.keyval, ==, 0x1008120a);
  g_assert_true (kb_key_parse ("XF86KbdLcdMenu2", &k));
  g_assert_cmpuint (k.keyval, ==, 0x100812b9);
  g_assert_false (kb_key_parse ("NoSuchKeyName", &k));
  g_assert_false (kb_key_parse ("", &k));
  g_assert_false (kb_key_parse ("<Hyper>x", &k));
}

static void
test_defaults (void)
{
  KbKeymap *m = kb_keymap_new_default ();
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_F1, 0), ==, KB_ACTION_SOFT_LEFT);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_F2, 0), ==, KB_ACTION_SOFT_RIGHT);
  g_assert_cmpint (kb_keymap_lookup (m, 0x100812b8, 0), ==, KB_ACTION_SOFT_LEFT);
  g_assert_cmpint (kb_keymap_lookup (m, 0x100812b9, 0), ==, KB_ACTION_SOFT_RIGHT);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_F3, 0), ==, KB_ACTION_PAGE_UP);
  g_assert_cmpint (kb_keymap_lookup (m, 0x1008120a, 0), ==, KB_ACTION_POINTER_TOGGLE);
  g_assert_cmpint (kb_keymap_lookup (m, 0x1008120b, 0), ==, KB_ACTION_RELOAD);
  g_assert_cmpint (kb_keymap_lookup (m, 0x10081205, 0), ==, KB_ACTION_ADDRESS);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_F4, 0), ==, KB_ACTION_PAGE_DOWN);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_BackSpace, 0), ==, KB_ACTION_BACK);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_Return, 0), ==, KB_ACTION_SELECT);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_5, 0), ==, KB_ACTION_ADDRESS);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_2, 0), ==, KB_ACTION_PAGE_UP);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_8, 0), ==, KB_ACTION_PAGE_DOWN);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_0, 0), ==, KB_ACTION_BOOKMARKS);
  /* '*' and '#' often arrive with Shift held */
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_asterisk, GDK_SHIFT_MASK), ==, KB_ACTION_POINTER_TOGGLE);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_numbersign, GDK_SHIFT_MASK), ==, KB_ACTION_RELOAD);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_L, GDK_CONTROL_MASK), ==, KB_ACTION_ADDRESS);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_l, 0), ==, KB_ACTION_NONE);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_5, GDK_CONTROL_MASK), ==, KB_ACTION_NONE);
  {
    g_autofree char *l = kb_keymap_label_for (m, KB_ACTION_ADDRESS);
    g_assert_cmpstr (l, ==, "5");
    g_autofree char *s = kb_keymap_label_for (m, KB_ACTION_POINTER_TOGGLE);
    g_assert_cmpstr (s, ==, "*");
  }
  kb_keymap_free (m);
}

static void
test_names (void)
{
  for (int a = 1; a < KB_N_ACTIONS; a++)
    g_assert_cmpint (kb_action_from_name (kb_action_to_name (a)), ==, a);
  g_assert_cmpint (kb_action_from_name ("Page-Down"), ==, KB_ACTION_PAGE_DOWN);
  g_assert_cmpint (kb_action_from_name ("bogus"), ==, KB_ACTION_NONE);
}

static void
test_keyfile (void)
{
  KbKeymap *m = kb_keymap_new_default ();
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_autoptr (GError) e = NULL;
  const char *data =
    "[keys]\n"
    "soft-left=F3\n"
    "zoom-in=3;KP_Add\n"
    "reload=\n"
    "page-down=5\n"         /* steals 5 from address */
    "address=asterisk; Bogus\n"
    "frobnicate=x\n";

  g_assert_true (g_key_file_load_from_data (kf, data, -1, G_KEY_FILE_NONE, NULL));
  g_assert_false (kb_keymap_load_keyfile (m, kf, "keys", &e));
  g_assert_nonnull (e);
  g_assert_nonnull (strstr (e->message, "Bogus"));
  g_assert_nonnull (strstr (e->message, "frobnicate"));

  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_F3, 0), ==, KB_ACTION_SOFT_LEFT);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_F1, 0), ==, KB_ACTION_NONE);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_KP_Add, 0), ==, KB_ACTION_ZOOM_IN);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_numbersign, 0), ==, KB_ACTION_NONE);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_5, 0), ==, KB_ACTION_PAGE_DOWN);
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_asterisk, 0), ==, KB_ACTION_ADDRESS);
  /* untouched defaults stay */
  g_assert_cmpint (kb_keymap_lookup (m, GDK_KEY_Down, 0), ==, KB_ACTION_DOWN);
  kb_keymap_free (m);
}

static void
test_config (void)
{
  KbConfig *c = kb_config_new_default ();
  g_autoptr (GKeyFile) kf = g_key_file_new ();
  g_autoptr (GString) w = g_string_new (NULL);
  const char *data =
    "[general]\nviewport-width=360\nload-images=false\nmax-tabs=0\nscroll-step=5\n"
    "[rendering]\nsoftware-rendering=true\nweb-process-memory-limit=abc\n"
    "[keys]\nback=Escape\n";

  g_assert_true (g_key_file_load_from_data (kf, data, -1, G_KEY_FILE_NONE, NULL));
  kb_config_merge_keyfile (c, kf, w);
  g_assert_cmpuint (c->viewport_width, ==, 360);
  g_assert_false (c->load_images);
  g_assert_cmpuint (c->max_tabs, ==, 1);
  g_assert_cmpfloat (c->scroll_step, ==, 0.6);      /* out of range: kept */
  g_assert_true (c->software_rendering);
  g_assert_cmpuint (c->web_memory_limit, ==, 300);  /* bad value: kept */
  g_assert_nonnull (strstr (w->str, "scroll-step"));
  g_assert_nonnull (strstr (w->str, "web-process-memory-limit"));
  g_assert_cmpint (kb_keymap_lookup (c->keymap, GDK_KEY_Escape, 0), ==, KB_ACTION_BACK);
  kb_config_free (c);
}

static void
test_input_to_url (void)
{
  const char *s = "https://s.example/?q=%s&x=1";
  struct { const char *in, *out; } cases[] = {
    { "example.org", "https://example.org" },
    { "example.org/a b", "https://s.example/?q=example.org%2Fa%20b&x=1" },
    { "http://foo", "http://foo" },
    { "keypad:start", "keypad:start" },
    { "localhost:8080/x", "http://localhost:8080/x" },
    { "携帯 電話", "https://s.example/?q=%E6%90%BA%E5%B8%AF%20%E9%9B%BB%E8%A9%B1&x=1" },
    { "hello", "https://s.example/?q=hello&x=1" },
    { "a.", "https://s.example/?q=a.&x=1" },
    { "  ja.wikipedia.org  ", "https://ja.wikipedia.org" },
    { "mailto:x", "https://s.example/?q=mailto%3Ax&x=1" },
  };
  for (gsize i = 0; i < G_N_ELEMENTS (cases); i++) {
    g_autofree char *u = kb_input_to_url (cases[i].in, s);
    g_assert_cmpstr (u, ==, cases[i].out);
  }
  g_assert_null (kb_input_to_url ("   ", s));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/keymap/parse", test_parse);
  g_test_add_func ("/keymap/defaults", test_defaults);
  g_test_add_func ("/keymap/names", test_names);
  g_test_add_func ("/keymap/keyfile", test_keyfile);
  g_test_add_func ("/config/merge", test_config);
  g_test_add_func ("/config/input-to-url", test_input_to_url);
  return g_test_run ();
}
