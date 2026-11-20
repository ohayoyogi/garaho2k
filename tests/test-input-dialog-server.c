#include <gio/gio.h>
#include <glib/gstdio.h>
#include "input_dialog_server.h"

typedef struct { GMainLoop *loop; const char *path; guint opens, closes; InputDialogServer *server; GMutex mutex; GCond condition; } Fixture;
static gboolean open_dialog(const InputDialogRequest *r, const char *app, gpointer data)
{
  Fixture *f = data;
  g_assert_cmpstr(app, ==, "test-dialog");
  g_assert_cmpstr(r->title, ==, "題");
  f->opens++;
  return TRUE;
}
static void close_dialog(gpointer data)
{
  Fixture *f = data;
  g_mutex_lock(&f->mutex); f->closes++; g_cond_signal(&f->condition); g_mutex_unlock(&f->mutex);
}
static GSocketConnection *connect_client(const char *path)
{
  g_autoptr(GSocketClient) client = g_socket_client_new();
  g_autoptr(GSocketAddress) address = g_unix_socket_address_new(path);
  g_autoptr(GError) error = NULL;
  GSocketConnection *connection = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, &error);
  g_assert_no_error(error); g_assert_nonnull(connection);
  return connection;
}
static void send_line(GSocketConnection *c, const char *line)
{
  g_autoptr(GError) error = NULL;
  gsize written;
  g_assert_true(g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(c)), line, strlen(line), &written, NULL, &error));
  g_assert_no_error(error);
}
static void expect_line(GDataInputStream *in, const char *expected)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *line = g_data_input_stream_read_line(in, NULL, NULL, &error);
  g_assert_no_error(error); g_assert_cmpstr(line, ==, expected);
}
static gboolean finish_dialog(gpointer data)
{
  Fixture *f = data;
  input_dialog_server_done(f->server, "あ\\\n😀");
  return G_SOURCE_REMOVE;
}
static gboolean stop_loop(gpointer data) { g_main_loop_quit(data); return G_SOURCE_REMOVE; }
static gpointer worker(gpointer data)
{
  Fixture *f = data;
  g_autoptr(GSocketConnection) a = connect_client(f->path), b = connect_client(f->path);
  g_autoptr(GDataInputStream) ai = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(a)));
  g_autoptr(GDataInputStream) bi = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(b)));
  send_line(a, "hello 1 test-dialog\n"); expect_line(ai, "hello 1");
  send_line(a, "edit 3 invalid - 0\t題\t\n"); expect_line(ai, "err 3 syntax");
  send_line(a, "unknown 8\n"); expect_line(ai, "err 8 unknown");
  send_line(b, "hello 1 test-dialog\n"); expect_line(bi, "hello 1");
  send_line(a, "edit 4 any - 0\t題\tかな\n"); expect_line(ai, "open 4");
  send_line(b, "edit 9 number - 3\t題\t123\n"); expect_line(bi, "busy 9");
  send_line(b, "cancel 4\n"); expect_line(bi, "err 4 unknown");
  send_line(a, "cancel 4\n"); expect_line(ai, "cancelled 4");
  send_line(b, "edit 9 number - 3\t題\t123\n"); expect_line(bi, "open 9");
  g_io_stream_close(G_IO_STREAM(b), NULL, NULL);
  g_mutex_lock(&f->mutex);
  while (f->closes < 2) g_cond_wait(&f->condition, &f->mutex);
  g_mutex_unlock(&f->mutex);
  send_line(a, "edit 5 any - 0\t題\t\n"); expect_line(ai, "open 5");
  g_main_context_invoke(NULL, finish_dialog, f);
  g_autofree char *escaped = input_dialog_escape("あ\\\n😀");
  g_autofree char *expected = g_strconcat("done 5\t", escaped, NULL);
  expect_line(ai, expected);
  send_line(a, "edit 6 any - 0\t題\t\n"); expect_line(ai, "open 6");
  send_line(a, "cancel 6\n"); expect_line(ai, "cancelled 6");
  g_autoptr(GSocketConnection) long_client = connect_client(f->path);
  g_autoptr(GDataInputStream) long_in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(long_client)));
  send_line(long_client, "hello 1 test-dialog\n"); expect_line(long_in, "hello 1");
  g_autofree char *long_line = g_malloc0(8194);
  memset(long_line, 'x', 8192); long_line[8192] = '\n';
  memcpy(long_line, "edit 55 any - 0\t\t", strlen("edit 55 any - 0\t\t"));
  send_line(long_client, long_line); expect_line(long_in, "err 55 too-long");
  g_main_context_invoke(NULL, stop_loop, f->loop);
  return NULL;
}
static void lifecycle(void)
{
  g_autoptr(GError) error = NULL;
  g_autofree char *dir = g_dir_make_tmp("input-dialog-test-XXXXXX", &error);
  g_assert_no_error(error);
  g_autofree char *path = g_build_filename(dir, "socket", NULL);
  Fixture f = { .path = path, .loop = g_main_loop_new(NULL, FALSE) };
  InputDialogServer *server = input_dialog_server_new(path, open_dialog, close_dialog, &f, &error);
  g_assert_no_error(error); g_assert_nonnull(server); f.server = server;
  GStatBuf st; g_assert_cmpint(g_stat(path, &st), ==, 0); g_assert_cmpuint(st.st_mode & 0777, ==, 0600);
  GThread *thread = g_thread_new("client", worker, &f);
  g_main_loop_run(f.loop); g_thread_join(thread);
  g_assert_cmpuint(f.opens, ==, 4); g_assert_cmpuint(f.closes, ==, 4);
  input_dialog_server_free(server); g_main_loop_unref(f.loop);
  g_cond_clear(&f.condition); g_mutex_clear(&f.mutex); g_rmdir(dir);
}
int main(int argc, char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/input-dialog/server-lifecycle", lifecycle);
  return g_test_run();
}
