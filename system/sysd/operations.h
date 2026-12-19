/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdbool.h>
#include <sys/types.h>

#define REQUEST_MAX 128
#define CONTROL_SOCKET "/run/bananui-sys/control"

extern const char *root;
extern gid_t ui_gid;

bool rooted_path(char *out, size_t size, const char *path);
bool wake_write(const char *name, bool hold);
bool airplane_set(bool block);
bool dhcp_renew(void);
const char *touchpad_set(bool off);
bool apn_set(const char *value);
bool led_grant(void);
