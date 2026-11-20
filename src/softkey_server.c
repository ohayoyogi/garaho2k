/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include <gio/gio.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include "softkey_protocol.h"
#include "softkey_server.h"

struct softkey_server {
    int fd;
    GList *peers;
    guint64 serial;
    char *app_id, *title;
    softkey_update_func update;
    void *data;
};
struct peer {
    /* First member: the selection code accepts a list of client pointers. */
    struct softkey_client client;
    struct softkey_server *server;
    GString *buffer;
    int fd;
};
void softkey_server_refresh(struct softkey_server *s)
{
    if (!s) return;
    const struct softkey_client *c = softkey_select(s->peers, s->app_id, s->title);
    const char *empty[4] = { NULL };
    const char *const *labels = c ? (const char *const *)c->labels : empty;
    s->update(labels, s->data);
}
void softkey_server_focus(struct softkey_server *s, const char *app_id, const char *title)
{
    if (!s) return;
    if (!g_strcmp0(s->app_id, app_id) && !g_strcmp0(s->title, title)) return;
    g_free(s->app_id); s->app_id = g_strdup(app_id);
    g_free(s->title); s->title = g_strdup(title);
    softkey_server_refresh(s);
}
static gboolean peer_remove(struct peer *p)
{
    struct softkey_server *s = p->server;
    s->peers = g_list_remove(s->peers, p);
    close(p->fd); g_string_free(p->buffer, TRUE);
    softkey_client_clear(&p->client); g_free(p);
    softkey_server_refresh(s);
    return G_SOURCE_REMOVE;
}
static gboolean peer_ready(gint fd, GIOCondition condition, gpointer data)
{
    struct peer *p = data;
    char buf[1024];
    if (condition & G_IO_IN) {
        for (;;) {
            ssize_t n = recv(fd, buf, sizeof(buf), 0);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (n <= 0) return peer_remove(p);
            for (ssize_t i = 0; i < n; i++) {
                if (!buf[i]) return peer_remove(p);
                if (buf[i] == '\n') {
                    enum softkey_result result = softkey_parse(&p->client, p->buffer->str, &p->server->serial);
                    if (result != SOFTKEY_OK) return peer_remove(p);
                    g_string_truncate(p->buffer, 0);
                    softkey_server_refresh(p->server);
                } else {
                    if (p->buffer->len >= SOFTKEY_LINE_LIMIT) return peer_remove(p);
                    g_string_append_c(p->buffer, buf[i]);
                }
            }
        }
    }
    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) return peer_remove(p);
    return G_SOURCE_CONTINUE;
}
static gboolean listener_ready(gint fd, GIOCondition condition, gpointer data)
{
    struct softkey_server *s = data;
    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) return G_SOURCE_REMOVE;
    for (;;) {
        int client = accept4(fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (client < 0 && errno == EINTR) continue;
        if (client < 0) break;
        if (g_list_length(s->peers) >= 64) { close(client); continue; }
        struct peer *p = g_new0(struct peer, 1);
        p->fd = client; p->server = s; p->buffer = g_string_new(NULL);
        s->peers = g_list_prepend(s->peers, p);
        g_unix_fd_add(client, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL, peer_ready, p);
    }
    return G_SOURCE_CONTINUE;
}
struct softkey_server *softkey_server_create(softkey_update_func update, void *data)
{
    g_return_val_if_fail(update, NULL);
    const char *runtime = g_getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime) { g_warning("No runtime directory for system softkeys"); return NULL; }
    g_autofree char *path = g_build_filename(runtime, "bananui-softkeys", NULL);
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    if (strlen(path) >= sizeof(addr.sun_path)) { g_warning("Softkey socket path too long"); return NULL; }
    strcpy(addr.sun_path, path);
    struct stat st;
    if (lstat(path, &st) == 0) {
        if (!S_ISSOCK(st.st_mode) || g_unlink(path) < 0) { g_warning("Cannot replace softkey socket"); return NULL; }
    } else if (errno != ENOENT) { g_warning("Cannot inspect softkey socket"); return NULL; }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) { g_warning("Cannot create softkey socket: %s", g_strerror(errno)); return NULL; }
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        g_warning("Cannot bind softkey socket: %s", g_strerror(errno)); close(fd); return NULL;
    }
    if (chmod(path, 0600) < 0 || listen(fd, 16) < 0) {
        g_warning("Cannot listen on softkey socket: %s", g_strerror(errno)); close(fd); g_unlink(path); return NULL;
    }
    struct softkey_server *s = g_new0(struct softkey_server, 1); s->fd = fd; s->update = update; s->data = data;
    g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL, listener_ready, s);
    return s;
}
