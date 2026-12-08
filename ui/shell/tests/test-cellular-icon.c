#include <glib.h>
#include "cellular_icon.h"
static void mapping(void)
{
 g_assert_cmpstr(bsh_cellular_icon(TRUE, 100, TRUE, TRUE, "lte"), ==, "airplane-mode-symbolic");
 g_assert_null(bsh_cellular_icon(FALSE, -1, FALSE, FALSE, NULL));
 g_assert_cmpstr(bsh_cellular_icon(FALSE, -1, TRUE, TRUE, "lte"), ==, "network-cellular-offline-symbolic");
 const int signals[] = {0, 1, 24, 25, 49, 50, 74, 75, 100};
 const int levels[] = {0, 1, 1, 2, 2, 3, 3, 4, 4};
 const char *techs[] = {"lte", "umts", "hsdpa", "hsupa", "hspa+", "gsm", "gprs", "edge", "unknown", NULL};
 const char *suffix[] = {"4g", "3g", "3g", "3g", "3g", "2g", "2g", "2g", "data", "data"};
 for (guint i = 0; i < G_N_ELEMENTS(signals); i++) {
  for (guint j = 0; j < G_N_ELEMENTS(techs); j++) {
   g_autofree char *expected = g_strdup_printf("bananui-cellular-%d-%s-symbolic", levels[i], suffix[j]);
   g_assert_cmpstr(bsh_cellular_icon(FALSE, signals[i], TRUE, TRUE, techs[j]), ==, expected);
  }
  g_autofree char *off = g_strdup_printf("bananui-cellular-%d-none-symbolic", levels[i]);
  g_assert_cmpstr(bsh_cellular_icon(FALSE, signals[i], TRUE, FALSE, "lte"), ==, off);
 }
}
int main(int argc, char **argv) { g_test_init(&argc, &argv, NULL); g_test_add_func("/cellular/icon", mapping); return g_test_run(); }
