/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for the bookmark/history files. */
#include <glib/gstdio.h>
#include "kb-store.h"

static void
test_roundtrip (void)
{
  g_autofree char *dir = g_dir_make_tmp ("kbstore-XXXXXX", NULL);
  g_autofree char *path = g_build_filename (dir, "sub", "h.tsv", NULL);
  KbStore *s = kb_store_new (path, 3);

  g_assert_true (kb_store_load (s, NULL)); /* missing file is fine */
  g_assert_cmpuint (kb_store_length (s), ==, 0);
  kb_store_add (s, "https://a/", "A\ttab", 1, TRUE);
  kb_store_add (s, "https://b/", "B\nline", 2, TRUE);
  kb_store_add (s, "https://c/", "C", 3, TRUE);
  kb_store_add (s, "https://a/", "A2", 4, TRUE);  /* moves to top */
  kb_store_add (s, "https://d/", "D", 5, TRUE);   /* drops the oldest (b) */
  g_assert_cmpuint (kb_store_length (s), ==, 3);
  g_assert_cmpstr (kb_store_get (s, 0)->url, ==, "https://d/");
  g_assert_cmpstr (kb_store_get (s, 1)->title, ==, "A2");
  g_assert_cmpint (kb_store_find (s, "https://b/"), ==, -1);
  g_assert_true (kb_store_save (s, NULL));
  kb_store_free (s);

  s = kb_store_new (path, 0);
  g_assert_true (kb_store_load (s, NULL));
  g_assert_cmpuint (kb_store_length (s), ==, 3);
  g_assert_cmpstr (kb_store_get (s, 0)->url, ==, "https://d/");
  g_assert_cmpstr (kb_store_get (s, 2)->url, ==, "https://c/");
  g_assert_cmpint (kb_store_get (s, 1)->time, ==, 4);
  kb_store_remove (s, 0);
  g_assert_cmpstr (kb_store_get (s, 0)->url, ==, "https://a/");
  kb_store_free (s);

  g_remove (path);
  {
    g_autofree char *sub = g_path_get_dirname (path);
    g_rmdir (sub);
  }
  g_rmdir (dir);
}

static void
test_sanitize_and_search (void)
{
  KbStore *s = kb_store_new ("/nonexistent/never-saved", 0);
  GArray *r;

  kb_store_add (s, "https://ja.wikipedia.org/wiki/X", "ウィキペディア 携帯", 1, FALSE);
  kb_store_add (s, "https://news.example/", "News\tToday", 2, FALSE);
  kb_store_add (s, "https://news.example/", "dup", 3, FALSE);  /* not unique */
  g_assert_cmpuint (kb_store_length (s), ==, 3);
  g_assert_cmpstr (kb_store_get (s, 1)->title, ==, "News Today");

  r = kb_store_search (s, "NEWS", 0);
  g_assert_cmpuint (r->len, ==, 2);
  g_array_unref (r);
  r = kb_store_search (s, "wiki 携帯", 0);
  g_assert_cmpuint (r->len, ==, 1);
  g_assert_cmpuint (g_array_index (r, guint, 0), ==, 2);
  g_array_unref (r);
  r = kb_store_search (s, "", 2);
  g_assert_cmpuint (r->len, ==, 2);
  g_array_unref (r);
  kb_store_free (s);
}

static void
test_parse_garbage (void)
{
  g_autofree char *dir = g_dir_make_tmp ("kbstore-XXXXXX", NULL);
  g_autofree char *path = g_build_filename (dir, "b.tsv", NULL);
  KbStore *s;

  g_assert_true (g_file_set_contents (path,
    "# comment\n\n5\thttps://x/\tX\nbroken line\n7\t\tno url\n9\thttps://y/\n", -1, NULL));
  s = kb_store_new (path, 0);
  g_assert_true (kb_store_load (s, NULL));
  g_assert_cmpuint (kb_store_length (s), ==, 2);
  g_assert_cmpstr (kb_store_get (s, 0)->url, ==, "https://y/");
  g_assert_cmpstr (kb_store_get (s, 0)->title, ==, "");
  kb_store_free (s);
  g_remove (path);
  g_rmdir (dir);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/store/roundtrip", test_roundtrip);
  g_test_add_func ("/store/sanitize-search", test_sanitize_and_search);
  g_test_add_func ("/store/garbage", test_parse_garbage);
  return g_test_run ();
}
