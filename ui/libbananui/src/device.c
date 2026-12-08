/* SPDX-License-Identifier: LGPL-3.0-or-later */
#include <bananui/device.h>
#include <string.h>
#include "device_key_names.h"

struct bDevice { GKeyFile *values; GArray *keys[B_DEVICE_ROLE_COUNT]; };
static const char *const roles[] = { "soft-left", "soft-right", "mail", "browser",
 "user1", "user2", "user3", "side", "clear", "call", "end", "ok", "up", "down",
 "left", "right", "star", "pound", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
static const char *const defaults[] = { "KEY_F1", "KEY_F2", "KEY_F3", "KEY_F4",
 "KEY_F5", "KEY_F6", "KEY_F7", "", "KEY_BACKSPACE", "KEY_PICKUP_PHONE",
 "KEY_HANGUP_PHONE,KEY_END,KEY_POWER", "KEY_ENTER,KEY_KPENTER,KEY_OK", "KEY_UP", "KEY_DOWN",
 "KEY_LEFT", "KEY_RIGHT", "KEY_NUMERIC_STAR,KEY_KPASTERISK", "KEY_NUMERIC_POUND",
 "KEY_0,KEY_NUMERIC_0", "KEY_1,KEY_NUMERIC_1", "KEY_2,KEY_NUMERIC_2", "KEY_3,KEY_NUMERIC_3",
 "KEY_4,KEY_NUMERIC_4", "KEY_5,KEY_NUMERIC_5", "KEY_6,KEY_NUMERIC_6", "KEY_7,KEY_NUMERIC_7",
 "KEY_8,KEY_NUMERIC_8", "KEY_9,KEY_NUMERIC_9" };
static void overlay(GKeyFile *dest, const char *path)
{
 GKeyFile *src = g_key_file_new();
 if (g_key_file_load_from_file(src, path, G_KEY_FILE_NONE, NULL)) {
  gsize n; g_auto(GStrv) groups = g_key_file_get_groups(src, &n);
  for (gsize i = 0; i < n; i++) {
   gsize m; g_auto(GStrv) keys = g_key_file_get_keys(src, groups[i], &m, NULL);
   for (gsize j = 0; j < m; j++) {
    g_autofree char *v = g_key_file_get_value(src, groups[i], keys[j], NULL);
    if (v) g_key_file_set_value(dest, groups[i], keys[j], v);
   }
  }
 }
 g_key_file_unref(src);
}
static char *find_profile(const char *name, const char *const *dirs)
{
 for (guint i = 0; dirs[i]; i++) {
  char *path = g_strdup_printf("%s/bananui/devices/%s.ini", dirs[i], name);
  if (g_file_test(path, G_FILE_TEST_IS_REGULAR)) return path;
  g_free(path);
 }
 return NULL;
}
static bDevice *load_device(const char *explicit, const char *compatible,
                            const char *override, const char *const *dirs)
{
 bDevice *d = g_new0(bDevice, 1); d->values = g_key_file_new();
 for (guint i = 0; i < B_DEVICE_ROLE_COUNT; i++) g_key_file_set_string(d->values, "keys", roles[i], defaults[i]);
 g_key_file_set_string(d->values, "network", "wifi", "wlan0");
 g_key_file_set_string(d->values, "network", "qmux", "/dev/wwan0qmi0");
 g_key_file_set_string(d->values, "display", "subdisplay", "false");
 if (explicit && *explicit) overlay(d->values, explicit);
 else {
  g_autofree char *contents = NULL, *base = NULL; gsize len = 0;
  if (g_file_get_contents(compatible, &contents, &len, NULL)) {
   for (gsize pos = 0; pos < len;) {
    gsize n = strnlen(contents + pos, len - pos);
    if (n == len - pos) break;
    if (n && !strchr(contents + pos, '/')) base = find_profile(contents + pos, dirs);
    if (base) break;
    pos += n + 1;
   }
  }
  if (!base) base = find_profile("generic", dirs);
  if (base) overlay(d->values, base);
  overlay(d->values, override);
 }
 for (guint i = 0; i < B_DEVICE_ROLE_COUNT; i++) {
  d->keys[i] = g_array_new(FALSE, FALSE, sizeof(unsigned int));
  g_autofree char *value = g_key_file_get_string(d->values, "keys", roles[i], NULL);
  g_auto(GStrv) parts = g_strsplit(value ? value : "", ",", -1);
  for (guint j = 0; parts[j]; j++) {
   const char *name = g_strstrip(parts[j]);
   for (guint k = 0; k < G_N_ELEMENTS(im_input_key_names); k++)
    if (g_str_equal(name, im_input_key_names[k].name)) {
     unsigned int code = im_input_key_names[k].code;
     g_array_append_val(d->keys[i], code); break;
    }
  }
 }
 return d;
}
static gpointer create_device(gpointer unused)
{
 return load_device(g_getenv("BANANUI_DEVICE_PROFILE"), "/proc/device-tree/compatible",
                    "/etc/bananui/device.ini", g_get_system_data_dirs());
}
const bDevice *bDeviceGet(void) { static GOnce once = G_ONCE_INIT; return g_once(&once, create_device, NULL); }
const char *bDeviceGetString(const char *group, const char *key)
{
 /* Interning makes returned values stable and avoids exposing ownership. */
 const bDevice *d = bDeviceGet();
 g_autofree char *v = g_key_file_get_string(d->values, group, key, NULL);
 return v ? g_intern_string(v) : NULL;
}
gboolean bDeviceRoleMatches(bDeviceRole role, unsigned int code)
{
 const bDevice *d = bDeviceGet();
 if (role < 0 || role >= B_DEVICE_ROLE_COUNT) return FALSE;
 for (guint i = 0; i < d->keys[role]->len; i++) if (g_array_index(d->keys[role], unsigned int, i) == code) return TRUE;
 return FALSE;
}
bDeviceRole bDeviceKeyRole(unsigned int code)
{
 for (int i = 0; i < B_DEVICE_ROLE_COUNT; i++) if (bDeviceRoleMatches(i, code)) return i;
 return B_DEVICE_NONE;
}
