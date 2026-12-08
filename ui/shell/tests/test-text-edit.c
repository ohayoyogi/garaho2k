#include "text_edit.h"
#include <string.h>

static void classes(void)
{
    ImTextEdit edit = {0};
    const char *text = "漢字かなカタカナabc123！？　";
    const char *expected[] = {"漢字かなカタカナabc123", "漢字かなカタカナ", "漢字かな", "漢字", ""};
    im_text_edit_init(&edit);
    im_text_edit_surrounding(&edit, text, strlen(text));
    for (guint i = 0; i < G_N_ELEMENTS(expected); i++) {
        g_assert_cmpuint(im_text_edit_delete(&edit, TRUE), >, 0);
        g_assert_cmpstr(edit.text->str, ==, expected[i]);
    }
    g_assert_cmpuint(im_text_edit_delete(&edit, TRUE), ==, 0);
    im_text_edit_clear(&edit);
}

static void boundaries(void)
{
    ImTextEdit edit = {0};
    im_text_edit_init(&edit);
    im_text_edit_insert(&edit, "私は", TRUE);
    im_text_edit_insert(&edit, "学生です", TRUE);
    /* A delayed echo from the first segment cannot erase the second. */
    im_text_edit_surrounding(&edit, "私は", strlen("私は"));
    g_assert_cmpstr(edit.text->str, ==, "私は学生です");
    im_text_edit_surrounding(&edit, "私は学生です", strlen("私は学生です"));
    g_assert_cmpuint(im_text_edit_delete(&edit, FALSE), ==, 3);
    g_assert_cmpuint(im_text_edit_delete(&edit, TRUE), ==, strlen("学生で"));
    g_assert_cmpstr(edit.text->str, ==, "私は");
    g_assert_cmpuint(im_text_edit_delete(&edit, TRUE), ==, strlen("私は"));
    im_text_edit_clear(&edit);
}

static void middle(void)
{
    ImTextEdit edit = {0};
    im_text_edit_init(&edit);
    im_text_edit_insert(&edit, "東京都", TRUE);
    im_text_edit_insert(&edit, "大阪府", TRUE);
    im_text_edit_surrounding(&edit, "東京都大阪府", strlen("東京都大"));
    g_assert_cmpuint(im_text_edit_delete(&edit, TRUE), ==, 3);
    g_assert_cmpstr(edit.text->str, ==, "東京都阪府");
    im_text_edit_insert(&edit, "abc12", FALSE);
    g_assert_cmpuint(im_text_edit_delete(&edit, TRUE), ==, 5);
    g_assert_cmpstr(edit.text->str, ==, "東京都阪府");
    g_assert_cmpuint(im_text_edit_delete(&edit, TRUE), ==, strlen("東京都"));
    g_assert_cmpstr(edit.text->str, ==, "阪府");
    /* External replacements discard stale ranges; cursor-only changes do not. */
    im_text_edit_surrounding(&edit, "別の文字", strlen("別の文字"));
    g_assert_cmpuint(edit.phrases->len, ==, 0);
    im_text_edit_surrounding(&edit, "別の文字", 2);
    g_assert_cmpuint(edit.cursor, ==, strlen("別の文字"));
    im_text_edit_clear(&edit);
}

static void focus(void)
{
    ImTextEdit edit = {0};
    im_text_edit_init(&edit);
    im_text_edit_insert(&edit, "私は", TRUE);
    im_text_edit_focus(&edit);
    im_text_edit_surrounding(&edit, "私は", strlen("私は"));
    g_assert_cmpuint(edit.phrases->len, ==, 1);
    im_text_edit_insert(&edit, "学生です", TRUE);
    /* A new empty input must not match the old pre-insertion echo. */
    im_text_edit_focus(&edit);
    im_text_edit_surrounding(&edit, "", 0);
    g_assert_cmpstr(edit.text->str, ==, "");
    g_assert_cmpuint(edit.phrases->len, ==, 0);
    im_text_edit_clear(&edit);
}

static void cyclic_echoes(void)
{
    ImTextEdit edit = {0};
    im_text_edit_init(&edit);
    im_text_edit_surrounding(&edit, "A", 1);
    im_text_edit_delete(&edit, FALSE);
    im_text_edit_insert(&edit, "A", TRUE);
    im_text_edit_surrounding(&edit, "A", 1);
    im_text_edit_surrounding(&edit, "", 0);
    g_assert_cmpstr(edit.text->str, ==, "A");
    g_assert_cmpuint(edit.phrases->len, ==, 1);
    im_text_edit_surrounding(&edit, "A", 1);
    g_assert_true(g_queue_is_empty(&edit.echoes));
    im_text_edit_clear(&edit);
}

static void delete_right_else_left(void)
{
    ImTextEdit edit = {0};
    gboolean after;
    im_text_edit_init(&edit);
    im_text_edit_surrounding(&edit, "あb字", strlen("あ"));
    g_assert_cmpuint(im_text_edit_delete_forward(&edit, &after), ==, 1);
    g_assert_true(after);
    g_assert_cmpstr(edit.text->str, ==, "あ字");
    g_assert_cmpuint(edit.cursor, ==, strlen("あ"));
    g_assert_cmpuint(im_text_edit_delete_forward(&edit, &after), ==, strlen("字"));
    g_assert_true(after);
    g_assert_cmpuint(im_text_edit_delete_forward(&edit, &after), ==, strlen("あ"));
    g_assert_false(after);
    g_assert_cmpuint(im_text_edit_delete_forward(&edit, &after), ==, 0);
    im_text_edit_clear(&edit);
}

static void hold(void)
{
    ImClearHold hold = {0};
    g_assert_false(im_clear_tick(&hold, 900));
    g_assert_cmpint(im_clear_release(&hold, 900), ==, 0);
    g_assert_true(im_clear_press(&hold, 1000));
    g_assert_false(im_clear_press(&hold, 1400));
    g_assert_false(im_clear_tick(&hold, 1699));
    g_assert_cmpint(im_clear_release(&hold, 1699), ==, 1);
    im_clear_press(&hold, 2000);
    g_assert_true(im_clear_tick(&hold, 2700));
    g_assert_false(im_clear_tick(&hold, 3049));
    g_assert_true(im_clear_tick(&hold, 3050));
    g_assert_cmpint(im_clear_release(&hold, 3060), ==, 0);
    im_clear_press(&hold, 4000);
    g_assert_cmpint(im_clear_release(&hold, 4700), ==, 2);
    im_clear_press(&hold, G_MAXUINT32 - 100);
    g_assert_true(im_clear_tick(&hold, 599));
    g_assert_cmpint(im_clear_release(&hold, 600), ==, 0);
    im_clear_press(&hold, 6000);
    g_assert_true(im_clear_tick(&hold, 9000));
    g_assert_false(im_clear_tick(&hold, 9001));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/text-edit/delete-right-else-left", delete_right_else_left);
    g_test_add_func("/text-edit/classes", classes);
    g_test_add_func("/text-edit/conversion-boundaries", boundaries);
    g_test_add_func("/text-edit/middle-and-external", middle);
    g_test_add_func("/text-edit/clear-timing", hold);
    g_test_add_func("/text-edit/focus", focus);
    g_test_add_func("/text-edit/cyclic-echoes", cyclic_echoes);
    return g_test_run();
}
