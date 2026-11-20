#include "input_dialog_server.h"
#include <glib/gstdio.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

typedef struct Client Client;
struct InputDialogServer {
  GSocketService *service;
  GList *clients;
  InputDialogState state;
  InputDialogOpenFunc open;
  InputDialogCloseFunc close;
  gpointer data;
  char *path;
};
struct Client {
  InputDialogServer *server;
  GSocketConnection *connection;
  GSource *read_source, *write_source;
  GByteArray *input, *output;
  char *app_id;
  gboolean hello, closing;
};
static void client_free(Client *c);

static gboolean write_ready(GSocket *socket, GIOCondition condition, gpointer data)
{
  Client *c = data;
  GError *error = NULL;
  if (condition & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) { client_free(c); return G_SOURCE_REMOVE; }
  gssize n = g_socket_send(socket, (const char *)c->output->data, c->output->len, NULL, &error);
  if (n < 0) {
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) { g_error_free(error); return G_SOURCE_CONTINUE; }
    g_clear_error(&error); client_free(c); return G_SOURCE_REMOVE;
  }
  if (!n) { client_free(c); return G_SOURCE_REMOVE; }
  g_byte_array_remove_range(c->output, 0, n);
  if (c->output->len) return G_SOURCE_CONTINUE;
  if (c->closing) { client_free(c); return G_SOURCE_REMOVE; }
  g_source_unref(c->write_source); c->write_source = NULL;
  return G_SOURCE_REMOVE;
}

static void reply(Client *c, const char *line)
{
  g_byte_array_append(c->output, (const guint8 *)line, strlen(line));
  if (!c->write_source) {
    c->write_source = g_socket_create_source(g_socket_connection_get_socket(c->connection),
                                             G_IO_OUT | G_IO_ERR | G_IO_HUP, NULL);
    g_source_set_callback(c->write_source, G_SOURCE_FUNC(write_ready), c, NULL);
    g_source_attach(c->write_source, NULL);
  }
}
static void reply_id(Client *c, const char *name, guint64 id)
{
  g_autofree char *s = g_strdup_printf("%s %" G_GUINT64_FORMAT "\n", name, id);
  reply(c, s);
}
static gboolean get_id(const char *s, guint64 *id)
{
  char *end;
  if (!*s) return FALSE;
  for (const char *p = s; *p; p++) if (!g_ascii_isdigit(*p)) return FALSE;
  errno = 0; *id = g_ascii_strtoull(s, &end, 10);
  return !errno && !*end;
}
static void process_line(Client *c, const char *line)
{
  InputDialogServer *s = c->server;
  if (!c->hello) {
    if (!g_str_has_prefix(line, "hello 1 ") || !line[8] || strchr(line + 8, ' ') ||
        strchr(line + 8, '\t') || !g_utf8_validate(line + 8, -1, NULL)) {
      client_free(c); return;
    }
    c->hello = TRUE; c->app_id = g_strdup(line + 8); reply(c, "hello 1\n"); return;
  }
  if (g_str_has_prefix(line, "edit ")) {
    InputDialogRequest r;
    if (!input_dialog_parse_edit(line, &r)) {
      guint64 id = 0;
      g_autofree char *token = g_strdup(line + 5);
      char *end = strchr(token, ' ');
      if (end) *end = 0;
      get_id(token, &id);
      g_autofree char *message = g_strdup_printf("err %" G_GUINT64_FORMAT " syntax\n", id);
      reply(c, message); return;
    }
    if (!input_dialog_state_open(&s->state, c, r.id)) reply_id(c, "busy", r.id);
    else if (!s->open(&r, c->app_id, s->data)) {
      input_dialog_state_cancel(&s->state, c, r.id);
      g_autofree char *message = g_strdup_printf("err %" G_GUINT64_FORMAT " unavailable\n", r.id);
      reply(c, message);
    } else reply_id(c, "open", r.id);
    input_dialog_request_clear(&r);
    return;
  }
  if (g_str_has_prefix(line, "cancel ")) {
    guint64 id;
    if (!get_id(line + 7, &id)) { reply(c, "err 0 syntax\n"); return; }
    if (input_dialog_state_cancel(&s->state, c, id)) { s->close(s->data); reply_id(c, "cancelled", id); }
    else { g_autofree char *message = g_strdup_printf("err %" G_GUINT64_FORMAT " unknown\n", id); reply(c, message); }
    return;
  }
  const char *space = strchr(line, ' ');
  guint64 id = 0;
  if (space) { g_autofree char *field = g_strdup(space + 1); char *end = strchr(field, ' '); if (end) *end = 0; get_id(field, &id); }
  g_autofree char *message = g_strdup_printf("err %" G_GUINT64_FORMAT " unknown\n", id);
  reply(c, message);
}
static gboolean read_ready(GSocket *socket, GIOCondition condition, gpointer data)
{
  Client *c = data;
  char buf[2048]; GError *error = NULL;
  if (condition & (G_IO_ERR | G_IO_NVAL)) { client_free(c); return G_SOURCE_REMOVE; }
  gssize n = g_socket_receive(socket, buf, sizeof buf, NULL, &error);
  if (n < 0 && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) { g_error_free(error); return G_SOURCE_CONTINUE; }
  if (n <= 0) { g_clear_error(&error); client_free(c); return G_SOURCE_REMOVE; }
  for (gssize i = 0; i < n; i++) {
    if (buf[i] == '\0' || (buf[i] != '\n' && c->input->len >= 8191)) {
      guint64 id = 0;
      g_autofree char *partial = c->input->len ?
        g_strndup((const char *)c->input->data, c->input->len) : g_strdup("");
      char *token = strchr(partial, ' ');
      if (token) {
        token++;
        char *end = strpbrk(token, " \t");
        if (end) *end = 0;
        get_id(token, &id);
      }
      g_autofree char *message = g_strdup_printf("err %" G_GUINT64_FORMAT " %s\n", id,
                                                 buf[i] ? "too-long" : "syntax");
      reply(c, message); c->closing = TRUE;
      g_source_unref(c->read_source); c->read_source = NULL;
      return G_SOURCE_REMOVE;
    }
    if (buf[i] == '\n') {
      g_byte_array_append(c->input, (const guint8 *)"", 1);
      /* Invalid hello closes and frees the client. */
      if (!c->hello && (!g_str_has_prefix((char *)c->input->data, "hello 1 ") || !c->input->data[8] || strchr((char *)c->input->data + 8, ' ') || strchr((char *)c->input->data + 8, '\t') || !g_utf8_validate((char *)c->input->data + 8, -1, NULL))) { client_free(c); return G_SOURCE_REMOVE; }
      process_line(c, (char *)c->input->data);
      g_byte_array_set_size(c->input, 0);
      if (c->output->len > 65536) { client_free(c); return G_SOURCE_REMOVE; }
    } else g_byte_array_append(c->input, (guint8 *)&buf[i], 1);
  }
  return G_SOURCE_CONTINUE;
}
static void client_free(Client *c)
{
  InputDialogServer *s = c->server;
  if (input_dialog_state_disconnect(&s->state, c)) s->close(s->data);
  s->clients = g_list_remove(s->clients, c);
  if (c->read_source) { g_source_destroy(c->read_source); g_source_unref(c->read_source); }
  if (c->write_source) { g_source_destroy(c->write_source); g_source_unref(c->write_source); }
  g_io_stream_close(G_IO_STREAM(c->connection), NULL, NULL);
  g_object_unref(c->connection);
  g_byte_array_unref(c->input); g_byte_array_unref(c->output);
  g_free(c->app_id); g_free(c);
}
static gboolean incoming(GSocketService *service, GSocketConnection *connection,
                         GObject *source_object, gpointer data)
{
  InputDialogServer *s = data;
  Client *c = g_new0(Client, 1);
  c->server = s; c->connection = g_object_ref(connection);
  c->input = g_byte_array_new(); c->output = g_byte_array_new();
  GSocket *socket = g_socket_connection_get_socket(connection);
  g_socket_set_blocking(socket, FALSE);
  c->read_source = g_socket_create_source(socket, G_IO_IN | G_IO_HUP | G_IO_ERR, NULL);
  g_source_set_callback(c->read_source, G_SOURCE_FUNC(read_ready), c, NULL);
  g_source_attach(c->read_source, NULL);
  s->clients = g_list_prepend(s->clients, c);
  return TRUE;
}
InputDialogServer *input_dialog_server_new(const char *path, InputDialogOpenFunc open,
                                          InputDialogCloseFunc close, gpointer data, GError **error)
{
  InputDialogServer *s = g_new0(InputDialogServer, 1);
  s->service = g_socket_service_new(); s->path = g_strdup(path);
  s->open = open; s->close = close; s->data = data;
  g_autoptr(GSocketAddress) address = g_unix_socket_address_new(path);
  g_unlink(path);
  /* Socket mode is set before the main loop can accept connections. */
  mode_t previous_umask = umask(0077);
  gboolean bound = g_socket_listener_add_address(G_SOCKET_LISTENER(s->service), address,
      G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, error);
  umask(previous_umask);
  if (!bound || chmod(path, 0600) < 0) {
    if (error && !*error) g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "chmod: %s", g_strerror(errno));
    input_dialog_server_free(s); return NULL;
  }
  g_signal_connect(s->service, "incoming", G_CALLBACK(incoming), s);
  g_socket_service_start(s->service);
  return s;
}
void input_dialog_server_cancel(InputDialogServer *s)
{
  Client *c = s->state.owner;
  if (!c) return;
  guint64 id = s->state.id;
  input_dialog_state_cancel(&s->state, c, id);
  s->close(s->data); reply_id(c, "cancelled", id);
}
void input_dialog_server_done(InputDialogServer *s, const char *text)
{
  Client *c = s->state.owner;
  if (!c) return;
  guint64 id = s->state.id;
  g_autofree char *prefix = g_strdup_printf("done %" G_GUINT64_FORMAT "\t", id);
  GString *payload = g_string_new(prefix);
  for (const char *p = text; *p;) {
    const char *next = g_utf8_next_char(p);
    gsize length = next - p;
    gsize encoded = (*p == '\\' || *p == '\n' || *p == '\t') ? 2 : length;
    if (payload->len + encoded + 1 > 8192) break;
    if (*p == '\\') g_string_append(payload, "\\\\");
    else if (*p == '\n') g_string_append(payload, "\\n");
    else if (*p == '\t') g_string_append(payload, "\\t");
    else g_string_append_len(payload, p, length);
    p = next;
  }
  g_string_append_c(payload, '\n');
  g_autofree char *message = g_string_free(payload, FALSE);
  input_dialog_state_cancel(&s->state, c, id);
  s->close(s->data); reply(c, message);
}
void input_dialog_server_free(InputDialogServer *s)
{
  if (!s) return;
  input_dialog_server_cancel(s);
  /* The main loop is stopping; flush any queued cancellation without blocking. */
  for (GList *l = s->clients; l; l = l->next) {
    Client *c = l->data;
    if (c->output->len)
      g_socket_send(g_socket_connection_get_socket(c->connection),
                    (const char *)c->output->data, c->output->len, NULL, NULL);
  }
  while (s->clients) client_free(s->clients->data);
  if (s->service) { g_socket_service_stop(s->service); g_socket_listener_close(G_SOCKET_LISTENER(s->service)); g_object_unref(s->service); }
  if (s->path) g_unlink(s->path);
  g_free(s->path); g_free(s);
}
