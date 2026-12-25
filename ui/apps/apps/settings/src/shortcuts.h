#pragma once
#include <glib.h>

typedef struct {
    const char *physical, *name, *alias, *label;
    gboolean standby;
} Shortcut;

#define SHORTCUT_COUNT 11
int shortcut_list(const Shortcut **rows);
char *shortcut_read(GKeyFile *file, const Shortcut *slot);
gboolean shortcut_save(const char *path, const Shortcut *slot, const char *value);
extern const char *const shortcut_actions[5];
char *action_name(const char *value);
