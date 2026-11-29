/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <glib.h>
#include <glib/gstdio.h>
#include "kb-site-ua.h"

static void
round_trip (void)
{
  g_autofree char *dir = g_dir_make_tmp ("kb-ua-XXXXXX", NULL);
  g_autofree char *path = g_build_filename (dir, "ua.tsv", NULL);
  KbStore *s = kb_store_new (path, 0);
  g_assert_cmpstr (kb_site_ua_string (s, "https://unknown.example/", "fallback"), ==, "fallback");
  kb_site_ua_set (s, "https://EXAMPLE.com:443/a", KB_UA_AU);
  kb_site_ua_set (s, "http://other.example/", KB_UA_DOCOMO);
  g_assert_true (kb_store_save (s, NULL));
  kb_store_free (s);
  s = kb_store_new (path, 0);
  g_assert_true (kb_store_load (s, NULL));
  g_assert_cmpint (kb_site_ua_get (s, "http://example.COM:80/"), ==, KB_UA_AU);
  g_assert_true (g_str_has_prefix (kb_site_ua_string (s, "https://example.com/", "fallback"), "KDDI-KC3Z"));
  g_assert_cmpint (kb_site_ua_get (s, "https://other.example/"), ==, KB_UA_DOCOMO);
  kb_site_ua_set (s, "https://example.com/", KB_UA_DEFAULT);
  g_assert_true (kb_store_save (s, NULL));
  kb_store_free (s);
  s = kb_store_new (path, 0);
  g_assert_true (kb_store_load (s, NULL));
  g_assert_cmpstr (kb_site_ua_string (s, "https://example.com/", "fallback"), ==, "fallback");
  g_assert_cmpint (kb_site_ua_get (s, "https://other.example/"), ==, KB_UA_DOCOMO);
  kb_site_ua_set (s, "https://other.example/", KB_UA_SOFTBANK);
  g_assert_true (g_str_has_prefix (kb_site_ua_string (s, "http://other.example/", "fallback"), "SoftBank/"));
  g_assert_null (kb_site_ua_host ("file:///tmp/page"));
  kb_store_free (s);
  g_remove (path);
  g_rmdir (dir);
}
int main (int argc, char **argv) { g_test_init (&argc, &argv, NULL); g_test_add_func ("/site-ua/round-trip", round_trip); return g_test_run (); }
