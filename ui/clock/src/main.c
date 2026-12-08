/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2023 The OpenBananaProject contributors
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <bananui/bananui.h>
#include <bananui/systemsoftkeys.h>
#include "alarm.h"
#include <locale.h>

#define APP_ID "de.abscue.obp.Bananui.Clock"

typedef struct {
    GMainLoop *loop;
    bWindow *wnd;
    bMenu *menu;
    bMenuView *list_view;
    bButtonWidget *hours, *minutes, *daily, *enabled, *remove;
    AlarmStore store;
    Alarm edit;
    guint revision;
    bBox *rows[ALARM_LIMIT];
    guint row_ids[ALARM_LIMIT], row_count;
    int typing;
    gboolean ringing, ring_only;
    char *error, *ring_time;
    gint64 next;
} Clock;

typedef struct { Clock *app; guint id; } AlarmButton;
static void refresh_list(Clock *app);
static gboolean refresh(gpointer data);
static void open_edit(Clock *app, guint id);
static int keydown(void *param, void *data);

static gboolean request(Clock *app, const char *command)
{
    GError *error = NULL;
    g_autofree char *reply = alarm_request(command, &error);
    g_clear_pointer(&app->error, g_free);
    if (!reply) {
        app->error = g_strdup(error->message);
        g_clear_error(&error);
        return FALSE;
    }
    g_autoptr(GKeyFile) f = g_key_file_new();
    if (!g_key_file_load_from_data(f, reply, -1, G_KEY_FILE_NONE, &error) ||
        !alarm_decode(&app->store, f, &error)) {
        app->error = g_strdup(error->message);
        g_clear_error(&error);
        return FALSE;
    }
    app->revision = g_key_file_get_integer(f, "State", "revision", NULL);
    app->ringing = g_key_file_get_boolean(f, "State", "ringing", NULL);
    app->next = g_key_file_get_int64(f, "State", "next", NULL);
    g_free(app->ring_time);
    app->ring_time = g_key_file_get_string(f, "State", "ring-time", NULL);
    return TRUE;
}

static void update_edit(Clock *app)
{
    char number[8];
    g_snprintf(number, sizeof(number), "%02d", app->edit.hour);
    bSetButtonSubtitle(app->hours, number);
    g_snprintf(number, sizeof(number), "%02d", app->edit.minute);
    bSetButtonSubtitle(app->minutes, number);
    bSetButtonState(app->daily, app->edit.daily);
    bSetButtonState(app->enabled, app->edit.enabled);
    bRequestFrame(app->wnd);
}

static int bind_button(bMenu *m, bButtonWidget *button, void *arg)
{
    Clock *app = m->userdata;
    switch (GPOINTER_TO_INT(arg)) {
    case 0: app->hours = button; break;
    case 1: app->minutes = button; break;
    case 2: app->daily = button; break;
    case 3: app->enabled = button; break;
    case 4: app->remove = button; break;
    }
    return 1;
}

static int toggle(bMenu *m, void *arg)
{
    Clock *app = m->userdata;
    if (GPOINTER_TO_INT(arg) == 2) app->edit.daily = !app->edit.daily;
    else app->edit.enabled = !app->edit.enabled;
    update_edit(app);
    return 1;
}

static void finish_edit(Clock *app)
{
    bPopMenu(app->menu, B_MENU_TRANSITION_NONE);
    bFocusCard(app->wnd, app->menu->current->card);
    refresh_list(app);
}

static int remove_alarm(bMenu *m, void *arg)
{
    Clock *app = m->userdata;
    if (app->edit.id) {
        g_autofree char *cmd = g_strdup_printf("delete %u", app->edit.id);
        if (!request(app, cmd)) {
            bSetMenuTitle(m, "削除できませんでした");
            bRequestFrame(app->wnd);
            return 0;
        }
    }
    finish_edit(app);
    return 0;
}

B_MENU_ITEMS(edit_menu) = {
    {.name = "時", .style = "timeselect", .func = B_BUTTON_FUNC_PUSHBUTTON,
        .button_handler = bind_button, .arg = GINT_TO_POINTER(0)},
    {.name = "分", .style = "timeselect", .func = B_BUTTON_FUNC_PUSHBUTTON,
        .button_handler = bind_button, .arg = GINT_TO_POINTER(1)},
    {.name = "毎日繰り返す", .style = "checkbox", .func = B_BUTTON_FUNC_CHECKBOX,
        .button_handler = bind_button, .click_handler = toggle, .arg = GINT_TO_POINTER(2)},
    {.name = "有効", .style = "checkbox", .func = B_BUTTON_FUNC_CHECKBOX,
        .button_handler = bind_button, .click_handler = toggle, .arg = GINT_TO_POINTER(3)},
    {.name = "削除", .style = "menubutton", .func = B_BUTTON_FUNC_PUSHBUTTON,
        .button_handler = bind_button, .click_handler = remove_alarm, .arg = GINT_TO_POINTER(4)},
};
B_DEFINE_MENU(edit_menu, "アラーム設定")
{
    bSetSoftkeyText(m->current->sk, "戻る", "選択", "保存");
    bRegisterEventHandler(&m->current->card->keydown, keydown, m->userdata);
    update_edit(m->userdata);
}

B_MENU_ITEMS(list_menu) = {};
B_DEFINE_MENU(list_menu, "アラーム")
{
    Clock *app = m->userdata;
    app->list_view = m->current;
    bSetSoftkeyText(m->current->sk, "追加", "編集", "入／切");
    bRegisterEventHandler(&m->current->card->keydown, keydown, app);
}

B_MENU_ITEMS(ring_menu) = {};
B_DEFINE_MENU(ring_menu, "アラーム")
{
    Clock *app = m->userdata;
    bSetSoftkeyText(m->current->sk, "停止", "停止", "スヌーズ");
    bRegisterEventHandler(&m->current->card->keydown, keydown, app);
    bButtonWidget *time = bCreateButtonWidget(app->ring_time ? app->ring_time : "アラーム", "menubutton", B_BUTTON_FUNC_PUSHBUTTON);
    bSetButtonSubtitle(time, "起きる時間です");
    bAddBox(m->current->card->box, time->box);
    bButtonWidget *hint = bCreateButtonWidget("スヌーズは５分後", "menubutton", B_BUTTON_FUNC_PUSHBUTTON);
    bSetButtonSubtitle(hint, "５分で自動停止します");
    bAddBox(m->current->card->box, hint->box);
}

static void open_edit(Clock *app, guint id)
{
    app->edit = (Alarm){.hour = 7, .enabled = TRUE};
    for (guint i = 0; i < app->store.count; i++)
        if (app->store.alarms[i].id == id) app->edit = app->store.alarms[i];
    app->typing = 0;
    B_OPEN_MENU(app->menu, edit_menu, B_MENU_TRANSITION_NONE);
}

static int edit_clicked(void *param, void *data)
{
    AlarmButton *button = data;
    open_edit(button->app, button->id);
    return 0;
}

static int free_button(void *param, void *data) { g_free(data); return 1; }

static guint selected_id(Clock *app)
{
    bBox *focus = app->list_view->card->focus;
    for (guint i = 0; i < app->row_count; i++)
        if (app->rows[i] == focus) return app->row_ids[i];
    return 0;
}

static void refresh_list(Clock *app)
{
    guint selected = selected_id(app);
    bBox *list = app->list_view->card->box;
    bDestroyBoxChildren(list);
    app->row_count = 0;
    bButtonWidget *summary = bCreateButtonWidget("次のアラーム", "menubutton", B_BUTTON_FUNC_PUSHBUTTON);
    g_autofree char *next = NULL;
    if (app->next) {
        g_autoptr(GDateTime) date = g_date_time_new_from_unix_local(app->next);
        next = g_date_time_format(date, "%m月%d日 %H:%M");
    }
    bSetButtonSubtitle(summary, app->error ? app->error : next ? next : "設定されていません");
    bAddBox(list, summary->box);
    bBox *restore = NULL;
    for (guint i = 0; i < app->store.count; i++) {
        Alarm *alarm = &app->store.alarms[i];
        char time[32];
        g_snprintf(time, sizeof(time), "%02d:%02d　%s", alarm->hour, alarm->minute, alarm->enabled ? "入" : "切");
        bButtonWidget *button = bCreateButtonWidget(time, "menubutton", B_BUTTON_FUNC_PUSHBUTTON);
        bSetButtonSubtitle(button, alarm->daily ? "毎日" : "１回のみ");
        AlarmButton *data = g_new0(AlarmButton, 1);
        data->app = app; data->id = alarm->id;
        bRegisterEventHandler(&button->box->click, edit_clicked, data);
        bRegisterEventHandler(&button->box->destroy, free_button, data);
        bAddBox(list, button->box);
        app->rows[app->row_count] = button->box;
        app->row_ids[app->row_count++] = alarm->id;
        if (alarm->id == selected || (!selected && i == 0)) restore = button->box;
    }
    if (restore && app->menu->current == app->list_view)
        bFocusBox(app->wnd, app->list_view->card, restore);
    bRequestFrame(app->wnd);
}

static void save_edit(Clock *app)
{
    g_autofree char *cmd = g_strdup_printf("set %u %d %d %d %d", app->edit.id,
        app->edit.hour, app->edit.minute, app->edit.daily, app->edit.enabled);
    if (request(app, cmd)) finish_edit(app);
    else {
        bSetMenuTitle(app->menu, "保存できませんでした");
        bRequestFrame(app->wnd);
    }
}

static void stop(Clock *app, gboolean snooze)
{
    if (!request(app, snooze ? "snooze" : "stop")) {
        bSetMenuTitle(app->menu, "停止できませんでした");
        bRequestFrame(app->wnd);
        return;
    }
    if (app->ring_only) g_main_loop_quit(app->loop);
    else {
        bPopMenu(app->menu, B_MENU_TRANSITION_NONE);
        bFocusCard(app->wnd, app->menu->current->card);
        refresh_list(app);
    }
}

static int keydown(void *param, void *data)
{
    Clock *app = data;
    bKeyEvent *ev = param;
    xkb_keysym_t key = ev->sym;
    gboolean left = key == BANANUI_KEY_SoftLeft || key == XKB_KEY_F1;
    gboolean right = key == BANANUI_KEY_SoftRight || key == XKB_KEY_F2;
    gboolean back = key == BANANUI_KEY_Back || key == XKB_KEY_BackSpace;
    gboolean end = key == BANANUI_KEY_EndCall;
    if (app->ringing) {
        if (left || back || end || key == XKB_KEY_Return || key == XKB_KEY_KP_Enter) stop(app, FALSE);
        else if (right) stop(app, TRUE);
        return 0;
    }
    if (end) { g_main_loop_quit(app->loop); return 0; }
    if (app->menu->current == app->list_view) {
        if (back) { g_main_loop_quit(app->loop); return 0; }
        if (left) { open_edit(app, 0); return 0; }
        if (right) {
            guint id = selected_id(app);
            for (guint i = 0; i < app->store.count; i++) if (app->store.alarms[i].id == id) {
                Alarm a = app->store.alarms[i];
                g_autofree char *cmd = g_strdup_printf("set %u %d %d %d %d", a.id, a.hour, a.minute, a.daily, !a.enabled);
                request(app, cmd);
                refresh_list(app);
                break;
            }
            return 0;
        }
        return 1;
    }
    if (back || left) { finish_edit(app); return 0; }
    if (right) { save_edit(app); return 0; }
    bBox *focus = app->menu->current->card->focus;
    int field = focus == app->hours->box ? 1 : focus == app->minutes->box ? 2 : 0;
    int digit = -1;
    if (key >= XKB_KEY_0 && key <= XKB_KEY_9) digit = key - XKB_KEY_0;
    else if (key >= XKB_KEY_XF86Numeric0 && key <= XKB_KEY_XF86Numeric9) digit = key - XKB_KEY_XF86Numeric0;
    if (field && digit >= 0) {
        int *value = field == 1 ? &app->edit.hour : &app->edit.minute;
        int maximum = field == 1 ? 24 : 60;
        gboolean second = app->typing == field;
        int combined = second ? *value * 10 + digit : digit;
        *value = combined < maximum ? combined : digit;
        app->typing = second || digit > (maximum - 1) / 10 ? 0 : field;
        if (field == 1 && !app->typing)
            bFocusBox(app->wnd, app->menu->current->card, app->minutes->box);
        update_edit(app);
        return 0;
    }
    app->typing = 0;
    if (field && (key == XKB_KEY_Left || key == XKB_KEY_Right)) {
        int *value = field == 1 ? &app->edit.hour : &app->edit.minute;
        int maximum = field == 1 ? 24 : 60;
        *value = (*value + maximum + (key == XKB_KEY_Left ? -1 : 1)) % maximum;
        update_edit(app);
        return 0;
    }
    return 1;
}

static gboolean refresh(gpointer data)
{
    Clock *app = data;
    guint old_revision = app->revision;
    gboolean was_ringing = app->ringing;
    gboolean had_error = app->error != NULL;
    if (!request(app, "list")) {
        if (app->menu->current == app->list_view && !had_error) refresh_list(app);
        return G_SOURCE_CONTINUE;
    }
    if (app->ringing && !was_ringing) {
        B_OPEN_MENU(app->menu, ring_menu, B_MENU_TRANSITION_NONE);
    } else if (!app->ringing && was_ringing) {
        if (app->ring_only) g_main_loop_quit(app->loop);
        else {
            bPopMenu(app->menu, B_MENU_TRANSITION_NONE);
            bFocusCard(app->wnd, app->menu->current->card);
            if (app->menu->current == app->list_view) refresh_list(app);
        }
    } else if (app->menu->current == app->list_view && (old_revision != app->revision || had_error)) {
        refresh_list(app);
    }
    return G_SOURCE_CONTINUE;
}

static int render(void *param, void *data)
{
    Clock *app = data;
    gboolean list = app->menu->current == app->list_view;
    const char *left = app->ringing ? "停止" : list ? "追加" : "戻る";
    const char *right = app->ringing ? "スヌーズ" : list ? (selected_id(app) ? "入／切" : "") : "保存";
    gboolean system_bar = bSetSystemSoftkeys(app->wnd, left, right, "", "");
    bMenuView *view = app->menu->current;
    view->card->style.override_pad_b = system_bar;
    view->card->style.items.pad_b = 0;
    if (system_bar) {
        /* All menu transitions in this app are instantaneous. */
        app->menu->prev = NULL;
        bRenderCard(app->wnd, view->card);
        if (view->header) bRenderCard(app->wnd, view->header);
    } else bRenderMenu(app->menu);
    return 1;
}

static int close_window(void *param, void *data)
{
    Clock *app = data;
    if (app->ringing) request(app, "stop");
    g_main_loop_quit(app->loop);
    return 0;
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    if (argc >= 2 && (!strcmp(argv[1], "--control") || !strcmp(argv[1], "--test-after"))) {
        if (argc != 3) { g_printerr("引数を指定してください\n"); return 1; }
        g_autofree char *cmd = !strcmp(argv[1], "--test-after") ? g_strdup_printf("test %s", argv[2]) : g_strdup(argv[2]);
        GError *error = NULL;
        g_autofree char *reply = alarm_request(cmd, &error);
        if (!reply) { g_printerr("%s\n", error->message); g_clear_error(&error); return 1; }
        g_print("%s", reply);
        return 0;
    }
    Clock app = {.revision = G_MAXUINT};
    app.ring_only = argc == 2 && !strcmp(argv[1], "--ring");
    app.loop = g_main_loop_new(NULL, FALSE);
    bDefaultTheme(bLoadScript("themes/clock.ipt"));
    app.wnd = bCreateWindow("時計", APP_ID);
    if (!app.wnd) return 1;
    app.menu = bCreateMenuView(app.wnd);
    app.menu->userdata = &app;
    bRegisterEventHandler(&app.wnd->redraw, render, &app);
    B_OPEN_MENU(app.menu, list_menu, B_MENU_TRANSITION_NONE);
    refresh(&app);
    if (!app.ringing) {
        if (app.ring_only) return 0;
        refresh_list(&app);
    }
    bRegisterEventHandler(&app.wnd->closereq, close_window, &app);
    g_timeout_add(500, refresh, &app);
    bRequestFrame(app.wnd);
    g_main_loop_run(app.loop);
    bDestroyWindow(app.wnd);
    return 0;
}
