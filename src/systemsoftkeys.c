/* SPDX-License-Identifier: LGPL-3.0-or-later */
#include <bananui/systemsoftkeys.h>
#include "systemsoftkeys-private.h"
#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define LINE_LIMIT 4096
struct connection { char *app_id, *title, *last; int fd; };
static GHashTable *connections;

static void connection_free(gpointer data)
{
    struct connection *c = data;
    if (c->fd >= 0) close(c->fd);
    g_free(c->app_id); g_free(c->title); g_free(c->last); g_free(c);
}
void bSystemSoftkeysInit(bWindow *window, const char *app_id, const char *title)
{
    if (!app_id || !*app_id) return;
    if (!connections) connections = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, connection_free);
    struct connection *c = g_new0(struct connection, 1);
    c->fd = -1; c->app_id = g_strdup(app_id); c->title = g_strdup(title);
    g_hash_table_replace(connections, window, c);
}
void bSystemSoftkeysDestroy(bWindow *window)
{
    if (connections) g_hash_table_remove(connections, window);
}
static gboolean append_escaped(GString *out, const char *s)
{
    if (!s) return TRUE;
    if (!g_utf8_validate(s, -1, NULL)) return FALSE;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '\\': g_string_append(out, "\\\\"); break;
        case '\t': g_string_append(out, "\\t"); break;
        case '\n': g_string_append(out, "\\n"); break;
        case '\r': g_string_append(out, "\\r"); break;
        default: if (*p < 32 || *p == 127) return FALSE; g_string_append_c(out, *p); break;
        }
        if (out->len > LINE_LIMIT) return FALSE;
    }
    return TRUE;
}
static gboolean send_line(int fd, const char *data, size_t len)
{
    while (len) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return FALSE;
        data += n; len -= n;
    }
    return TRUE;
}
static gboolean open_connection(struct connection *c)
{
    const char *runtime = g_getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime || strpbrk(c->app_id, " \t\r\n") || !g_utf8_validate(c->app_id, -1, NULL)) return FALSE;
    g_autofree char *path = g_build_filename(runtime, "bananui-softkeys", NULL);
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof(addr.sun_path)) return FALSE;
    strcpy(addr.sun_path, path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return FALSE;
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) { close(fd); return FALSE; }
    g_autoptr(GString) hello = g_string_new("hello 1 ");
    g_string_append(hello, c->app_id);
    if (hello->len > LINE_LIMIT) { close(fd); return FALSE; }
    g_string_append_c(hello, '\n');
    if (c->title && *c->title) {
        g_autoptr(GString) title = g_string_new("title ");
        if (!append_escaped(title, c->title) || title->len > LINE_LIMIT) { close(fd); return FALSE; }
        g_string_append_c(title, '\n');
        g_string_append_len(hello, title->str, title->len);
    }
    if (!send_line(fd, hello->str, hello->len)) { close(fd); return FALSE; }
    c->fd = fd;
    return TRUE;
}

gboolean bSetSystemSoftkeys(bWindow *window, const char *tl, const char *tr,
                            const char *bl, const char *br)
{
    if (!connections || !window) return FALSE;
    struct connection *c = g_hash_table_lookup(connections, window);
    if (!c) return FALSE;
    const char *labels[] = { tl, tr, bl, br };
    g_autoptr(GString) line = g_string_new("labels ");
    for (int i = 0; i < 4; i++) {
        if (i) g_string_append_c(line, '\t');
        if (!append_escaped(line, labels[i])) return FALSE;
    }
    if (line->len > LINE_LIMIT) return FALSE;
    g_string_append_c(line, '\n');
    if (c->fd >= 0) {
        char byte;
        ssize_t n = recv(c->fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            close(c->fd); c->fd = -1; g_clear_pointer(&c->last, g_free);
        }
    }
    if (c->fd < 0 && !open_connection(c)) return FALSE;
    if (!g_strcmp0(c->last, line->str)) return TRUE;
    if (send_line(c->fd, line->str, line->len)) {
        g_free(c->last); c->last = g_strdup(line->str); return TRUE;
    }
    close(c->fd); c->fd = -1; g_clear_pointer(&c->last, g_free);
    return FALSE;
}
