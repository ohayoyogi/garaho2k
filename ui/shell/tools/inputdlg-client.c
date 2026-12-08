#include <gio/gio.h>
#include <stdio.h>
#include <locale.h>
#include <string.h>
#include "input_dialog_protocol.h"

int main(int argc, char **argv)
{
  setlocale(LC_ALL, "");
  if (argc < 5 || argc > 7) {
    g_printerr("使い方: inputdlg-client 種類 最大長 題名 初期値 [ヒント [アプリID]]\n");
    return 2;
  }
  const char *runtime = g_getenv("XDG_RUNTIME_DIR");
  if (!runtime || !*runtime) { g_printerr("XDG_RUNTIME_DIR が設定されていません\n"); return 1; }
  g_autofree char *path = g_build_filename(runtime, "bananui-input-dialog", NULL);
  g_autoptr(GSocketClient) client = g_socket_client_new();
  g_autoptr(GSocketAddress) address = g_unix_socket_address_new(path);
  g_autoptr(GError) error = NULL;
  g_autoptr(GSocketConnection) conn = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, &error);
  if (!conn) { g_printerr("接続できません: %s\n", error->message); return 1; }
  GOutputStream *out = g_io_stream_get_output_stream(G_IO_STREAM(conn));
  g_autoptr(GDataInputStream) in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(conn)));
  g_autofree char *title = input_dialog_escape(argv[3]);
  g_autofree char *text = input_dialog_escape(argv[4]);
  g_autofree char *hello = g_strdup_printf("hello 1 %s\n", argc > 6 ? argv[6] : "inputdlg-client");
  g_autofree char *edit = g_strdup_printf("edit 1 %s %s %s\t%s\t%s\n", argv[1], argc > 5 ? argv[5] : "-", argv[2], title, text);
  g_autofree char *line = NULL;
  if (!g_output_stream_write_all(out, hello, strlen(hello), NULL, NULL, &error)) goto fail;
  line = g_data_input_stream_read_line(in, NULL, NULL, &error);
  if (!line || strcmp(line, "hello 1")) goto fail;
  g_clear_pointer(&line, g_free);
  if (!g_output_stream_write_all(out, edit, strlen(edit), NULL, NULL, &error)) goto fail;
  while ((line = g_data_input_stream_read_line(in, NULL, NULL, &error))) {
    fputs(line, stdout);
    fputc('\n', stdout);
    fflush(stdout);
    gboolean finished = !g_str_has_prefix(line, "open ");
    g_clear_pointer(&line, g_free);
    if (finished) return 0;
  }
fail:
  g_printerr("通信エラー: %s\n", error ? error->message : "接続が閉じられました");
  return 1;
}
