/* SPDX-License-Identifier: GPL-3.0-or-later */
/* kb-softkeys.c - client for a shell-provided soft-key bar */
#include "kb-softkeys.h"

#include <errno.h>
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <string.h>

#define LINE_LIMIT 4096

struct _KbSoftkeys {
  char *app_id;
  char *path;
  void (*changed) (gpointer);
  gpointer data;

  GSocket *socket;
  GSource *watch;
  GString *out;       /* bytes not yet written */
  char *title;
  char *labels;       /* the desired "labels ...\n" line */
  gboolean active;
  guint retry_id;
  guint retry_delay;  /* seconds */
  guint flush_id;
};

static void sk_connect (KbSoftkeys *sk);

static gboolean
sk_retry_cb (gpointer data)
{
  KbSoftkeys *sk = data;
  sk->retry_id = 0;
  sk_connect (sk);
  return G_SOURCE_REMOVE;
}

char *
kb_softkeys_escape (const char *label)
{
  GString *s = g_string_new (NULL);
  for (const char *p = label ? label : ""; *p; p++) {
    switch (*p) {
    case '\\': g_string_append (s, "\\\\"); break;
    case '\t': g_string_append (s, "\\t"); break;
    case '\n': g_string_append (s, "\\n"); break;
    case '\r': g_string_append (s, "\\r"); break;
    default:
      if ((unsigned char) *p < 0x20 || *p == 0x7f) {
        g_string_free (s, TRUE);
        return NULL;
      }
      g_string_append_c (s, *p);
    }
  }
  return g_string_free (s, FALSE);
}

char *
kb_softkeys_labels_line (const char *tl, const char *tr, const char *bl, const char *br)
{
  const char *in[4] = { tl, tr, bl, br };
  GString *s = g_string_new ("labels ");

  for (int i = 0; i < 4; i++) {
    g_autofree char *e = kb_softkeys_escape (in[i]);
    if (!e) {
      g_string_free (s, TRUE);
      return NULL;
    }
    if (i)
      g_string_append_c (s, '\t');
    g_string_append (s, e);
  }
  if (s->len > LINE_LIMIT) {
    g_string_free (s, TRUE);
    return NULL;
  }
  g_string_append_c (s, '\n');
  return g_string_free (s, FALSE);
}

static void
sk_disconnect (KbSoftkeys *sk, gboolean retry)
{
  gboolean was = sk->socket != NULL;

  if (sk->watch) {
    g_source_destroy (sk->watch);
    g_clear_pointer (&sk->watch, g_source_unref);
  }
  g_clear_handle_id (&sk->flush_id, g_source_remove);
  if (sk->socket) {
    g_socket_close (sk->socket, NULL);
    g_clear_object (&sk->socket);
  }
  g_string_truncate (sk->out, 0);
  if (retry && !sk->retry_id) {
    sk->retry_id = g_timeout_add_seconds (sk->retry_delay, sk_retry_cb, sk);
    sk->retry_delay = MIN (sk->retry_delay * 2, 30);
  }
  if (was && sk->changed)
    sk->changed (sk->data);
}

static gboolean
sk_flush (gpointer data)
{
  KbSoftkeys *sk = data;
  GError *e = NULL;

  sk->flush_id = 0;
  while (sk->socket && sk->out->len) {
    gssize n = g_socket_send (sk->socket, sk->out->str, sk->out->len, NULL, &e);
    if (n < 0) {
      if (g_error_matches (e, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) {
        g_clear_error (&e);
        sk->flush_id = g_timeout_add (50, sk_flush, sk);
        return G_SOURCE_REMOVE;
      }
      g_clear_error (&e);
      sk_disconnect (sk, TRUE);
      return G_SOURCE_REMOVE;
    }
    g_string_erase (sk->out, 0, n);
  }
  return G_SOURCE_REMOVE;
}

static void
sk_queue (KbSoftkeys *sk, const char *line)
{
  if (!sk->socket || !line)
    return;
  g_string_append (sk->out, line);
  if (!sk->flush_id)
    sk_flush (sk);
}

static void
sk_send_state (KbSoftkeys *sk)
{
  if (sk->active && sk->labels)
    sk_queue (sk, sk->labels);
  else
    sk_queue (sk, "clear\n");
}

static gboolean
sk_readable (GSocket *s, GIOCondition cond, gpointer data)
{
  KbSoftkeys *sk = data;
  char buf[256];

  /* The shell sends nothing we need; EOF or an error means it went away. */
  if (cond & (G_IO_HUP | G_IO_ERR)) {
    sk_disconnect (sk, TRUE);
    return G_SOURCE_REMOVE;
  }
  for (;;) {
    GError *e = NULL;
    gssize n = g_socket_receive (s, buf, sizeof buf, NULL, &e);
    if (n > 0)
      continue;
    if (n < 0 && g_error_matches (e, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK)) {
      g_clear_error (&e);
      return G_SOURCE_CONTINUE;
    }
    g_clear_error (&e);
    sk_disconnect (sk, TRUE);
    return G_SOURCE_REMOVE;
  }
}

static void
sk_connect (KbSoftkeys *sk)
{
  g_autoptr (GSocketAddress) addr = NULL;
  GSocket *s;
  g_autofree char *esc_id = NULL;

  sk->retry_id = 0;
  if (sk->socket || !sk->path || !g_file_test (sk->path, G_FILE_TEST_EXISTS)) {
    if (!sk->socket && sk->path) {
      sk->retry_id = g_timeout_add_seconds (sk->retry_delay, sk_retry_cb, sk);
      sk->retry_delay = MIN (sk->retry_delay * 2, 30);
    }
    return;
  }
  s = g_socket_new (G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL);
  if (!s)
    return;
  addr = g_unix_socket_address_new (sk->path);
  /* A local socket connects at once or fails at once. */
  if (!g_socket_connect (s, addr, NULL, NULL)) {
    g_object_unref (s);
    sk->retry_id = g_timeout_add_seconds (sk->retry_delay, sk_retry_cb, sk);
    sk->retry_delay = MIN (sk->retry_delay * 2, 30);
    return;
  }
  g_socket_set_blocking (s, FALSE);
  sk->socket = s;
  sk->retry_delay = 1;
  sk->watch = g_socket_create_source (s, G_IO_IN | G_IO_HUP | G_IO_ERR, NULL);
  g_source_set_callback (sk->watch, (GSourceFunc) (void (*) (void)) sk_readable, sk, NULL);
  g_source_attach (sk->watch, NULL);

  {
    g_autofree char *hello = g_strdup_printf ("hello 1 %s\n", sk->app_id);
    sk_queue (sk, hello);
  }
  if (sk->title) {
    g_autofree char *t = kb_softkeys_escape (sk->title);
    g_autofree char *line = t ? g_strdup_printf ("title %s\n", t) : NULL;
    sk_queue (sk, line);
  }
  sk_send_state (sk);
  if (sk->changed && sk->socket)
    sk->changed (sk->data);
}

KbSoftkeys *
kb_softkeys_new (const char *app_id, const char *socket_path,
                 void (*changed) (gpointer data), gpointer data)
{
  KbSoftkeys *sk = g_new0 (KbSoftkeys, 1);
  sk->app_id = g_strdup (app_id);
  sk->path = g_strdup (socket_path);
  sk->changed = changed;
  sk->data = data;
  sk->out = g_string_new (NULL);
  sk->active = TRUE;
  sk->retry_delay = 1;
  sk_connect (sk);
  return sk;
}

void
kb_softkeys_free (KbSoftkeys *sk)
{
  if (!sk)
    return;
  sk->changed = NULL;
  g_clear_handle_id (&sk->retry_id, g_source_remove);
  if (sk->socket) {
    /* say goodbye so the shell drops the labels at once */
    g_socket_set_blocking (sk->socket, TRUE);
    g_socket_send (sk->socket, sk->out->str, sk->out->len, NULL, NULL);
    g_socket_send (sk->socket, "bye\n", 4, NULL, NULL);
  }
  sk_disconnect (sk, FALSE);
  g_string_free (sk->out, TRUE);
  g_free (sk->app_id);
  g_free (sk->path);
  g_free (sk->title);
  g_free (sk->labels);
  g_free (sk);
}

void
kb_softkeys_set_title (KbSoftkeys *sk, const char *title)
{
  g_autofree char *t = NULL;
  g_autofree char *line = NULL;

  if (!g_strcmp0 (sk->title, title))
    return;
  g_free (sk->title);
  sk->title = g_strdup (title);
  t = kb_softkeys_escape (title);
  line = t ? g_strdup_printf ("title %s\n", t) : NULL;
  sk_queue (sk, line);
}

void
kb_softkeys_set_labels (KbSoftkeys *sk, const char *tl, const char *tr,
                        const char *bl, const char *br)
{
  char *line = kb_softkeys_labels_line (tl, tr, bl, br);
  if (!line)
    line = g_strdup ("labels \t\t\t\n");
  if (!g_strcmp0 (line, sk->labels)) {
    g_free (line);
    return;
  }
  g_free (sk->labels);
  sk->labels = line;
  if (sk->active)
    sk_queue (sk, sk->labels);
}

void
kb_softkeys_set_active (KbSoftkeys *sk, gboolean active)
{
  if (sk->active == active)
    return;
  sk->active = active;
  sk_send_state (sk);
}

gboolean
kb_softkeys_connected (KbSoftkeys *sk)
{
  return sk && sk->socket != NULL;
}
