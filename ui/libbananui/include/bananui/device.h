/* SPDX-License-Identifier: LGPL-3.0-or-later */
#ifndef BANANUI_DEVICE_H
#define BANANUI_DEVICE_H
#include <glib.h>
G_BEGIN_DECLS
typedef struct bDevice bDevice;
typedef enum {
 B_DEVICE_SOFT_LEFT, B_DEVICE_SOFT_RIGHT, B_DEVICE_MAIL, B_DEVICE_BROWSER,
 B_DEVICE_USER1, B_DEVICE_USER2, B_DEVICE_USER3, B_DEVICE_SIDE, B_DEVICE_CLEAR,
 B_DEVICE_CALL, B_DEVICE_END, B_DEVICE_OK, B_DEVICE_UP, B_DEVICE_DOWN,
 B_DEVICE_LEFT, B_DEVICE_RIGHT, B_DEVICE_STAR, B_DEVICE_POUND,
 B_DEVICE_0, B_DEVICE_1, B_DEVICE_2, B_DEVICE_3, B_DEVICE_4,
 B_DEVICE_5, B_DEVICE_6, B_DEVICE_7, B_DEVICE_8, B_DEVICE_9,
 B_DEVICE_ROLE_COUNT, B_DEVICE_NONE = -1
} bDeviceRole;
/* The singleton and its strings remain valid for the lifetime of the process. */
const bDevice *bDeviceGet(void);
const char *bDeviceGetString(const char *group, const char *key);
bDeviceRole bDeviceKeyRole(unsigned int code);
gboolean bDeviceRoleMatches(bDeviceRole role, unsigned int code);
/* Whether the profile says the phone lacks a part ([parts] NAME=false). A profile that
 * does not mention the part hides nothing. Inline, so that it adds no symbol. */
static inline gboolean bDeviceLacks(const char *part)
{
 return part && !g_strcmp0(bDeviceGetString("parts", part), "false");
}
G_END_DECLS
#endif
