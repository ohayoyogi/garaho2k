#include "shortcuts.h"
#include "ini.h"
#include <bananui/device.h>
#include <gio/gdesktopappinfo.h>

static const Shortcut slots[] = {
    {"user1", "user1", "f1", "F1", FALSE},
    {"user1", "user1-long", "f1-long", "F1 長押し", FALSE},
    {"user2", "user2", "f2", "F2", FALSE},
    {"user2", "user2-long", "f2-long", "F2 長押し", FALSE},
    {"user3", "user3", "f3", "F3", FALSE},
    {"user3", "user3-long", "f3-long", "F3 長押し", FALSE},
    {"side", "side", NULL, "側面キー", FALSE},
    {"mail", "mail", NULL, "メール（待受）", TRUE},
    {"mail", "mail-long", NULL, "メール長押し（待受）", TRUE},
    {"browser", "browser", NULL, "ブラウザ（待受）", TRUE},
    {"browser", "browser-long", NULL, "ブラウザ長押し（待受）", TRUE},
};
G_STATIC_ASSERT(G_N_ELEMENTS(slots) == SHORTCUT_COUNT);

int shortcut_list(const Shortcut **rows)
{
    const char *model = bDeviceGetString("device", "model");
    gboolean fallback = !model || !*model || g_str_equal(model, "generic");
    int count = 0;
    for (guint i = 0; i < G_N_ELEMENTS(slots); i++) {
        const Shortcut *slot = &slots[i];
        if (fallback) {
            if (slot->standby || !g_str_equal(slot->physical, slot->name)) continue;
        } else {
            const char *code = bDeviceGetString("keys", slot->physical);
            if (!code || !*code) continue;
        }
        rows[count++] = slot;
    }
    return count;
}

char *shortcut_read(GKeyFile *file, const Shortcut *slot)
{
    const char *names[] = {slot->name, slot->alias};
    for (guint i = 0; i < G_N_ELEMENTS(names) && names[i]; i++) {
        char *value = g_key_file_get_string(file, "shortcuts", names[i], NULL);
        if (!value) value = g_key_file_get_string(file, "keys", names[i], NULL);
        if (value) return g_strstrip(value);
    }
    return g_strdup(g_str_equal(slot->name, "user1") ? "home" : "none");
}

gboolean shortcut_save(const char *path, const Shortcut *slot, const char *value)
{
    return ini_set_shortcut(path, slot->name, slot->alias, value, NULL);
}

static const char *const actions[] = {"home", "switcher", "manner", "record", "touchpad", "none"};

GPtrArray *shortcut_choices(const char *current, const char *const *app_ids, int *selected)
{
    GPtrArray *choices = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
        if (g_str_equal(actions[i], "touchpad") && bDeviceLacks("touchpad")) continue;
        g_ptr_array_add(choices, g_strdup(actions[i]));
    }
    for (; app_ids && *app_ids; app_ids++) g_ptr_array_add(choices, g_strconcat("launch:", *app_ids, NULL));
    guint index = 0;
    /* A value the list lacks (toast:, an app that is gone) stays choosable, or it would be lost. */
    if (!g_ptr_array_find_with_equal_func(choices, current, g_str_equal, &index))
        g_ptr_array_insert(choices, 0, g_strdup(current));
    *selected = index;
    return choices;
}

gboolean app_offered(GAppInfo *app)
{
    g_autofree char *part = G_IS_DESKTOP_APP_INFO(app) ?
        g_desktop_app_info_get_string(G_DESKTOP_APP_INFO(app), "X-Bananui-Requires") : NULL;
    return g_app_info_should_show(app) && !bDeviceLacks(part);
}

char *action_name(const char *value)
{
    if (g_str_equal(value, "home")) return g_strdup("ホーム");
    if (g_str_equal(value, "switcher")) return g_strdup("アプリ切替");
    if (g_str_equal(value, "manner")) return g_strdup("マナーモード");
    if (g_str_equal(value, "record")) return g_strdup("録画の開始・停止");
    if (g_str_equal(value, "none")) return g_strdup("何もしない");
    if (g_str_equal(value, "touchpad")) return g_strdup("タッチパッド");
    if (g_str_has_prefix(value, "toast:") && value[6]) return g_strdup("メッセージ表示");
    if (g_str_has_prefix(value, "launch:") && value[7]) {
        g_autoptr(GDesktopAppInfo) info = g_desktop_app_info_new(value + 7);
        return g_strdup(info ? g_app_info_get_display_name(G_APP_INFO(info)) : "未登録のアプリ");
    }
    return g_strdup("不明な設定");
}
