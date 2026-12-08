/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "softkey_protocol.h"
#include <string.h>

void softkey_client_clear(struct softkey_client *c)
{
    g_free(c->app_id); g_free(c->title);
    for (int i = 0; i < 4; i++) g_free(c->labels[i]);
    memset(c, 0, sizeof(*c));
}
static char *decode(const char *s)
{
    GString *out = g_string_new(NULL);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '\\') {
            p++;
            if (!*p) goto bad;
            switch (*p) {
            case '\\': g_string_append_c(out, '\\'); break;
            case 't': g_string_append_c(out, '\t'); break;
            case 'n': g_string_append_c(out, '\n'); break;
            case 'r': g_string_append_c(out, '\r'); break;
            default: goto bad;
            }
        } else {
            if (*p < 32 || *p == 127) goto bad;
            g_string_append_c(out, *p);
        }
    }
    if (!g_utf8_validate(out->str, out->len, NULL)) goto bad;
    return g_string_free(out, FALSE);
bad:
    g_string_free(out, TRUE); return NULL;
}
enum softkey_result softkey_parse(struct softkey_client *c, const char *line, guint64 *serial)
{
    if (strlen(line) > SOFTKEY_LINE_LIMIT || !g_utf8_validate(line, -1, NULL)) return SOFTKEY_BAD;
    if (!c->app_id) {
        if (!g_str_has_prefix(line, "hello 1 ") || !line[8]) return SOFTKEY_BAD;
        const char *id = line + 8;
        for (const unsigned char *p = (const unsigned char *)id; *p; p++)
            if (*p <= 32 || *p == 127) return SOFTKEY_BAD;
        c->app_id = g_strdup(id); c->updated = ++*serial;
        return SOFTKEY_OK;
    }
    if (!strcmp(line, "bye")) return SOFTKEY_BYE;
    if (!strcmp(line, "clear")) {
        for (int i = 0; i < 4; i++) g_clear_pointer(&c->labels[i], g_free);
        c->updated = ++*serial; return SOFTKEY_OK;
    }
    if (g_str_has_prefix(line, "title ")) {
        char *title = decode(line + 6);
        if (!title) return SOFTKEY_BAD;
        g_free(c->title); c->title = title; c->updated = ++*serial; return SOFTKEY_OK;
    }
    if (g_str_has_prefix(line, "labels ")) {
        g_auto(GStrv) fields = g_strsplit(line + 7, "\t", -1);
        if (g_strv_length(fields) != 4) return SOFTKEY_BAD;
        char *decoded[4] = { NULL };
        for (int i = 0; i < 4; i++) {
            decoded[i] = decode(fields[i]);
            if (!decoded[i]) {
                for (int j = 0; j < 4; j++) g_free(decoded[j]);
                return SOFTKEY_BAD;
            }
        }
        for (int i = 0; i < 4; i++) { g_free(c->labels[i]); c->labels[i] = decoded[i]; }
        c->updated = ++*serial; return SOFTKEY_OK;
    }
    return SOFTKEY_BAD;
}
const struct softkey_client *softkey_select(GList *clients, const char *app_id, const char *title)
{
    const struct softkey_client *best = NULL;
    gboolean match = FALSE;
    if (!app_id) return NULL;
    for (GList *l = clients; l; l = l->next) {
        const struct softkey_client *c = l->data;
        if (g_strcmp0(c->app_id, app_id)) continue;
        gboolean exact = title && c->title && !strcmp(title, c->title);
        if (!best || (exact && !match) || (exact == match && c->updated > best->updated)) {
            best = c; match = exact;
        }
    }
    return best;
}
