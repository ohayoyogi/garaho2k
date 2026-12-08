/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "alarm.h"
#include <gio/gio.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <string.h>

gint64 alarm_next(Alarm *alarm, time_t now)
{
    struct tm local;
    localtime_r(&now, &local);
    /* mktime applies the local timezone and daylight-saving transitions. */
    for (int day = 0; day < 4; day++) {
        struct tm candidate = local;
        candidate.tm_mday += day;
        candidate.tm_hour = alarm->hour;
        candidate.tm_min = alarm->minute;
        candidate.tm_sec = 0;
        candidate.tm_isdst = -1;
        time_t next = mktime(&candidate);
        char date[16];
        strftime(date, sizeof(date), "%Y-%m-%d", &candidate);
        if (next > now && strcmp(date, alarm->last_day)) return next;
    }
    return 0;
}

void alarm_recalculate(AlarmStore *store, time_t now)
{
    tzset();
    for (guint i = 0; i < store->count; i++)
        store->alarms[i].next = store->alarms[i].enabled ? alarm_next(&store->alarms[i], now) : 0;
}

GKeyFile *alarm_encode(const AlarmStore *store)
{
    GKeyFile *f = g_key_file_new();
    g_key_file_set_integer(f, "State", "serial", store->serial);
    g_key_file_set_int64(f, "State", "snooze", store->snooze);
    for (guint i = 0; i < store->count; i++) {
        const Alarm *a = &store->alarms[i];
        char group[32];
        g_snprintf(group, sizeof(group), "Alarm %u", a->id);
        g_key_file_set_integer(f, group, "hour", a->hour);
        g_key_file_set_integer(f, group, "minute", a->minute);
        g_key_file_set_boolean(f, group, "enabled", a->enabled);
        g_key_file_set_boolean(f, group, "daily", a->daily);
        g_key_file_set_int64(f, group, "next", a->next);
        g_key_file_set_string(f, group, "last-day", a->last_day);
    }
    return f;
}

gboolean alarm_decode(AlarmStore *store, GKeyFile *f, GError **error)
{
    AlarmStore result = {0};
    g_auto(GStrv) groups = g_key_file_get_groups(f, NULL);
    result.serial = MAX(0, g_key_file_get_integer(f, "State", "serial", NULL));
    result.snooze = g_key_file_get_int64(f, "State", "snooze", NULL);
    for (guint i = 0; groups[i]; i++) {
        if (!g_str_has_prefix(groups[i], "Alarm ")) continue;
        const char *g = groups[i];
        char *end;
        guint64 id = g_ascii_strtoull(g + 6, &end, 10);
        if (*end || !id || id > G_MAXINT || result.count == ALARM_LIMIT) goto invalid;
        Alarm *a = &result.alarms[result.count++];
        a->id = id;
        result.serial = MAX(result.serial, a->id);
        GError *err = NULL;
        a->hour = g_key_file_get_integer(f, g, "hour", &err);
        if (err) { g_clear_error(&err); goto invalid; }
        a->minute = g_key_file_get_integer(f, g, "minute", &err);
        if (err) { g_clear_error(&err); goto invalid; }
        a->enabled = g_key_file_get_boolean(f, g, "enabled", &err);
        if (err) { g_clear_error(&err); goto invalid; }
        a->daily = g_key_file_get_boolean(f, g, "daily", &err);
        if (err) { g_clear_error(&err); goto invalid; }
        if (a->hour < 0 || a->hour > 23 || a->minute < 0 || a->minute > 59) goto invalid;
        a->next = g_key_file_get_int64(f, g, "next", NULL);
        g_autofree char *last = g_key_file_get_string(f, g, "last-day", NULL);
        g_strlcpy(a->last_day, last ? last : "", sizeof(a->last_day));
    }
    *store = result;
    return TRUE;
invalid:
    g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL, "アラームの保存形式が不正です");
    return FALSE;
}

gboolean alarm_load(AlarmStore *store, const char *path, GError **error)
{
    g_autoptr(GKeyFile) f = g_key_file_new();
    if (!g_file_test(path, G_FILE_TEST_EXISTS)) return TRUE;
    return g_key_file_load_from_file(f, path, G_KEY_FILE_NONE, error) && alarm_decode(store, f, error);
}

gboolean alarm_save(const AlarmStore *store, const char *path, GError **error)
{
    g_autofree char *dir = g_path_get_dirname(path);
    if (g_mkdir_with_parents(dir, 0700) < 0) {
        g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno), "保存先を作成できません: %s", g_strerror(errno));
        return FALSE;
    }
    g_autoptr(GKeyFile) f = alarm_encode(store);
    gsize len;
    g_autofree char *data = g_key_file_to_data(f, &len, NULL);
    /* GLib fsyncs the new file and renames it atomically in the same directory. */
    return g_file_set_contents_full(path, data, len,
        G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600, error);
}

char *alarm_socket_path(void)
{
    const char *override = g_getenv("BANANUI_ALARM_SOCKET");
    return override ? g_strdup(override) : g_build_filename(g_get_user_runtime_dir(), "bananui-alarm.sock", NULL);
}

char *alarm_request(const char *request, GError **error)
{
    g_autofree char *path = alarm_socket_path();
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    if (strlen(path) >= sizeof(address.sun_path)) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "接続先が長すぎます");
        return NULL;
    }
    g_strlcpy(address.sun_path, path, sizeof(address.sun_path));
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    struct timeval timeout = {.tv_sec = 2};
    if (fd >= 0) {
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    }
    char *reply = g_malloc(ALARM_PACKET);
    if (fd < 0 || connect(fd, (void *)&address, sizeof(address)) < 0 ||
        send(fd, request, strlen(request), MSG_NOSIGNAL) < 0) goto fail;
    ssize_t count = recv(fd, reply, ALARM_PACKET - 1, 0);
    if (count <= 0) goto fail;
    close(fd);
    reply[count] = 0;
    if (g_str_has_prefix(reply, "ERROR ")) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, reply + 6);
        g_free(reply);
        return NULL;
    }
    return reply;
fail:
    g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "アラーム常駐処理に接続できません: %s", g_strerror(errno));
    if (fd >= 0) close(fd);
    g_free(reply);
    return NULL;
}
