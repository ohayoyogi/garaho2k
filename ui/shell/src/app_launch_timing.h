#pragma once
#include <glib.h>

/* Allow slow cold starts, but eventually release a launch that never maps. */
static inline gboolean bsh_app_launch_should_fail(gint64 now, gint64 started_at, gint64 exited_at)
{
    return now - started_at >= 30 * G_USEC_PER_SEC ||
           (exited_at && now - exited_at >= 200 * 1000);
}
