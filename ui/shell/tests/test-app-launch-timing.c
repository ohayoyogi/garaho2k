#include <glib.h>
#include "app_launch_timing.h"

static void timing(void)
{
    const gint64 start = G_USEC_PER_SEC;
    g_assert_false(bsh_app_launch_should_fail(start + 5 * G_USEC_PER_SEC, start, 0));
    g_assert_false(bsh_app_launch_should_fail(start + 30 * G_USEC_PER_SEC - 1, start, 0));
    g_assert_true(bsh_app_launch_should_fail(start + 30 * G_USEC_PER_SEC, start, 0));
    g_assert_false(bsh_app_launch_should_fail(start + 200000 - 1, start, start));
    g_assert_true(bsh_app_launch_should_fail(start + 200000, start, start));
}
int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/app-launch/timing", timing);
    return g_test_run();
}
