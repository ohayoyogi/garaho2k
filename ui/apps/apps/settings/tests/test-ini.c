#include "../src/ini.h"
#include "../src/mm-radio.h"
#include <glib/gstdio.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <fcntl.h>
#include <unistd.h>

static void rewrite(void)
{
    GError *error = NULL;
    char *dir = g_dir_make_tmp("bananui-ini-XXXXXX", &error);
    g_assert_no_error(error);
    char *path = g_build_filename(dir, "shell.ini", NULL);
    const char *original = "# preserved comment\n[unknown]\n# unknown key\nextra=keep\nName[ja]=日本語\n\n[power]\n# idle comment\ndim-after=15\n";
    g_assert_true(g_file_set_contents(path, original, -1, &error));
    g_chmod(path, 0600);
    int old = open(path, O_RDONLY);
    struct stat before, after;
    fstat(old, &before);
    g_assert_true(ini_set(path, "power", "dim-after", "60", &error));
    g_assert_no_error(error);
    stat(path, &after);
    g_assert_cmpuint(before.st_ino, !=, after.st_ino);
    g_assert_cmpint(after.st_mode & 0777, ==, 0600);
    char buf[1024] = {0};
    g_assert_cmpint(read(old, buf, sizeof buf - 1), ==, strlen(original));
    g_assert_cmpstr(buf, ==, original);
    close(old);
    char *result;
    g_file_get_contents(path, &result, NULL, NULL);
    g_assert_nonnull(strstr(result, "# preserved comment"));
    g_assert_nonnull(strstr(result, "# unknown key"));
    g_assert_nonnull(strstr(result, "# idle comment"));
    g_assert_nonnull(strstr(result, "extra=keep"));
    g_assert_nonnull(strstr(result, "Name[ja]=日本語"));
    g_assert_nonnull(strstr(result, "dim-after=60"));
    g_free(result);
    const char *power_keys[] = {"dim-after", "blank-after", "suspend-after-blank"};
    const char *power_values[] = {"0", "120", "300"};
    g_assert_true(ini_set_many(path, "power", power_keys, power_values, 3, &error));
    g_assert_true(ini_set(path, "display", "scale", "2.25", &error));
    g_assert_no_error(error);
    g_file_get_contents(path, &result, NULL, NULL);
    g_assert_nonnull(strstr(result, "dim-after=0"));
    g_assert_nonnull(strstr(result, "blank-after=120"));
    g_assert_nonnull(strstr(result, "suspend-after-blank=300"));
    g_assert_nonnull(strstr(result, "scale=2.25"));
    g_assert_nonnull(strstr(result, "# idle comment"));
    g_assert_nonnull(strstr(result, "# unknown key"));
    g_assert_nonnull(strstr(result, "Name[ja]=日本語"));
    g_free(result);
    g_assert_true(ini_set(path, "shortcuts", "side", "home", &error));
    g_assert_no_error(error);
    /* Invalid existing files must never be silently replaced. */
    g_file_set_contents(path, "[broken", -1, NULL);
    g_assert_false(ini_set(path, "power", "dim-after", "0", &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    g_file_get_contents(path, &result, NULL, NULL);
    g_assert_cmpstr(result, ==, "[broken");
    g_free(result);
    g_remove(path);
    const char *keys[] = {"master", "muted"}, *values[] = {"5", "false"};
    g_assert_true(ini_set_many(path, "volume", keys, values, 2, &error));
    g_file_get_contents(path, &result, NULL, NULL);
    g_assert_nonnull(strstr(result, "master=5"));
    g_assert_nonnull(strstr(result, "muted=false"));
    g_free(result);
    g_assert_no_error(error);
    g_remove(path);
    char *lock = g_strconcat(path, ".lock", NULL);
    g_remove(lock);
    g_rmdir(dir);
    g_free(lock); g_free(path); g_free(dir);
}
static void defaults(void)
{
    GError *error = NULL;
    g_autofree char *dir = g_dir_make_tmp("bananui-defaults-XXXXXX", &error);
    g_assert_no_error(error);
    g_autofree char *path = g_build_filename(dir, "bananui-modem", NULL);
    g_autofree char *lock = g_strconcat(path, ".lock", NULL);
    const char *original = "# untouched\r\nBANANUI_OTHER='keep $literal'\r\n"
        "# BANANUI_DEFAULT_APN=comment\r\nBANANUI_DEFAULT_APN_EXTRA=keep\r\n"
        "  export BANANUI_DEFAULT_APN='old.example'  # comment\r\n"
        "BANANUI_DEFAULT_APN=\"last.example\"\nLAST=value";
    g_assert_true(g_file_set_contents(path, original, -1, &error));
    g_assert_cmpint(g_chmod(path, 0600), ==, 0);
    g_autofree char *value = defaults_get_apn(path, "/nonexistent", "/nonexistent", &error);
    g_assert_no_error(error);
    g_assert_cmpstr(value, ==, "last.example");
    int old = open(path, O_RDONLY);
    struct stat before, after;
    g_assert_cmpint(fstat(old, &before), ==, 0);
    g_assert_true(defaults_set_apn(path, "new.example", &error));
    g_assert_no_error(error);
    g_assert_cmpint(stat(path, &after), ==, 0);
    g_assert_cmpuint(before.st_ino, !=, after.st_ino);
    g_assert_cmpint(after.st_mode & 0777, ==, 0600);
    char buf[1024] = {0};
    g_assert_cmpint(read(old, buf, sizeof buf - 1), ==, strlen(original));
    g_assert_cmpstr(buf, ==, original);
    close(old);
    g_autofree char *result = NULL;
    g_file_get_contents(path, &result, NULL, NULL);
    g_assert_cmpstr(result, ==, "# untouched\r\nBANANUI_OTHER='keep $literal'\r\n"
        "# BANANUI_DEFAULT_APN=comment\r\nBANANUI_DEFAULT_APN_EXTRA=keep\r\n"
        "  export BANANUI_DEFAULT_APN=new.example  # comment\r\n"
        "BANANUI_DEFAULT_APN=new.example\nLAST=value");
    const char *invalid[] = {"bad\nOTHER=changed", "bad apn", "$(command)", "日本語", "a;b"};
    for (guint i = 0; i < G_N_ELEMENTS(invalid); i++) {
        g_assert_false(defaults_set_apn(path, invalid[i], &error));
        g_assert_nonnull(error);
        g_clear_error(&error);
        g_autofree char *unchanged = NULL;
        g_file_get_contents(path, &unchanged, NULL, NULL);
        g_assert_cmpstr(unchanged, ==, result);
    }
    g_assert_true(defaults_set_apn(path, "", &error));
    g_clear_pointer(&value, g_free);
    value = defaults_get_apn(path, "/nonexistent", "/nonexistent", &error);
    g_assert_no_error(error);
    g_assert_cmpstr(value, ==, "");
    /* Append a missing assignment without losing the last line or its comment. */
    g_file_set_contents(path, "# comment\nOTHER=keep", -1, NULL);
    g_assert_true(defaults_set_apn(path, "test-1.example", &error));
    g_clear_pointer(&result, g_free);
    g_file_get_contents(path, &result, NULL, NULL);
    g_assert_cmpstr(result, ==, "# comment\nOTHER=keep\nBANANUI_DEFAULT_APN=test-1.example\n");
    /* Reading configuration never evaluates variable or command expansions. */
    g_file_set_contents(path, "BANANUI_DEFAULT_APN=${OTHER}\n", -1, NULL);
    g_clear_pointer(&value, g_free);
    value = defaults_get_apn(path, "/nonexistent", "/nonexistent", &error);
    g_assert_null(value);
    g_assert_nonnull(error);
    g_clear_error(&error);
    const char binary[] = "OTHER=keep\0hidden";
    g_file_set_contents(path, binary, sizeof binary - 1, NULL);
    g_assert_false(defaults_set_apn(path, "new", &error));
    g_assert_nonnull(error);
    g_clear_error(&error);
    g_remove(path);
    g_assert_true(defaults_set_apn(path, "new", &error));
    g_assert_no_error(error);
    g_remove(path);
    g_remove(lock);
    g_rmdir(dir);
}

static gpointer apn_peer(gpointer data)
{
    int listener = GPOINTER_TO_INT(data);
    struct pollfd wait = { .fd = listener, .events = POLLIN };
    static const char *const requests[] = {"apn ", "apn denied"};
    static const char *const replies[] = {"ok", "error apn-save"};
    for (guint i = 0; i < G_N_ELEMENTS(requests); i++) {
        char request[128];
        g_assert_cmpint(poll(&wait, 1, 1000), ==, 1);
        int peer = accept(listener, NULL, NULL);
        g_assert_cmpint(peer, >=, 0);
        struct pollfd incoming = { .fd = peer, .events = POLLIN };
        g_assert_cmpint(poll(&incoming, 1, 1000), ==, 1);
        ssize_t n = recv(peer, request, sizeof request, 0);
        g_assert_cmpint(n, >, 0);
        g_assert_cmpmem(request, n, requests[i], strlen(requests[i]));
        g_assert_cmpint(send(peer, replies[i], strlen(replies[i]), MSG_NOSIGNAL), ==, (ssize_t)strlen(replies[i]));
        close(peer);
    }
    return NULL;
}

/* The setting of a release that had wroomd counts until the first save. */
static void defaults_old(void)
{
    GError *error = NULL;
    g_autofree char *dir = g_dir_make_tmp("bananui-defaults-XXXXXX", &error);
    g_assert_no_error(error);
    g_autofree char *path = g_build_filename(dir, "bananui-modem", NULL);
    g_autofree char *lock = g_strconcat(path, ".lock", NULL);
    g_autofree char *old = g_build_filename(dir, "wroomd", NULL);
    g_autofree char *shipped = g_build_filename(dir, "modem.default", NULL);
    g_assert_true(g_file_set_contents(shipped, "BANANUI_DEFAULT_APN=shipped.example\n", -1, NULL));
    const char *original = "WROOMD_DATA_PORT=0\nWROOMD_DEFAULT_APN=old.example\n";
    g_autofree char *value = defaults_get_apn(path, old, shipped, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(value, ==, "shipped.example");
    g_assert_true(g_file_set_contents(old, original, -1, NULL));
    g_free(value);
    value = defaults_get_apn(path, old, shipped, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(value, ==, "old.example");
    g_assert_true(defaults_set_apn(path, "new.example", &error));
    g_assert_no_error(error);
    g_free(value);
    value = defaults_get_apn(path, old, shipped, &error);
    g_assert_cmpstr(value, ==, "new.example");
    g_autofree char *kept = NULL;
    g_assert_true(g_file_get_contents(old, &kept, NULL, NULL));
    g_assert_cmpstr(kept, ==, original);
    g_unlink(path); g_unlink(lock); g_unlink(old); g_unlink(shipped); g_rmdir(dir);
}
static void defaults_daemon(void)
{
    if (geteuid() == 0) {
        g_test_skip("non-root APN save");
        return;
    }
    g_autoptr(GError) error = NULL;
    g_assert_false(defaults_save_apn("unused", "bad\nvalue", &error));
    g_assert_error(error, G_FILE_ERROR, G_FILE_ERROR_INVAL);
    g_clear_error(&error);

    g_autofree char *dir = g_dir_make_tmp("bananui-apn-XXXXXX", &error);
    g_assert_no_error(error);
    g_autofree char *control = g_build_filename(dir, "control", NULL);
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    g_assert_cmpuint(g_strlcpy(addr.sun_path, control, sizeof addr.sun_path), <, sizeof addr.sun_path);
    int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    g_assert_cmpint(listener, >=, 0);
    int bound = bind(listener, (struct sockaddr *)&addr, sizeof addr);
    if (bound < 0 && (errno == EPERM || errno == EACCES)) {
        close(listener);
        g_rmdir(dir);
        g_test_skip("Unix socket bind is denied");
        return;
    }
    g_assert_cmpint(bound, ==, 0);
    g_assert_cmpint(listen(listener, 2), ==, 0);
    g_autofree char *path = g_build_filename(dir, "bananui-modem", NULL);
    g_assert_true(g_file_set_contents(path, "BANANUI_DEFAULT_APN=unchanged\n", -1, NULL));
    g_setenv("BANANUI_SYS_DIR", dir, TRUE);
    GThread *peer = g_thread_new("apn-peer", apn_peer, GINT_TO_POINTER(listener));
    g_assert_true(defaults_save_apn(path, "", &error));
    g_assert_no_error(error);
    g_assert_false(defaults_save_apn(path, "denied", &error));
    g_assert_error(error, G_FILE_ERROR, G_FILE_ERROR_FAILED);
    g_thread_join(peer);
    close(listener);
    g_autofree char *value = defaults_get_apn(path, "/nonexistent", "/nonexistent", NULL);
    g_assert_cmpstr(value, ==, "unchanged");
    g_remove(path);
    g_remove(control);
    g_rmdir(dir);
}

static void mm_technology(void)
{
    guint gsm = 1u << 3, umts = 1u << 9, lte = 1u << 14;
    g_assert_cmpstr(mm_radio_technology(0), ==, "不明");
    g_assert_cmpstr(mm_radio_technology(gsm), ==, "GSM");
    g_assert_cmpstr(mm_radio_technology(gsm | umts), ==, "UMTS");
    g_assert_cmpstr(mm_radio_technology(gsm | umts | lte), ==, "LTE");
}
int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/ini/preserve-atomic-invalid-new", rewrite);
    g_test_add_func("/defaults/preserve-atomic-apn", defaults);
    g_test_add_func("/defaults/old-apn", defaults_old);
    g_test_add_func("/defaults/non-root-apn", defaults_daemon);
    g_test_add_func("/mm/technology", mm_technology);
    return g_test_run();
}
