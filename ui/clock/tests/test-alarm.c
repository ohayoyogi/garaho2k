/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "alarm.h"
#include <glib/gstdio.h>

static time_t date(int year, int month, int day, int hour, int minute)
{
    struct tm local = {.tm_year = year - 1900, .tm_mon = month - 1,
        .tm_mday = day, .tm_hour = hour, .tm_min = minute, .tm_isdst = -1};
    return mktime(&local);
}

static void schedule(void)
{
    g_setenv("TZ", "Asia/Tokyo", TRUE); tzset();
    Alarm a = {.hour = 7, .minute = 30, .enabled = TRUE, .daily = TRUE};
    g_assert_cmpint(alarm_next(&a, date(2026, 11, 15, 7, 29)), ==, date(2026, 11, 15, 7, 30));
    g_assert_cmpint(alarm_next(&a, date(2026, 11, 15, 7, 30)), ==, date(2026, 11, 16, 7, 30));
    g_strlcpy(a.last_day, "2026-11-15", sizeof(a.last_day));
    /* Moving the wall clock backwards must not ring the same daily alarm twice. */
    g_assert_cmpint(alarm_next(&a, date(2026, 11, 15, 6, 0)), ==, date(2026, 11, 16, 7, 30));
    g_assert_cmpint(alarm_next(&a, date(2026, 12, 31, 23, 59)), ==, date(2027, 1, 1, 7, 30));
    AlarmStore store = {.count = 1, .alarms = {a}};
    alarm_recalculate(&store, date(2026, 11, 17, 9, 0));
    g_assert_cmpint(store.alarms[0].next, ==, date(2026, 11, 18, 7, 30));
    store.alarms[0].enabled = FALSE;
    alarm_recalculate(&store, date(2026, 11, 17, 9, 0));
    g_assert_cmpint(store.alarms[0].next, ==, 0);
}

static void persistence(void)
{
    g_autofree char *dir = g_dir_make_tmp("alarm-test-XXXXXX", NULL);
    g_autofree char *path = g_build_filename(dir, "alarms.ini", NULL);
    AlarmStore store = {.count = 1, .serial = 8, .snooze = 1800000000,
        .alarms = {{.id = 8, .hour = 6, .minute = 15, .enabled = TRUE, .daily = TRUE, .last_day = "2026-11-15"}}};
    GError *error = NULL;
    g_assert_true(alarm_save(&store, path, &error));
    g_assert_no_error(error);
    AlarmStore loaded = {0};
    g_assert_true(alarm_load(&loaded, path, &error));
    g_assert_no_error(error);
    g_assert_cmpuint(loaded.count, ==, 1);
    g_assert_cmpuint(loaded.serial, ==, 8);
    g_assert_cmpint(loaded.snooze, ==, store.snooze);
    g_assert_cmpint(loaded.alarms[0].hour, ==, 6);
    g_assert_cmpstr(loaded.alarms[0].last_day, ==, "2026-11-15");
    g_autoptr(GKeyFile) invalid = alarm_encode(&store);
    g_key_file_set_integer(invalid, "Alarm 8", "hour", 24);
    g_assert_false(alarm_decode(&loaded, invalid, &error));
    g_clear_error(&error);
    g_assert_cmpint(loaded.alarms[0].hour, ==, 6);
    g_unlink(path); g_rmdir(dir);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/alarm/schedule", schedule);
    g_test_add_func("/alarm/persistence", persistence);
    return g_test_run();
}
