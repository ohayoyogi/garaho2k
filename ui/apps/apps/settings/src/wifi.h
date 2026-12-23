/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <glib.h>

#define WIFI_MAX_ROWS 24

typedef enum { WIFI_CURRENT, WIFI_SCAN, WIFI_RESULTS, WIFI_SAVED, WIFI_ADD, WIFI_SELECT, WIFI_REMOVE } WifiAction;
typedef enum { WIFI_OK, WIFI_FAILED, WIFI_BUSY } WifiResult;
typedef enum { WIFI_OPEN, WIFI_PSK, WIFI_SAE, WIFI_EAP, WIFI_WEP } WifiSecurity;

typedef struct {
    char ssid[65];
    int signal, id;
    WifiSecurity security;
    /* Scan rows: saved is set (and id is the saved network's) when the SSID is saved. */
    gboolean current, disabled, saved;
} WifiEntry;

typedef struct {
    WifiResult result;
    char state[24];
    WifiEntry current;
    WifiEntry rows[WIFI_MAX_ROWS];
    unsigned count;
} WifiReply;

gboolean wifi_available(void);
gboolean wifi_key_valid(const char *key);
gboolean wifi_parse_current(const char *message, WifiReply *reply);
gboolean wifi_parse_entry(const char *message, gboolean saved, WifiEntry *entry);
void wifi_mark_saved(WifiReply *results, const WifiReply *saved);
char *wifi_ssid_label(const char *hex);
const char *wifi_signal_label(int rssi);
const char *wifi_state_label(const char *state);
void wifi_execute(WifiAction action, const WifiEntry *entry, char *key, WifiReply *reply);
