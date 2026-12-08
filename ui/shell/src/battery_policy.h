#pragma once
#include <glib.h>
typedef struct {
  gboolean warned15, warned5, pending, requested;
  gint64 first_low;
  gboolean have_first;
} BshBatteryPolicy;
enum { BSH_BATTERY_WARN15 = 1, BSH_BATTERY_WARN5 = 2,
       BSH_BATTERY_START = 4, BSH_BATTERY_CANCEL = 8 };
guint bsh_battery_policy_sample(BshBatteryPolicy *s, int capacity, gboolean charging,
                                gboolean enabled, int threshold, gint64 now);
