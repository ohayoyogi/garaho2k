#pragma once
#include <glib.h>

static inline gboolean
bsh_call_is_missed(gboolean incoming_observed, gboolean ever_active, gboolean posted)
{
  return incoming_observed && !ever_active && !posted;
}
