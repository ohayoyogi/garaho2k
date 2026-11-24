/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Runs the pure link-order logic of data/nav.js in JavaScriptCore (no DOM)
 * against the cases in tests/linkorder-cases.js. */
#include <jsc/jsc.h>

static char *
load (const char *path)
{
  char *s = NULL;
  g_autoptr (GError) e = NULL;
  if (!g_file_get_contents (path, &s, NULL, &e))
    g_error ("%s", e->message);
  return s;
}

static void
test_cases (void)
{
  g_autoptr (JSCContext) ctx = jsc_context_new ();
  g_autofree char *nav = load (NAV_JS);
  g_autofree char *cases = load (CASES_JS);
  g_autoptr (JSCValue) r1 = NULL;
  g_autoptr (JSCValue) res = NULL;
  g_autoptr (JSCException) ex = NULL;
  g_autofree char *out = NULL;

  r1 = jsc_context_evaluate_with_source_uri (ctx, nav, -1, NAV_JS, 1);
  ex = jsc_context_get_exception (ctx);
  if (ex)
    g_error ("nav.js: %s", jsc_exception_report (ex));
  /* "var KbNav" is a global of the script */
  res = jsc_context_evaluate_with_source_uri (ctx, cases, -1, CASES_JS, 1);
  g_clear_object (&ex);
  ex = jsc_context_get_exception (ctx);
  if (ex)
    g_error ("cases: %s", jsc_exception_report (ex));
  out = jsc_value_to_string (res);
  if (g_strcmp0 (out, "ok") != 0)
    g_test_message ("%s", out);
  g_assert_cmpstr (out, ==, "ok");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/linkorder/cases", test_cases);
  return g_test_run ();
}
