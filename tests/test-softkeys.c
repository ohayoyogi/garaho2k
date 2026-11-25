/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for the shell soft-key bar client, against a fake server. */
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <glib/gstdio.h>
#include <string.h>
#include "kb-softkeys.h"

static void
test_escape (void)
{
  g_autofree char *l = kb_softkeys_labels_line ("左\\", "a\tb\nc", "", NULL);
  g_assert_cmpstr (l, ==, "labels 左\\\\\ta\\tb\\nc\t\t\n");
  g_assert_null (kb_softkeys_labels_line ("\x01", "", "", ""));
  {
    g_autofree char *big = g_strnfill (4100, 'x');
    g_assert_null (kb_softkeys_labels_line (big, "", "", ""));
  }
}

typedef struct {
  GString *got;
  int changes;
} Server;

static void
changed (gpointer data)
{
  ((Server *) data)->changes++;
}

static void
read_some (GSocket *conn, GString *got, const char *until)
{
  gint64 end = g_get_monotonic_time () + 3 * G_USEC_PER_SEC;
  while (!strstr (got->str, until) && g_get_monotonic_time () < end) {
    char buf[512];
    gssize n;
    g_main_context_iteration (NULL, FALSE);
    n = g_socket_receive_with_blocking (conn, buf, sizeof buf, FALSE, NULL, NULL);
    if (n > 0)
      g_string_append_len (got, buf, n);
    else
      g_usleep (10000);
  }
}

static void
test_session (void)
{
  g_autofree char *dir = g_dir_make_tmp ("kbsk-XXXXXX", NULL);
  g_autofree char *path = g_build_filename (dir, "bananui-softkeys", NULL);
  g_autoptr (GSocket) srv = g_socket_new (G_SOCKET_FAMILY_UNIX, G_SOCKET_TYPE_STREAM, 0, NULL);
  g_autoptr (GSocketAddress) addr = g_unix_socket_address_new (path);
  g_autoptr (GSocket) conn = NULL;
  Server s = { g_string_new (NULL), 0 };
  KbSoftkeys *sk;

  g_assert_true (g_socket_bind (srv, addr, TRUE, NULL));
  g_assert_true (g_socket_listen (srv, NULL));
  sk = kb_softkeys_new ("test.app", path, changed, &s);
  g_assert_true (kb_softkeys_connected (sk));
  g_assert_cmpint (s.changes, ==, 1);
  conn = g_socket_accept (srv, NULL, NULL);
  g_assert_nonnull (conn);

  kb_softkeys_set_title (sk, "My Title");
  kb_softkeys_set_labels (sk, "Menu", "Back", "Page up", "Page down");
  kb_softkeys_set_labels (sk, "Menu", "Back", "Page up", "Page down"); /* no repeat */
  kb_softkeys_set_active (sk, FALSE);
  read_some (conn, s.got, "clear\n");
  g_assert_cmpstr (s.got->str, ==,
                   "hello 1 test.app\nclear\ntitle My Title\n"
                   "labels Menu\tBack\tPage up\tPage down\nclear\n");

  /* The shell goes away: the client notices and reports it. */
  g_socket_close (conn, NULL);
  {
    gint64 end = g_get_monotonic_time () + 3 * G_USEC_PER_SEC;
    while (kb_softkeys_connected (sk) && g_get_monotonic_time () < end)
      g_main_context_iteration (NULL, FALSE);
  }
  g_assert_false (kb_softkeys_connected (sk));
  g_assert_cmpint (s.changes, ==, 2);

  kb_softkeys_free (sk);
  g_string_free (s.got, TRUE);
  g_unlink (path);
  g_rmdir (dir);
}

static void
test_missing (void)
{
  KbSoftkeys *sk = kb_softkeys_new ("test.app", "/nonexistent/bananui-softkeys", NULL, NULL);
  g_assert_false (kb_softkeys_connected (sk));
  kb_softkeys_set_labels (sk, "a", "b", "c", "d"); /* harmless */
  kb_softkeys_free (sk);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/softkeys/escape", test_escape);
  g_test_add_func ("/softkeys/session", test_session);
  g_test_add_func ("/softkeys/missing", test_missing);
  return g_test_run ();
}
