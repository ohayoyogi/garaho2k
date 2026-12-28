#include "../src/shortcuts.h"
#include <gio/gdesktopappinfo.h>
#include <glib/gstdio.h>

static const Shortcut *rows[SHORTCUT_COUNT];
static int count;

static void profile(void)
{
    const char *model = g_getenv("TEST_MODEL");
    const char *expected = "user1 user2 user3 side";
    if (g_str_equal(model, "kyf31"))
        expected = "user1 user1-long user2 user2-long user3 user3-long side mail mail-long browser browser-long";
    if (g_str_equal(model, "kyf39"))
        expected = "side mail mail-long browser browser-long";
    if (g_str_equal(model, "kyf31")) {
        const char *labels[] = {"F1", "F1 長押し", "F2", "F2 長押し", "F3", "F3 長押し",
            "側面キー", "メール（待受）", "メール長押し（待受）", "ブラウザ（待受）", "ブラウザ長押し（待受）"};
        g_assert_cmpint(count, ==, SHORTCUT_COUNT);
        for (int i = 0; i < count; i++) g_assert_cmpstr(rows[i]->label, ==, labels[i]);
    }
    g_auto(GStrv) names = g_strsplit(expected, " ", -1);
    g_assert_cmpint(count, ==, (int)g_strv_length(names));
    g_autoptr(GKeyFile) file = g_key_file_new();
    for (int i = 0; i < count; i++) {
        g_assert_cmpstr(rows[i]->name, ==, names[i]);
        gboolean standby = g_str_has_prefix(names[i], "mail") || g_str_has_prefix(names[i], "browser");
        g_assert_cmpint(rows[i]->standby, ==, standby);
        g_autofree char *value = shortcut_read(file, rows[i]);
        g_assert_cmpstr(value, ==, g_str_equal(names[i], "user1") ? "home" : "none");
    }
}

static void aliases(void)
{
    g_autofree char *dir = g_dir_make_tmp("settings-shortcuts-XXXXXX", NULL);
    g_assert_nonnull(dir);
    g_autofree char *path = g_build_filename(dir, "shell.ini", NULL);
    g_autofree char *lock = g_strconcat(path, ".lock", NULL);
    for (int i = 0; i < count; i++) {
        const Shortcut *slot = rows[i];
        g_autoptr(GKeyFile) file = g_key_file_new();
        if (g_str_has_prefix(slot->name, "user")) {
            g_autofree char *alias = g_strconcat("f", slot->name + 4, NULL);
            g_assert_cmpstr(slot->alias, ==, alias);
            g_key_file_set_string(file, "keys", alias, "home");
            g_autofree char *a = shortcut_read(file, slot);
            g_assert_cmpstr(a, ==, "home");
            g_key_file_set_string(file, "shortcuts", alias, "record");
            g_autofree char *b = shortcut_read(file, slot);
            g_assert_cmpstr(b, ==, "record");
        }
        g_key_file_set_string(file, "keys", slot->name, "manner");
        g_autofree char *c = shortcut_read(file, slot);
        g_assert_cmpstr(c, ==, "manner");
        g_key_file_set_string(file, "shortcuts", slot->name, " switcher ");
        g_autofree char *d = shortcut_read(file, slot);
        g_assert_cmpstr(d, ==, "switcher");
        g_assert_true(g_key_file_save_to_file(file, path, NULL));
        g_assert_true(shortcut_save(path, slot, "record"));
        g_assert_true(g_key_file_load_from_file(file, path, G_KEY_FILE_NONE, NULL));
        g_autofree char *saved = g_key_file_get_string(file, "shortcuts", slot->name, NULL);
        g_assert_cmpstr(saved, ==, "record");
        if (slot->alias) {
            g_assert_false(g_key_file_has_key(file, "keys", slot->alias, NULL));
            g_assert_false(g_key_file_has_key(file, "shortcuts", slot->alias, NULL));
        }
    }
    g_remove(path);
    g_remove(lock);
    g_rmdir(dir);
}

static void labels(void)
{
    const char *values[] = {"home", "switcher", "manner", "record", "none", "touchpad", "toast:hello", "toast:", "launch:", "other"};
    const char *expected[] = {"ホーム", "アプリ切替", "マナーモード", "録画の開始・停止", "何もしない",
        "タッチパッド", "メッセージ表示", "不明な設定", "不明な設定", "不明な設定"};
    for (guint i = 0; i < G_N_ELEMENTS(values); i++) {
        g_autofree char *label = action_name(values[i]);
        g_assert_cmpstr(label, ==, expected[i]);
    }
}

static void choices(void)
{
    /* The touchpad is offered unless the profile says there is none, and a value already
     * set stays choosable. */
    gboolean touch = !g_str_equal(g_getenv("TEST_MODEL"), "kyf39");
    const char *with[] = {"home", "switcher", "manner", "record", "touchpad", "none"};
    const char *without[] = {"home", "switcher", "manner", "record", "none"};
    const char **fixed = touch ? with : without;
    guint fixed_count = touch ? G_N_ELEMENTS(with) : G_N_ELEMENTS(without);
    const char *apps[] = {"a.desktop", "b.desktop", NULL};
    const struct { const char *current; int selected; gboolean extra; } cases[] = {
        {"home", 0, FALSE}, {"touchpad", touch ? 4 : 0, !touch}, {"none", touch ? 5 : 4, FALSE},
        {"launch:b.desktop", touch ? 7 : 6, FALSE},
        {"toast:hello", 0, TRUE}, {"launch:gone.desktop", 0, TRUE}, {"other", 0, TRUE},
    };
    for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
        int selected = -1;
        g_autoptr(GPtrArray) list = shortcut_choices(cases[i].current, apps, &selected);
        guint first = cases[i].extra ? 1 : 0;
        g_assert_cmpint(selected, ==, cases[i].selected);
        /* Confirming without moving keeps the value. */
        g_assert_cmpstr(g_ptr_array_index(list, selected), ==, cases[i].current);
        g_assert_cmpuint(list->len, ==, fixed_count + 2 + first);
        for (guint j = 0; j < fixed_count; j++)
            g_assert_cmpstr(g_ptr_array_index(list, first + j), ==, fixed[j]);
        g_assert_cmpstr(g_ptr_array_index(list, list->len - 1), ==, "launch:b.desktop");
    }
}

/* The TV needs its tuner; an app that names no part is always offered. */
static void parts(void)
{
    const struct { const char *line; gboolean offered; } cases[] = {
        {"", TRUE}, {"X-Bananui-Requires=tv\n", !g_str_equal(g_getenv("TEST_MODEL"), "kyf39")},
        {"X-Bananui-Requires=unknown\n", TRUE}, {"NoDisplay=true\n", FALSE},
    };
    for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
        g_autofree char *text = g_strconcat("[Desktop Entry]\nType=Application\nName=A\nExec=/bin/sh\n", cases[i].line, NULL);
        g_autoptr(GKeyFile) file = g_key_file_new();
        g_assert_true(g_key_file_load_from_data(file, text, -1, G_KEY_FILE_NONE, NULL));
        g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new_from_keyfile(file);
        g_assert_nonnull(app);
        g_assert_cmpint(app_offered(G_APP_INFO(app)), ==, cases[i].offered);
    }
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    count = shortcut_list(rows);
    g_test_add_func("/shortcuts/profile", profile);
    g_test_add_func("/shortcuts/aliases", aliases);
    g_test_add_func("/shortcuts/labels", labels);
    g_test_add_func("/shortcuts/choices", choices);
    g_test_add_func("/shortcuts/parts", parts);
    return g_test_run();
}
