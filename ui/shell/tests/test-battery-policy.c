#include <glib.h>
#include "battery_policy.h"
#define SECOND G_USEC_PER_SEC
static void warnings(void)
{
  BshBatteryPolicy s = {0};
  g_assert_cmpuint(bsh_battery_policy_sample(&s, -1, FALSE, TRUE, 2, 0), ==, 0);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 15, FALSE, TRUE, 2, 0), ==, BSH_BATTERY_WARN15);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 16, FALSE, TRUE, 2, SECOND), ==, 0);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 15, FALSE, TRUE, 2, 2*SECOND), ==, 0);
  bsh_battery_policy_sample(&s, 18, FALSE, TRUE, 2, 3*SECOND);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 15, FALSE, TRUE, 2, 4*SECOND), ==, BSH_BATTERY_WARN15);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 5, FALSE, TRUE, 2, 5*SECOND), ==, BSH_BATTERY_WARN5);
  bsh_battery_policy_sample(&s, 6, FALSE, TRUE, 2, 6*SECOND);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 5, FALSE, TRUE, 2, 7*SECOND), ==, 0);
  bsh_battery_policy_sample(&s, 8, FALSE, TRUE, 2, 8*SECOND);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 5, FALSE, TRUE, 2, 9*SECOND), ==, BSH_BATTERY_WARN5);
  bsh_battery_policy_sample(&s, 5, TRUE, TRUE, 2, 10*SECOND);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 5, FALSE, TRUE, 2, 11*SECOND), ==, BSH_BATTERY_WARN15 | BSH_BATTERY_WARN5);
}
static void critical(void)
{
  BshBatteryPolicy s = {0};
  bsh_battery_policy_sample(&s, 2, FALSE, TRUE, 2, 0);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 2, FALSE, TRUE, 2, 29*SECOND), ==, 0);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 2, FALSE, TRUE, 2, 30*SECOND), ==, BSH_BATTERY_START);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 2, TRUE, TRUE, 2, 31*SECOND), ==, BSH_BATTERY_CANCEL);
  bsh_battery_policy_sample(&s, 2, FALSE, TRUE, 2, 32*SECOND);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 2, FALSE, TRUE, 2, 62*SECOND), ==, BSH_BATTERY_START);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, -1, FALSE, TRUE, 2, 63*SECOND), ==, BSH_BATTERY_CANCEL);
  bsh_battery_policy_sample(&s, 2, FALSE, FALSE, 2, 64*SECOND);
  g_assert_cmpuint(bsh_battery_policy_sample(&s, 2, FALSE, FALSE, 2, 100*SECOND), ==, 0);
}
int main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/battery/warnings", warnings);
  g_test_add_func("/battery/critical", critical);
  return g_test_run();
}
