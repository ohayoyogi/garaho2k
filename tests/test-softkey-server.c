/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "softkey_server.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static char *shown[4];
static void update(const char *const labels[4], void *data)
{
    for (int i = 0; i < 4; i++) { g_free(shown[i]); shown[i] = g_strdup(labels[i] ? labels[i] : ""); }
}
static void pump(void)
{
    for (int i = 0; i < 30; i++) { while (g_main_context_iteration(NULL, FALSE)); g_usleep(1000); }
}
static int connect_client(const char *path)
{
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    g_assert_cmpuint(strlen(path), <, sizeof(addr.sun_path)); strcpy(addr.sun_path, path);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0); g_assert_cmpint(fd, >=, 0);
    g_assert_cmpint(connect(fd, (struct sockaddr *)&addr, sizeof(addr)), ==, 0);
    pump(); return fd;
}
static void send_command(int fd, const char *command)
{
    size_t n = strlen(command); g_assert_cmpint(write(fd, command, n), ==, n); pump();
}
static void socket_lifecycle(void)
{
    GError *error = NULL;
    g_autofree char *dir = g_dir_make_tmp("softkey-server-test-XXXXXX", &error);
    g_assert_no_error(error); g_setenv("XDG_RUNTIME_DIR", dir, TRUE);
    g_autofree char *path = g_build_filename(dir, "bananui-softkeys", NULL);
    struct softkey_server *server = softkey_server_create(update, NULL); g_assert_nonnull(server);
    softkey_server_focus(server, "app", "一");
    g_assert_cmpstr(shown[0], ==, "");
    int a = connect_client(path), b = connect_client(path);
    send_command(a, "hello 1 app\ntitle 一\nlabels 第一\t\t\t\n");
    send_command(b, "hello 1 app\ntitle 二\nlabels 第二\t\t\t\n");
    g_assert_cmpstr(shown[0], ==, "第一");
    softkey_server_focus(server, "app", "二"); g_assert_cmpstr(shown[0], ==, "第二");
    softkey_server_focus(server, "other", NULL); g_assert_cmpstr(shown[0], ==, "");
    softkey_server_focus(server, "app", "二");
    close(b); pump(); g_assert_cmpstr(shown[0], ==, "第一");
    send_command(a, "clear\n"); g_assert_cmpstr(shown[0], ==, "");
    send_command(a, "labels 再表示\t\t\t\n"); g_assert_cmpstr(shown[0], ==, "再表示");
    send_command(a, "labels \\q\t\t\t\n"); g_assert_cmpstr(shown[0], ==, "");
    close(a); g_unlink(path); g_rmdir(dir);
    for (int i = 0; i < 4; i++) g_free(shown[i]);
}
int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL); g_test_add_func("/softkey-server/lifecycle", socket_lifecycle); return g_test_run();
}
