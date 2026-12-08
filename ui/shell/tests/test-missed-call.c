#include "missed_call.h"

static void decisions(void)
{
  g_assert_true(bsh_call_is_missed(TRUE, FALSE, FALSE));
  g_assert_false(bsh_call_is_missed(TRUE, TRUE, FALSE));
  g_assert_false(bsh_call_is_missed(FALSE, FALSE, FALSE));
  g_assert_false(bsh_call_is_missed(TRUE, FALSE, TRUE));
}

int main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/call/missed", decisions);
  return g_test_run();
}
