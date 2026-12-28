#pragma once
#include <gio/gio.h>

typedef struct {
    const char *physical, *name, *alias, *label;
    gboolean standby;
} Shortcut;

#define SHORTCUT_COUNT 11
int shortcut_list(const Shortcut **rows);
char *shortcut_read(GKeyFile *file, const Shortcut *slot);
gboolean shortcut_save(const char *path, const Shortcut *slot, const char *value);
/* The values to choose from for a key set to current, and the row current is on. */
GPtrArray *shortcut_choices(const char *current, const char *const *app_ids, int *selected);
char *action_name(const char *value);
/* Whether an app can be offered on this phone (X-Bananui-Requires names a part). */
gboolean app_offered(GAppInfo *app);
