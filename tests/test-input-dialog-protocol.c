#include <glib.h>
#include <string.h>
#include "input_dialog_protocol.h"

static void parse(void)
{
  InputDialogRequest r;
  g_assert_true(input_dialog_parse_edit("edit 42 any password,sensitive 5\t題\\t名\tあ\\n\\\\😀", &r));
  g_assert_cmpuint(r.id, ==, 42);
  g_assert_cmpstr(r.title, ==, "題\t名");
  g_assert_cmpstr(r.text, ==, "あ\n\\😀");
  g_autofree char *escaped = input_dialog_escape(r.text);
  g_assert_cmpstr(escaped, ==, "あ\\n\\\\😀");
  input_dialog_request_clear(&r);
  g_assert_true(input_dialog_parse_edit("edit 2 any - 0\t題\t行\r末", &r));
  g_assert_cmpstr(r.text, ==, "行\r末");
  input_dialog_request_clear(&r);
  g_assert_false(input_dialog_parse_edit("edit 1 any - 0\tx\tbad\\q", &r));
  g_assert_false(input_dialog_parse_edit("edit 1 bogus - 0\tx\ty", &r));
  g_assert_false(input_dialog_parse_edit("edit 1 any unknown 0\tx\ty", &r));
  g_assert_false(input_dialog_parse_edit("edit -1 any - 0\tx\ty", &r));
  g_assert_false(input_dialog_parse_edit("edit 1 any - 0\tx\ty\tz", &r));
  g_assert_false(input_dialog_parse_edit("edit 1 any - 4294967296\tx\ty", &r));
  g_autofree char *long_line = g_malloc0(8200);
  memset(long_line, 'x', 8199);
  g_assert_false(input_dialog_parse_edit(long_line, &r));
}
static void filter(void)
{
  g_autofree char *a = input_dialog_filter("あ😀い", "any", 3);
  g_autofree char *b = input_dialog_filter("1あ2+3", "phone", 2);
  g_autofree char *c = input_dialog_filter("-1.2a", "decimal", 0);
  g_autofree char *d = input_dialog_filter("😀a", "any", 1);
  g_autofree char *e = input_dialog_filter("a09-1", "number", 0);
  g_assert_cmpstr(a, ==, "あ😀");
  g_assert_cmpuint(input_dialog_utf16_length(a), ==, 3);
  g_assert_cmpstr(b, ==, "12");
  g_assert_cmpstr(c, ==, "-1.2");
  g_assert_cmpstr(d, ==, "");
  g_assert_cmpstr(e, ==, "091");
}
static void state(void)
{
  InputDialogState s = {0};
  int one, two;
  g_assert_true(input_dialog_state_open(&s, &one, 7));
  g_assert_false(input_dialog_state_open(&s, &two, 8));
  g_assert_false(input_dialog_state_cancel(&s, &two, 7));
  g_assert_false(input_dialog_state_cancel(&s, &one, 8));
  g_assert_false(input_dialog_state_disconnect(&s, &two));
  g_assert_true(input_dialog_state_cancel(&s, &one, 7));
  g_assert_true(input_dialog_state_open(&s, &two, 8));
  g_assert_true(input_dialog_state_disconnect(&s, &two));
  g_assert_false(input_dialog_state_disconnect(&s, &two));
}
int main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/input-dialog/parse", parse);
  g_test_add_func("/input-dialog/filter", filter);
  g_test_add_func("/input-dialog/state", state);
  return g_test_run();
}
