/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include "alarm.h"
#include <locale.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <linux/capability.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static AlarmStore store;
static GMainLoop *loop;
static char *store_path, *socket_path, *keep_path, *sound_command;
static int timer_fd = -1, vibrator = -1, effect_id = -1;
static gboolean ringing, no_wake, no_ui, locked;
static gint64 test_at, ring_started, ui_retry_at;
static guint revision, ring_seconds = 300, ring_source;
static GPid player_pid, ui_pid;
static char ring_time[32];
static GDBusConnection *feedback_bus;
static GCancellable *feedback_cancel;
static guint feedback_id, feedback_deadline, feedback_generation, feedback_watch;
static gboolean fallback_active;

static void feedback_start(void);
static void feedback_stop(void);

static gboolean clear_exec_caps(void)
{
    /* Keep permitted and effective caps for wakeup and suspend inhibition, but
     * let exec of the ordinary user binaries start without either capability. */
    if (prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0L, 0L, 0L) < 0 && errno != EINVAL)
        return FALSE;
    struct __user_cap_header_struct header = {.version = _LINUX_CAPABILITY_VERSION_3};
    struct __user_cap_data_struct caps[_LINUX_CAPABILITY_U32S_3];
    if (syscall(SYS_capget, &header, caps) < 0) return FALSE;
    for (size_t i = 0; i < G_N_ELEMENTS(caps); i++) caps[i].inheritable = 0;
    return syscall(SYS_capset, &header, caps) == 0;
}

static void wake_lock(gboolean acquire)
{
    if (no_wake || locked == acquire) return;
    const char *path = acquire ? "/sys/power/wake_lock" : "/sys/power/wake_unlock";
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0 || write(fd, "bananui-alarm", 13) != 13)
        g_warning("アラームのスリープ防止を変更できません: %s", g_strerror(errno));
    else
        locked = acquire;
    if (fd >= 0) close(fd);
}

static void save_state(void)
{
    GError *error = NULL;
    if (!alarm_save(&store, store_path, &error)) {
        g_warning("アラームを保存できません: %s", error->message);
        g_clear_error(&error);
    }
}

static gint64 next_alarm(void)
{
    gint64 next = store.snooze;
    if (test_at && (!next || test_at < next)) next = test_at;
    for (guint i = 0; i < store.count; i++) {
        Alarm *a = &store.alarms[i];
        if (a->enabled && a->next && (!next || a->next < next)) next = a->next;
    }
    return next;
}

static void arm_timer(void)
{
    gint64 next = next_alarm();
    struct itimerspec spec = {.it_value.tv_sec = next};
    if (timerfd_settime(timer_fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &spec, NULL) < 0) {
        /* A clock step can race settime; retry after consuming cancellation. */
        if (errno == ECANCELED) {
            alarm_recalculate(&store, time(NULL));
            spec.it_value.tv_sec = next_alarm();
            if (timerfd_settime(timer_fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &spec, NULL) == 0) return;
        }
        g_error("起床タイマーを設定できません: %s", g_strerror(errno));
    }
}

#define BIT_SET(bits, bit) (((bits)[(bit) / (8 * sizeof(unsigned long))] >> ((bit) % (8 * sizeof(unsigned long)))) & 1UL)
static void vibrator_find(void)
{
    g_autoptr(GDir) dir = g_dir_open("/dev/input", 0, NULL);
    if (!dir) return;
    const char *name;
    while ((name = g_dir_read_name(dir))) {
        if (!g_str_has_prefix(name, "event")) continue;
        g_autofree char *path = g_build_filename("/dev/input", name, NULL);
        int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long ev[(EV_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
        unsigned long ff[(FF_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
        if (ioctl(fd, EVIOCGBIT(0, sizeof(ev)), ev) >= 0 && BIT_SET(ev, EV_FF) &&
            ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff)), ff) >= 0 && BIT_SET(ff, FF_RUMBLE)) {
            struct ff_effect effect = {.type = FF_RUMBLE, .id = -1,
                .u.rumble = {.strong_magnitude = 0xffff, .weak_magnitude = 0xffff},
                .replay.length = 650};
            if (ioctl(fd, EVIOCSFF, &effect) >= 0) {
                vibrator = fd;
                effect_id = effect.id;
                return;
            }
        }
        close(fd);
    }
    g_warning("振動デバイスが見つかりません");
}

static void vibrator_play(int value)
{
    if (vibrator < 0) return;
    struct input_event ev = {.type = EV_FF, .code = effect_id, .value = value};
    if (write(vibrator, &ev, sizeof(ev)) != (ssize_t)sizeof(ev))
        g_warning("振動を変更できません: %s", g_strerror(errno));
}

/* Resolve the live shell on each ring; alarmd outlives the session bus. */
static char *feedback_address(void)
{
    const char *proc_root = no_wake ? g_getenv("BANANUI_ALARM_TEST_PROC") : NULL;
    if (!proc_root) proc_root = "/proc";
    g_autoptr(GDir) proc = g_dir_open(proc_root, 0, NULL);
    const char *name;
    while (proc && (name = g_dir_read_name(proc))) {
        if (!g_ascii_isdigit(name[0])) continue;
        char *end;
        g_ascii_strtoull(name, &end, 10);
        if (*end) continue;
        g_autofree char *exe = g_build_filename(proc_root, name, "exe", NULL);
        g_autofree char *target = g_file_read_link(exe, NULL);
        if (g_strcmp0(target, "/usr/local/libexec/bananui-shell") != 0) continue;
        g_autofree char *path = g_build_filename(proc_root, name, "environ", NULL);
        g_autofree char *contents = NULL;
        gsize length = 0;
        if (!g_file_get_contents(path, &contents, &length, NULL)) continue;
        for (gsize i = 0; i < length;) {
            gsize remaining = length - i;
            gsize n = strnlen(contents + i, remaining);
            if (n == remaining) break;
            if (g_str_has_prefix(contents + i, "DBUS_SESSION_BUS_ADDRESS="))
                return g_strdup(contents + i + strlen("DBUS_SESSION_BUS_ADDRESS="));
            i += n + 1;
        }
    }
    return NULL;
}

typedef struct { GDBusConnection *bus; guint id; } FeedbackResult;
static void feedback_result_free(gpointer data)
{
    FeedbackResult *result = data;
    if (!result) return;
    g_clear_object(&result->bus);
    g_free(result);
}

static void feedback_worker(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    g_autofree char *address = feedback_address();
    if (!address || !*address) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "セッションバスが見つかりません");
        return;
    }
    g_autoptr(GError) error = NULL;
    GDBusConnection *bus = g_dbus_connection_new_for_address_sync(address,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, cancel, &error);
    if (!bus) { g_task_return_error(task, g_steal_pointer(&error)); return; }
    g_dbus_connection_set_exit_on_close(bus, FALSE);
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.sigxcpu.Feedback",
        "/org/sigxcpu/Feedback", "org.sigxcpu.Feedback", "TriggerFeedback",
        g_variant_new("(ss@a{sv}i)", "org.bananui.Clock", "alarm-clock-elapsed",
                      g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0), 0),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 700, cancel, &error);
    if (!reply) {
        g_object_unref(bus);
        g_task_return_error(task, g_steal_pointer(&error));
        return;
    }
    FeedbackResult *result = g_new0(FeedbackResult, 1);
    result->bus = bus;
    g_variant_get(reply, "(u)", &result->id);
    g_task_return_pointer(task, result, feedback_result_free);
}

static void feedback_fallback(void)
{
    if (!ringing || fallback_active) return;
    fallback_active = TRUE;
    vibrator_find();
    vibrator_play(1);
}

static gboolean feedback_expired(gpointer data)
{
    feedback_deadline = 0;
    if (feedback_cancel) g_cancellable_cancel(feedback_cancel);
    feedback_fallback();
    return G_SOURCE_REMOVE;
}

static void feedback_closed(GDBusConnection *bus, gboolean remote, GError *error, gpointer data)
{
    if (bus != feedback_bus) return;
    feedback_id = 0;
    feedback_watch = 0;
    g_clear_object(&feedback_bus);
    feedback_fallback();
}

static void feedback_owner_changed(GDBusConnection *bus, const char *sender,
                                   const char *path, const char *interface,
                                   const char *signal, GVariant *parameters, gpointer data)
{
    const char *name, *old_owner, *new_owner;
    g_variant_get(parameters, "(&s&s&s)", &name, &old_owner, &new_owner);
    if (*old_owner && !*new_owner && bus == feedback_bus) {
        if (feedback_watch) g_dbus_connection_signal_unsubscribe(bus, feedback_watch);
        feedback_watch = 0;
        g_signal_handlers_disconnect_by_func(bus, feedback_closed, NULL);
        g_dbus_connection_close(bus, NULL, NULL, NULL);
        g_clear_object(&feedback_bus);
        feedback_id = 0;
        feedback_fallback();
    }
}

static void feedback_ready(GObject *source, GAsyncResult *async, gpointer data)
{
    guint generation = GPOINTER_TO_UINT(data);
    g_autoptr(GError) error = NULL;
    FeedbackResult *result = g_task_propagate_pointer(G_TASK(async), &error);
    if (generation != feedback_generation || !ringing || fallback_active) {
        feedback_result_free(result);
        return;
    }
    if (feedback_deadline) { g_source_remove(feedback_deadline); feedback_deadline = 0; }
    g_clear_object(&feedback_cancel);
    if (!result) {
        g_warning("フィードバックを開始できません: %s", error->message);
        feedback_fallback();
        return;
    }
    feedback_bus = g_steal_pointer(&result->bus);
    feedback_id = result->id;
    feedback_result_free(result);
    g_signal_connect(feedback_bus, "closed", G_CALLBACK(feedback_closed), NULL);
    feedback_watch = g_dbus_connection_signal_subscribe(feedback_bus, "org.freedesktop.DBus",
        "org.freedesktop.DBus", "NameOwnerChanged", "/org/freedesktop/DBus",
        "org.sigxcpu.Feedback", G_DBUS_SIGNAL_FLAGS_NONE, feedback_owner_changed, NULL, NULL);
    if (g_dbus_connection_is_closed(feedback_bus)) feedback_closed(feedback_bus, TRUE, NULL, NULL);
}

static void feedback_start(void)
{
    fallback_active = FALSE;
    feedback_generation++;
    feedback_cancel = g_cancellable_new();
    GTask *task = g_task_new(NULL, feedback_cancel, feedback_ready, GUINT_TO_POINTER(feedback_generation));
    g_task_set_return_on_cancel(task, FALSE);
    g_task_run_in_thread(task, feedback_worker);
    g_object_unref(task);
    feedback_deadline = g_timeout_add(900, feedback_expired, NULL);
}

static void feedback_ended(GObject *source, GAsyncResult *async, gpointer data)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), async, &error);
    /* Releasing the private connection also ends any event if the call failed. */
    g_dbus_connection_close(G_DBUS_CONNECTION(source), NULL, NULL, NULL);
}

static void feedback_stop(void)
{
    feedback_generation++;
    if (feedback_deadline) { g_source_remove(feedback_deadline); feedback_deadline = 0; }
    if (feedback_cancel) g_cancellable_cancel(feedback_cancel);
    g_clear_object(&feedback_cancel);
    if (feedback_bus) {
        g_signal_handlers_disconnect_by_func(feedback_bus, feedback_closed, NULL);
        if (feedback_watch) g_dbus_connection_signal_unsubscribe(feedback_bus, feedback_watch);
        feedback_watch = 0;
        g_dbus_connection_call(feedback_bus, "org.sigxcpu.Feedback", "/org/sigxcpu/Feedback",
            "org.sigxcpu.Feedback", "EndFeedback", g_variant_new("(u)", feedback_id), NULL,
            G_DBUS_CALL_FLAGS_NONE, 700, NULL, feedback_ended, NULL);
        g_clear_object(&feedback_bus);
    }
    feedback_id = 0;
    fallback_active = FALSE;
}

static void player_exited(GPid pid, gint status, gpointer data)
{
    /* Also terminate descendants left behind by a custom player command. */
    kill(-pid, SIGKILL);
    if (player_pid == pid) player_pid = 0;
    g_spawn_close_pid(pid);
}

static void child_session(gpointer data) { setsid(); }

static void play_sound(void)
{
    if (player_pid) return;
    char *args[] = {"/bin/sh", "-c", sound_command, NULL};
    GError *error = NULL;
    if (g_spawn_async(NULL, args, NULL, G_SPAWN_DO_NOT_REAP_CHILD,
            child_session, NULL, &player_pid, &error))
        g_child_watch_add(player_pid, player_exited, NULL);
    else {
        g_warning("音声を再生できません: %s", error->message);
        g_clear_error(&error);
    }
}

static void stop_ring(gboolean snooze);

static void ui_exited(GPid pid, gint status, gpointer data)
{
    if (ui_pid == pid) ui_pid = 0;
    g_spawn_close_pid(pid);
    /* The UI sends stop on an ordinary close; a UI crash must not silence it. */
}

static void stop_ring(gboolean snooze)
{
    if (!ringing) return;
    store.snooze = snooze ? time(NULL) + 300 : 0;
    ringing = FALSE;
    if (ring_source) { g_source_remove(ring_source); ring_source = 0; }
    revision++;
    if (player_pid) kill(-player_pid, SIGKILL);
    feedback_stop();
    vibrator_play(0);
    if (vibrator >= 0) {
        ioctl(vibrator, EVIOCRMFF, effect_id);
        close(vibrator);
        vibrator = -1;
    }
    g_unlink(keep_path);
    save_state();
    arm_timer();
    wake_lock(FALSE);
}

static void launch_ui(void)
{
    gint64 now = g_get_monotonic_time();
    if (no_ui || ui_pid || now < ui_retry_at) return;
    ui_retry_at = now + 5 * G_USEC_PER_SEC;
    GError *error = NULL;
    char *args[] = {CLOCK_PROGRAM, "--ring", NULL};
    if (g_spawn_async(NULL, args, NULL, G_SPAWN_DO_NOT_REAP_CHILD,
            NULL, NULL, &ui_pid, &error))
        g_child_watch_add(ui_pid, ui_exited, NULL);
    else {
        g_warning("アラーム画面を開けません: %s", error->message);
        g_clear_error(&error);
    }
}

static gboolean ring_tick(gpointer data)
{
    if (!ringing) return G_SOURCE_REMOVE;
    if (g_get_monotonic_time() - ring_started >= (gint64)ring_seconds * G_USEC_PER_SEC) {
        stop_ring(FALSE);
        return G_SOURCE_REMOVE;
    }
    vibrator_play(1);
    play_sound();
    launch_ui();
    return G_SOURCE_CONTINUE;
}

static void start_ring(void)
{
    wake_lock(TRUE);
    if (ringing) return;
    ringing = TRUE;
    ring_started = g_get_monotonic_time();
    ui_retry_at = 0;
    revision++;
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    strftime(ring_time, sizeof(ring_time), "%H:%M", &local);
    g_autofree char *dir = g_path_get_dirname(keep_path);
    g_mkdir_with_parents(dir, 0700);
    g_autofree char *pid = g_strdup_printf("%ld\n", (long)getpid());
    GError *error = NULL;
    if (!g_file_set_contents(keep_path, pid, -1, &error)) {
        g_warning("画面の点灯を要求できません: %s", error->message);
        g_clear_error(&error);
    }
    feedback_start();
    ring_tick(NULL);
    ring_source = g_timeout_add_seconds(1, ring_tick, NULL);
}

static gboolean timer_ready(gint fd, GIOCondition condition, gpointer data)
{
    /* Acquire before reading: reading acknowledges the timer's wakeup source. */
    wake_lock(TRUE);
    guint64 expirations;
    ssize_t count = read(fd, &expirations, sizeof(expirations));
    if (count < 0 && errno == ECANCELED) {
        alarm_recalculate(&store, time(NULL));
        save_state();
        revision++;
    } else if (count == (ssize_t)sizeof(expirations)) {
        gint64 now = time(NULL);
        gboolean due = FALSE;
        if (test_at && test_at <= now) { test_at = 0; due = TRUE; }
        if (store.snooze && store.snooze <= now) { store.snooze = 0; due = TRUE; }
        for (guint i = 0; i < store.count; i++) {
            Alarm *a = &store.alarms[i];
            if (!a->enabled || !a->next || a->next > now) continue;
            time_t fired = a->next;
            struct tm local;
            localtime_r(&fired, &local);
            strftime(a->last_day, sizeof(a->last_day), "%Y-%m-%d", &local);
            a->enabled = a->daily;
            a->next = a->enabled ? alarm_next(a, now) : 0;
            due = TRUE;
        }
        if (due) start_ring();
        revision++;
        save_state();
    } else if (count < 0 && errno != EAGAIN) {
        g_error("起床タイマーを読み取れません: %s", g_strerror(errno));
    }
    arm_timer();
    if (!ringing) wake_lock(FALSE);
    return G_SOURCE_CONTINUE;
}

static char *snapshot(void)
{
    g_autoptr(GKeyFile) f = alarm_encode(&store);
    g_key_file_set_boolean(f, "State", "ringing", ringing);
    g_key_file_set_integer(f, "State", "revision", revision);
    g_key_file_set_int64(f, "State", "next", next_alarm());
    g_key_file_set_string(f, "State", "ring-time", ring_time);
    return g_key_file_to_data(f, NULL, NULL);
}

static char *command(const char *request)
{
    if (!strcmp(request, "list")) return snapshot();
    if (!strcmp(request, "stop") || !strcmp(request, "snooze")) {
        stop_ring(!strcmp(request, "snooze"));
        return snapshot();
    }
    AlarmStore previous = store;
    gint64 previous_test = test_at;
    unsigned int id, hour, minute, daily, enabled, seconds;
    char tail;
    if (sscanf(request, "test %u %c", &seconds, &tail) == 1 && seconds > 0 && seconds <= 86400) {
        test_at = time(NULL) + seconds;
    } else if (sscanf(request, "set %u %u %u %u %u %c", &id, &hour, &minute, &daily, &enabled, &tail) == 5 &&
            hour < 24 && minute < 60 && daily < 2 && enabled < 2) {
        Alarm *a = NULL;
        for (guint i = 0; i < store.count; i++) if (store.alarms[i].id == id) a = &store.alarms[i];
        if (!id && store.count < ALARM_LIMIT && store.serial < G_MAXINT) {
            a = &store.alarms[store.count++];
            *a = (Alarm){.id = ++store.serial};
        }
        if (!a) return g_strdup("ERROR アラームが見つからないか、登録数が上限です");
        a->hour = hour; a->minute = minute; a->daily = daily; a->enabled = enabled;
        a->last_day[0] = 0;
        a->next = enabled ? alarm_next(a, time(NULL)) : 0;
    } else if (sscanf(request, "delete %u %c", &id, &tail) == 1) {
        gboolean found = FALSE;
        for (guint i = 0; i < store.count; i++) if (store.alarms[i].id == id) {
            memmove(&store.alarms[i], &store.alarms[i + 1], (store.count - i - 1) * sizeof(Alarm));
            store.count--; found = TRUE; break;
        }
        if (!found) return g_strdup("ERROR アラームが見つかりません");
    } else if (!strcmp(request, "reload")) {
        alarm_recalculate(&store, time(NULL));
    } else {
        return g_strdup("ERROR 操作を認識できません");
    }
    GError *error = NULL;
    if (!alarm_save(&store, store_path, &error)) {
        store = previous;
        test_at = previous_test;
        g_autofree char *message = g_strdup_printf("ERROR 保存できません: %s", error->message);
        g_clear_error(&error);
        return g_steal_pointer(&message);
    }
    revision++;
    arm_timer();
    return snapshot();
}

static gboolean client_ready(gint fd, GIOCondition condition, gpointer data)
{
    char request[256];
    ssize_t count = recv(fd, request, sizeof(request) - 1, MSG_DONTWAIT | MSG_TRUNC);
    if (count > 0 && count < (ssize_t)sizeof(request)) {
        request[count] = 0;
        g_autofree char *reply = command(request);
        send(fd, reply, strlen(reply), MSG_NOSIGNAL | MSG_DONTWAIT);
    }
    return G_SOURCE_REMOVE;
}

static void close_client(gpointer data) { close(GPOINTER_TO_INT(data)); }

static gboolean server_ready(gint fd, GIOCondition condition, gpointer data)
{
    int client = accept4(fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (client >= 0)
        g_unix_fd_add_full(G_PRIORITY_DEFAULT, client, G_IO_IN | G_IO_HUP,
            client_ready, GINT_TO_POINTER(client), close_client);
    return G_SOURCE_CONTINUE;
}

static gboolean quit_daemon(gpointer data)
{
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    gboolean no_ui_option = FALSE;
    gint timeout_option = 300;
    GOptionEntry options[] = {
        {"store", 0, 0, G_OPTION_ARG_FILENAME, &store_path, "保存ファイル", "ファイル"},
        {"no-wake", 0, 0, G_OPTION_ARG_NONE, &no_wake, "試験専用・スリープ復帰なし", NULL},
        {"no-ui", 0, 0, G_OPTION_ARG_NONE, &no_ui_option, "画面を起動しない", NULL},
        {"ring-seconds", 0, 0, G_OPTION_ARG_INT, &timeout_option, "試験専用・鳴動秒数（--no-wake が必要）", "秒"},
        {NULL}
    };
    g_autoptr(GOptionContext) context = g_option_context_new("— アラーム常駐処理");
    g_option_context_add_main_entries(context, options, NULL);
    GError *error = NULL;
    if (!g_option_context_parse(context, &argc, &argv, &error)) {
        g_printerr("%s\n", error->message); g_clear_error(&error); return 1;
    }
    if (timeout_option < 1 || timeout_option > 300 || (!no_wake && timeout_option != 300)) {
        g_printerr("鳴動時間の指定が不正です\n"); return 1;
    }
    if (!clear_exec_caps()) {
        g_printerr("子プロセスへの権限継承を解除できません: %s\n", g_strerror(errno)); return 1;
    }
    no_ui = no_ui_option;
    ring_seconds = timeout_option;
    if (!store_path) store_path = g_strdup("/var/lib/bananui/alarms.ini");
    socket_path = alarm_socket_path();
    g_autofree char *socket_dir = g_path_get_dirname(socket_path);
    if (g_mkdir_with_parents(socket_dir, 0700) < 0) {
        g_printerr("接続先を作成できません: %s\n", g_strerror(errno)); return 1;
    }
    g_autofree char *lock_path = g_strconcat(socket_path, ".lock", NULL);
    int lock_fd = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB) < 0) {
        g_printerr("アラーム常駐処理が起動済みか、接続先を利用できません\n"); return 1;
    }
    if (!alarm_load(&store, store_path, &error)) {
        g_printerr("保存ファイルを読み込めません: %s\n", error->message); g_clear_error(&error); return 1;
    }
    alarm_recalculate(&store, time(NULL));
    timer_fd = timerfd_create(no_wake ? CLOCK_REALTIME : CLOCK_REALTIME_ALARM, TFD_CLOEXEC | TFD_NONBLOCK);
    if (timer_fd < 0) {
        g_printerr("起床タイマーを作成できません: %s\n", g_strerror(errno)); return 1;
    }
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (strlen(socket_path) >= sizeof(address.sun_path)) return 1;
    g_strlcpy(address.sun_path, socket_path, sizeof(address.sun_path));
    int server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    g_unlink(socket_path);
    mode_t old_mask = umask(0077);
    int bound = server >= 0 ? bind(server, (void *)&address, sizeof(address)) : -1;
    umask(old_mask);
    if (bound < 0 || listen(server, 8) < 0) {
        g_printerr("操作用接続を作成できません: %s\n", g_strerror(errno)); return 1;
    }
    keep_path = g_build_filename(g_get_user_runtime_dir(), "keep-awake", "bananui-alarm", NULL);
    const char *configured = g_getenv("BANANUI_ALARM_PLAYER");
    sound_command = g_strdup(configured ? configured : "exec aplay -q '" ALARM_TONE "'");
    loop = g_main_loop_new(NULL, FALSE);
    g_unix_fd_add(timer_fd, G_IO_IN, timer_ready, NULL);
    g_unix_fd_add(server, G_IO_IN, server_ready, NULL);
    g_unix_signal_add(SIGTERM, quit_daemon, NULL);
    g_unix_signal_add(SIGINT, quit_daemon, NULL);
    arm_timer();
    g_main_loop_run(loop);
    stop_ring(FALSE);
    if (ui_pid) kill(ui_pid, SIGTERM);
    wake_lock(FALSE);
    g_unlink(keep_path);
    g_unlink(socket_path);
    close(server); close(timer_fd); close(lock_fd);
    return 0;
}
