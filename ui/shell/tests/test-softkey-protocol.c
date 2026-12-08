/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "softkey_protocol.h"
#include <string.h>
static void parsing(void)
{
    struct softkey_client c = {0}; guint64 serial = 0;
    g_assert_cmpint(softkey_parse(&c, "labels a\tb\tc\td", &serial), ==, SOFTKEY_BAD);
    g_assert_cmpint(softkey_parse(&c, "hello 2 app", &serial), ==, SOFTKEY_BAD);
    g_assert_cmpint(softkey_parse(&c, "hello 1 app name", &serial), ==, SOFTKEY_BAD);
    g_autofree char *long_line = g_strnfill(SOFTKEY_LINE_LIMIT + 1, 'x');
    g_assert_cmpint(softkey_parse(&c, long_line, &serial), ==, SOFTKEY_BAD);
    g_assert_cmpint(softkey_parse(&c, "hello 1 app", &serial), ==, SOFTKEY_OK);
    g_assert_cmpint(softkey_parse(&c, "title 題名", &serial), ==, SOFTKEY_OK);
    g_assert_cmpint(softkey_parse(&c, "labels 左\\t上\t右\t\t下\\\\", &serial), ==, SOFTKEY_OK);
    g_assert_cmpstr(c.labels[0], ==, "左\t上"); g_assert_cmpstr(c.labels[3], ==, "下\\");
    g_assert_cmpint(softkey_parse(&c, "labels 変更\t\\z\t\t", &serial), ==, SOFTKEY_BAD);
    g_assert_cmpstr(c.labels[0], ==, "左\t上");
    g_assert_cmpint(softkey_parse(&c, "labels a\tb\tc", &serial), ==, SOFTKEY_BAD);
    g_assert_cmpint(softkey_parse(&c, "labels \xff\t\t\t", &serial), ==, SOFTKEY_BAD);
    g_assert_cmpint(softkey_parse(&c, "clear", &serial), ==, SOFTKEY_OK);
    g_assert_null(c.labels[0]);
    g_assert_cmpint(softkey_parse(&c, "bye", &serial), ==, SOFTKEY_BYE);
    softkey_client_clear(&c);
}
static void selecting(void)
{
    struct softkey_client a = {0}, b = {0}, other = {0}; guint64 serial = 0;
    softkey_parse(&a, "hello 1 app", &serial); softkey_parse(&a, "title 一", &serial);
    softkey_parse(&b, "hello 1 app", &serial); softkey_parse(&b, "title 二", &serial);
    softkey_parse(&other, "hello 1 other", &serial);
    GList *clients = NULL; clients = g_list_append(clients, &a); clients = g_list_append(clients, &b); clients = g_list_append(clients, &other);
    g_assert_true(softkey_select(clients, "app", "一") == &a);
    g_assert_true(softkey_select(clients, "app", "不明") == &b);
    softkey_parse(&a, "labels a\tb\tc\td", &serial);
    g_assert_true(softkey_select(clients, "app", NULL) == &a);
    g_assert_true(softkey_select(clients, "app", "二") == &b);
    g_assert_null(softkey_select(clients, "missing", NULL));
    g_assert_null(softkey_select(clients, NULL, NULL));
    clients = g_list_remove(clients, &a);
    g_assert_true(softkey_select(clients, "app", "一") == &b);
    g_list_free(clients); softkey_client_clear(&a); softkey_client_clear(&b); softkey_client_clear(&other);
}
int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/softkeys/parsing", parsing);
    g_test_add_func("/softkeys/selection", selecting);
    return g_test_run();
}
