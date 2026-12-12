/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Runs data/nav.js in JavaScriptCore, with a DOM stub for Flash replacement. */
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

static JSCValue *
evaluate (JSCContext *ctx, const char *source, const char *name)
{
  JSCValue *value = jsc_context_evaluate_with_source_uri (ctx, source, -1, name, 1);
  JSCException *ex = jsc_context_get_exception (ctx);
  if (ex)
    g_error ("%s: %s", name, jsc_exception_report (ex));
  return value;
}

static void
test_cases (const char *cases_path, const char *entry)
{
  g_autoptr (JSCContext) ctx = jsc_context_new ();
  g_autofree char *nav = load (NAV_JS);
  g_autofree char *cases = load (cases_path);

  if (entry) {
    g_autoptr (JSCValue) fixture = evaluate (ctx, cases, cases_path);
  }
  g_autoptr (JSCValue) script = evaluate (ctx, nav, NAV_JS);
  g_autoptr (JSCValue) res = evaluate (ctx, entry ? entry : cases, cases_path);
  g_autofree char *out = jsc_value_to_string (res);
  if (g_strcmp0 (out, "ok") != 0)
    g_test_message ("%s", out);
  g_assert_cmpstr (out, ==, "ok");
}

static void
test_linkorder (void)
{
  test_cases (CASES_JS, NULL);
}

static void
test_flash (void)
{
  test_cases (FLASH_CASES_JS, "testFlash()");
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/linkorder/cases", test_linkorder);
  g_test_add_func ("/flash/detection", test_flash);
  return g_test_run ();
}
