/* SPDX-License-Identifier: LGPL-3.0-or-later */
#include "../src/systemsoftkeys-private.h"
#include <bananui/systemsoftkeys.h>
#include <glib/gstdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <string.h>

static void protocol(void)
{
    GError *error = NULL;
    g_autofree char *dir = g_dir_make_tmp("bananui-softkeys-test-XXXXXX", &error);
    g_assert_no_error(error); g_assert_nonnull(dir);
    g_setenv("XDG_RUNTIME_DIR", dir, TRUE);
    bWindow w = {0}; bSystemSoftkeysInit(&w, "test-app", "題名");
    g_assert_false(bSetSystemSoftkeys(&w, "左", "", "", ""));
    g_autofree char *path = g_build_filename(dir, "bananui-softkeys", NULL);
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    g_assert_cmpuint(strlen(path), <, sizeof(addr.sun_path)); strcpy(addr.sun_path, path);
    int listener = socket(AF_UNIX, SOCK_STREAM, 0); g_assert_cmpint(listener, >=, 0);
    g_assert_cmpint(bind(listener, (struct sockaddr *)&addr, sizeof(addr)), ==, 0);
    g_assert_cmpint(listen(listener, 1), ==, 0);
    g_assert_true(bSetSystemSoftkeys(&w, "左\t上", "右", NULL, "下\\"));
    int peer = accept(listener, NULL, NULL); g_assert_cmpint(peer, >=, 0);
    char buf[512] = {0}; ssize_t n = recv(peer, buf, sizeof(buf)-1, 0);
    g_assert_cmpint(n, >, 0);
    g_assert_cmpstr(buf, ==, "hello 1 test-app\ntitle 題名\nlabels 左\\t上\t右\t\t下\\\\\n");
    g_assert_true(bSetSystemSoftkeys(&w, "左\t上", "右", NULL, "下\\"));
    g_assert_cmpint(recv(peer, buf, sizeof(buf), MSG_DONTWAIT), ==, -1);
    g_assert_false(bSetSystemSoftkeys(&w, "\xff", "", "", ""));
    bSystemSoftkeysDestroy(&w);
    g_assert_cmpint(recv(peer, buf, sizeof(buf), 0), ==, 0);
    close(peer); close(listener); g_unlink(path); g_rmdir(dir);
}
int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL); g_test_add_func("/system-softkeys/protocol", protocol); return g_test_run();
}
