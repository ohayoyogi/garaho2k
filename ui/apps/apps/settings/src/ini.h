#pragma once
#include <glib.h>
gboolean ini_set(const char *path, const char *group, const char *key, const char *value, GError **error);
gboolean ini_set_many(const char *path, const char *group, const char *const *keys, const char *const *values, gsize count, GError **error);
gboolean ini_set_shortcut(const char *path, const char *name, const char *alias, const char *value, GError **error);
/* Read/write a literal APN assignment without evaluating shell syntax. */
char *defaults_get_apn(const char *path, const char *old_path, const char *shipped_path, GError **error);
gboolean defaults_set_apn(const char *path, const char *value, GError **error);
gboolean defaults_save_apn(const char *path, const char *value, GError **error);
