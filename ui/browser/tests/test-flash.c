/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "kb-flash.h"

static void
test_response (void)
{
  const char *swf = "https://example.test/clip.SwF?key=value#chapter";
  const char *no_swf = "https://example.test/preview?name=clip.swf";

  g_assert_true (kb_flash_is_response (no_swf, "application/x-shockwave-flash", TRUE));
  g_assert_true (kb_flash_is_response (no_swf, "Application/FutureSplash", FALSE));
  g_assert_true (kb_flash_is_response (swf, "application/octet-stream", TRUE));
  g_assert_true (kb_flash_is_response (swf, "application/unknown", FALSE));
  g_assert_true (kb_flash_is_response (swf, NULL, FALSE));
  g_assert_false (kb_flash_is_response (swf, "text/html", TRUE));
  g_assert_false (kb_flash_is_response (no_swf, "application/octet-stream", FALSE));
  g_assert_false (kb_flash_is_response ("https://clip.swf/", NULL, FALSE));
  g_assert_false (kb_flash_is_response ("https://example.test/clip.swf/", NULL, FALSE));
  g_assert_false (kb_flash_is_response ("https://example.test/preview#clip.swf", NULL, FALSE));
}

static void
assert_query (const char *uri, const char *expected)
{
  g_autofree char *query = kb_flash_dup_query (uri);
  g_assert_cmpstr (query, ==, expected);
}

static void
test_query (void)
{
  assert_query (NULL, NULL);
  assert_query ("", NULL);
  assert_query ("https://example.test/clip.swf", NULL);
  assert_query ("https://example.test/clip.swf?", NULL);
  assert_query ("https://example.test/clip.swf?#chapter", NULL);
  assert_query ("https://example.test/clip.swf#chapter?ignored=1", NULL);
  assert_query ("https://example.test/clip.swf?a=1&b=%82%a0+%23#chapter", "a=1&b=%82%a0+%23");
  assert_query ("https://example.test/clip.swf?part=one?two&empty=", "part=one?two&empty=");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/flash/response", test_response);
  g_test_add_func ("/flash/query", test_query);
  return g_test_run ();
}
