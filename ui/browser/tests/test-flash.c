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
test_http_url (void)
{
  g_assert_true (kb_flash_is_http_url ("http://example.test/clip.swf"));
  g_assert_true (kb_flash_is_http_url ("HTTPS://example.test/clip.swf?x=a%20b"));
  g_assert_false (kb_flash_is_http_url ("https:///clip.swf"));
  g_assert_false (kb_flash_is_http_url ("//example.test/clip.swf"));
  g_assert_false (kb_flash_is_http_url ("https://example.test/clip name.swf"));
  g_assert_false (kb_flash_is_http_url ("https://example.test/clip%ZZ.swf"));
  g_assert_false (kb_flash_is_http_url ("file:///clip.swf"));
  g_assert_false (kb_flash_is_http_url ("javascript:clip.swf"));
  g_assert_false (kb_flash_is_http_url ("data:application/x-shockwave-flash,clip.swf"));
  g_assert_false (kb_flash_is_http_url (NULL));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/flash/response", test_response);
  g_test_add_func ("/flash/http-url", test_http_url);
  return g_test_run ();
}
