#include "battery_policy.h"
guint
bsh_battery_policy_sample(BshBatteryPolicy *s, int capacity, gboolean charging,
                          gboolean enabled, int threshold, gint64 now)
{
  guint actions = 0;
  if (charging) s->warned15 = s->warned5 = FALSE;
  if (capacity < 0 || charging || !enabled || capacity > threshold) {
    if (s->pending) actions |= BSH_BATTERY_CANCEL;
    s->pending = s->have_first = s->requested = FALSE;
  }
  if (capacity < 0 || charging) return actions;
  if (capacity >= 18) s->warned15 = FALSE;
  if (capacity >= 8) s->warned5 = FALSE;
  if (capacity <= 15 && !s->warned15) { s->warned15 = TRUE; actions |= BSH_BATTERY_WARN15; }
  if (capacity <= 5 && !s->warned5) { s->warned5 = TRUE; actions |= BSH_BATTERY_WARN5; }
  if (enabled && capacity <= threshold && !s->pending && !s->requested) {
    if (!s->have_first) { s->have_first = TRUE; s->first_low = now; }
    else if (now - s->first_low >= 30 * G_USEC_PER_SEC) {
      s->pending = TRUE;
      actions |= BSH_BATTERY_START;
    }
  }
  return actions;
}
