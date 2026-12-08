#include <glib.h>
#include "im_cycle.h"

static void test_cycle(void)
{
	const char *kana = "あいうえおぁぃぅぇぉ\nother";
	const char *p = g_utf8_offset_to_pointer(kana, 2);
	p = im_cycle_previous(kana, p);
	g_assert_cmpuint(g_utf8_get_char(p), ==, g_utf8_get_char("い"));
	p = im_cycle_previous(kana, p);
	g_assert_true(p == kana);
	p = im_cycle_previous(kana, p);
	g_assert_cmpuint(g_utf8_get_char(p), ==, g_utf8_get_char("ぉ"));
	g_assert_cmpint(*g_utf8_next_char(p), ==, '\n');

	const char *latin = "ABC2";
	p = im_cycle_previous(latin, latin);
	g_assert_cmpint(*p, ==, '2');
	p = im_cycle_previous(latin, p);
	g_assert_cmpint(*p, ==, 'C');
	g_assert_cmpint(*g_utf8_next_char(p), ==, '2');
	const char *single = "x";
	g_assert_true(im_cycle_previous(single, single) == single);
}

static void test_paging(void)
{
	g_assert_cmpuint(im_page_move(0, 0, 3, TRUE), ==, 0);
	g_assert_cmpuint(im_page_move(2, 7, 3, TRUE), ==, 3);
	g_assert_cmpuint(im_page_move(5, 7, 3, TRUE), ==, 6);
	g_assert_cmpuint(im_page_move(6, 7, 3, TRUE), ==, 0);
	g_assert_cmpuint(im_page_move(0, 7, 3, FALSE), ==, 6);
}

int main(int argc, char **argv)
{
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/ime/cycle-back", test_cycle);
	g_test_add_func("/ime/paging", test_paging);
	return g_test_run();
}
