#pragma once
#include <glib.h>
const char *bsh_cellular_icon(gboolean airplane, int signal, gboolean has_operator,
                              gboolean data_active, const char *technology);
