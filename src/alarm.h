/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <glib.h>
#include <time.h>
#define ALARM_LIMIT 64
#define ALARM_PACKET 32768

typedef struct {
    guint id;
    int hour, minute;
    gboolean enabled, daily;
    gint64 next;
    char last_day[16];
} Alarm;

typedef struct {
    Alarm alarms[ALARM_LIMIT];
    guint count, serial;
    gint64 snooze;
} AlarmStore;

gint64 alarm_next(Alarm *alarm, time_t now);
void alarm_recalculate(AlarmStore *store, time_t now);
GKeyFile *alarm_encode(const AlarmStore *store);
gboolean alarm_decode(AlarmStore *store, GKeyFile *file, GError **error);
gboolean alarm_load(AlarmStore *store, const char *path, GError **error);
gboolean alarm_save(const AlarmStore *store, const char *path, GError **error);
char *alarm_socket_path(void);
char *alarm_request(const char *request, GError **error);
