/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "wifi.h"
#include "../../../../../system/sysd/client.h"

static const char digits[] = "0123456789abcdef";
static const char *const security[] = { "open", "psk", "sae", "eap", "wep" };
static const char *const states[] = {
    "DISCONNECTED", "INACTIVE", "INTERFACE_DISABLED", "SCANNING",
    "AUTHENTICATING", "ASSOCIATING", "ASSOCIATED", "4WAY_HANDSHAKE",
    "GROUP_HANDSHAKE", "COMPLETED", NULL
};

gboolean wifi_available(void)
{
    const char *dir = g_getenv("BANANUI_SYS_DIR");
    return geteuid() != 0 || (dir && *dir);
}

gboolean wifi_key_valid(const char *key)
{
    size_t n = strlen(key);
    if (n < 8 || n > 63) return FALSE;
    for (size_t i = 0; i < n; i++)
        if (key[i] < 0x20 || key[i] > 0x7e) return FALSE;
    return TRUE;
}

static gboolean ssid_valid(const char *hex)
{
    size_t n = strlen(hex);
    return n >= 2 && n <= 64 && !(n % 2) && strspn(hex, digits) == n;
}

static gboolean parse_number(const char *s, int lo, int hi, int *out)
{
    const char *number = lo < 0 && *s == '-' ? s + 1 : s;
    if (!*number || number[strspn(number, "0123456789")]) return FALSE;
    gint64 value = g_ascii_strtoll(s, NULL, 10);
    if (value < lo || value > hi) return FALSE;
    *out = value;
    return TRUE;
}

gboolean wifi_parse_current(const char *message, WifiReply *reply)
{
    g_auto(GStrv) fields = g_strsplit(message, " ", 0);
    if (g_strv_length(fields) != 4 || strcmp(fields[0], "ok") ||
        !g_strv_contains(states, fields[1])) return FALSE;
    if (strcmp(fields[3], "-") && !ssid_valid(fields[3])) return FALSE;
    if (!parse_number(fields[2], -200, 100, &reply->current.signal)) return FALSE;
    g_strlcpy(reply->state, fields[1], sizeof reply->state);
    g_strlcpy(reply->current.ssid, fields[3], sizeof reply->current.ssid);
    return TRUE;
}

gboolean wifi_parse_entry(const char *message, gboolean saved, WifiEntry *entry)
{
    g_auto(GStrv) fields = g_strsplit(message, " ", 0);
    if (g_strv_length(fields) != 4 || strcmp(fields[0], "ok") || !ssid_valid(fields[3]))
        return FALSE;

    WifiEntry parsed = {0};
    if (saved) {
        if (!parse_number(fields[1], 0, G_MAXINT, &parsed.id)) return FALSE;
        parsed.current = !strcmp(fields[2], "current");
        parsed.disabled = !strcmp(fields[2], "disabled");
        if (!parsed.current && !parsed.disabled && strcmp(fields[2], "-")) return FALSE;
    } else {
        if (!parse_number(fields[1], -200, 100, &parsed.signal)) return FALSE;
        for (unsigned i = 0; i < G_N_ELEMENTS(security); i++)
            if (!strcmp(security[i], fields[2])) {
                parsed.security = i;
                goto valid;
            }
        return FALSE;
    }
valid:
    g_strlcpy(parsed.ssid, fields[3], sizeof parsed.ssid);
    *entry = parsed;
    return TRUE;
}

void wifi_mark_saved(WifiReply *results, const WifiReply *saved)
{
    for (unsigned i = 0; i < results->count; i++) {
        WifiEntry *row = &results->rows[i];
        for (unsigned j = 0; j < saved->count; j++) {
            const WifiEntry *network = &saved->rows[j];
            if (strcmp(row->ssid, network->ssid)) continue;
            /* Prefer the network in use if the same SSID is saved more than once. */
            if (!row->saved || network->current) {
                row->saved = TRUE;
                row->id = network->id;
                row->current = network->current;
            }
        }
    }
}

char *wifi_ssid_label(const char *hex)
{
    if (!ssid_valid(hex)) return g_strdup("未取得");

    gsize length = strlen(hex) / 2;
    char raw[33];
    for (gsize i = 0; i < length; i++)
        raw[i] = g_ascii_xdigit_value(hex[2 * i]) * 16 + g_ascii_xdigit_value(hex[2 * i + 1]);
    raw[length] = '\0';
    if (!g_utf8_validate(raw, length, NULL)) return g_strdup(hex);
    for (const char *p = raw; *p; p = g_utf8_next_char(p))
        if (g_unichar_iscntrl(g_utf8_get_char(p))) return g_strdup(hex);
    return g_strdup(raw);
}

const char *wifi_signal_label(int rssi)
{
    if (rssi >= -60) return "強";
    if (rssi >= -75) return "中";
    return "弱";
}

const char *wifi_state_label(const char *state)
{
    if (!*state) return "取得できません";
    if (!strcmp(state, "COMPLETED")) return "接続中";
    if (!strcmp(state, "DISCONNECTED") || !strcmp(state, "INACTIVE") ||
        !strcmp(state, "INTERFACE_DISABLED")) return "切断";
    if (!strcmp(state, "SCANNING")) return "検索中";
    return "接続処理中";
}

#define WIFI_READ_TIMEOUT 1500

static WifiResult read_list(int fd, gboolean saved, WifiReply *reply)
{
    char message[SYSD_REPLY_MAX + 1], request[32];
    int count;
    if (sysd_exchange(fd, saved ? "wifi-networks" : "wifi-results", message, WIFI_READ_TIMEOUT) ||
        strncmp(message, "ok ", 3) || !parse_number(message + 3, 0, WIFI_MAX_ROWS, &count))
        return WIFI_FAILED;
    for (int i = 0; i < count; i++) {
        snprintf(request, sizeof request, "wifi-%s %d", saved ? "network" : "result", i);
        if (sysd_exchange(fd, request, message, WIFI_READ_TIMEOUT) ||
            !wifi_parse_entry(message, saved, &reply->rows[i])) return WIFI_FAILED;
    }
    reply->count = count;
    return WIFI_OK;
}

static void encode(const char *s, size_t n, char *hex)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = s[i];
        hex[2 * i] = digits[c >> 4];
        hex[2 * i + 1] = digits[c & 15];
    }
    hex[2 * n] = '\0';
}

/* Run on a worker. The daemon may need time to write SAVE_CONFIG. */
static WifiResult add(int fd, const WifiEntry *entry, char *key)
{
    const char *command = entry->security == WIFI_SAE ? "wifi-add-sae" : "wifi-add";
    char request[SYSD_REQUEST_MAX + 1], message[SYSD_REPLY_MAX + 1];
    if (!ssid_valid(entry->ssid) || (key && !wifi_key_valid(key))) return WIFI_FAILED;
    int n = snprintf(request, sizeof request, "%s %s ", command, entry->ssid);
    WifiResult result = WIFI_FAILED;
    if (key) {
        size_t length = strlen(key);
        encode(key, length, request + n);
        explicit_bzero(key, length);
    } else {
        strcpy(request + n, "-");
    }
    int sent = sysd_send(fd, request);
    explicit_bzero(request, sizeof request);
    int id;
    if (sent == 0 && sysd_wait_reply(fd, message, 6500) == 0) {
        if (!strcmp(message, "err busy")) result = WIFI_BUSY;
        else if (!strncmp(message, "ok ", 3) && parse_number(message + 3, 0, G_MAXINT, &id))
            result = WIFI_OK;
    }
    return result;
}

void wifi_execute(WifiAction action, const WifiEntry *entry, char *key, WifiReply *reply)
{
    *reply = (WifiReply) { .result = WIFI_FAILED };
    if (!wifi_available()) return;
    int fd = sysd_connect();
    if (fd < 0) return;

    char message[SYSD_REPLY_MAX + 1], request[32];
    switch (action) {
    case WIFI_CURRENT:
        if (!sysd_exchange(fd, "wifi-current", message, WIFI_READ_TIMEOUT) &&
            wifi_parse_current(message, reply)) reply->result = WIFI_OK;
        break;
    case WIFI_SCAN:
        if (!sysd_exchange(fd, "wifi-scan", message, WIFI_READ_TIMEOUT)) {
            if (!strcmp(message, "ok")) reply->result = WIFI_OK;
            if (!strcmp(message, "err busy")) reply->result = WIFI_BUSY;
        }
        break;
    case WIFI_RESULTS:
    case WIFI_SAVED:
        reply->result = read_list(fd, action == WIFI_SAVED, reply);
        if (action == WIFI_RESULTS && reply->result == WIFI_OK) {
            /* Without the saved list the rows are only shown as unsaved. */
            g_autofree WifiReply *saved = g_new0(WifiReply, 1);
            if (read_list(fd, TRUE, saved) == WIFI_OK) wifi_mark_saved(reply, saved);
        }
        break;
    case WIFI_ADD:
        reply->result = add(fd, entry, key);
        break;
    case WIFI_SELECT:
    case WIFI_REMOVE:
        if (entry->id < 0) break;
        snprintf(request, sizeof request, "wifi-%s %d",
                 action == WIFI_SELECT ? "select" : "remove", entry->id);
        if (!sysd_exchange(fd, request, message, 6500)) {
            if (!strcmp(message, "ok")) reply->result = WIFI_OK;
            if (!strcmp(message, "err busy")) reply->result = WIFI_BUSY;
        }
        break;
    }
    close(fd);
}
