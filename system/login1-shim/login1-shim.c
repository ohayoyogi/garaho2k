/* SPDX-License-Identifier: MIT */
/* Minimal org.freedesktop.login1 stand-in for ModemManager's sleep monitor.
 *
 * Owns org.freedesktop.login1 on the bus in DBUS_SYSTEM_BUS_ADDRESS and implements
 * Manager.Inhibit (returns a pipe fd; closing it releases the inhibitor) and the
 * PrepareForSleep(b) signal. Control: write "sleep" or "wake" lines to the FIFO given
 * as argv[1]. On "sleep" the signal is sent and the shim waits (max 10 s) until all
 * delay inhibitors are released, then logs "slept".
 */
#define _GNU_SOURCE
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <glib-unix.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const gchar xml[] =
    "<node><interface name='org.freedesktop.login1.Manager'>"
    "<method name='Inhibit'><arg type='s' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/><arg type='s' direction='in'/>"
    "<arg type='h' direction='out'/></method>"
    "<signal name='PrepareForSleep'><arg type='b'/></signal>"
    "</interface></node>";

static GDBusConnection *conn;
static GSList *inhibitors; /* read ends (GINT_TO_POINTER) */
static guint wait_id;
static gint64 sleep_started;
static gboolean asleep;
static const char *log_path;
static gchar *log_previous;
static guint64 log_limit = 256 * 1024;

#ifndef INHIBITOR_TIMEOUT_MS
#define INHIBITOR_TIMEOUT_MS 10000
#endif

static gboolean open_log(void)
{
    int fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0666);
    if (fd < 0)
        return FALSE;
    gboolean ok = dup2(fd, STDOUT_FILENO) >= 0 && dup2(fd, STDERR_FILENO) >= 0;
    int saved_errno = errno;
    if (fd > STDERR_FILENO)
        close(fd);
    errno = saved_errno;
    return ok;
}

static gboolean rotate_log(gpointer data)
{
    (void)data;
    struct stat st;
    if (fstat(STDOUT_FILENO, &st) < 0 || (guint64)st.st_size < log_limit)
        return G_SOURCE_CONTINUE;

    if (rename(log_path, log_previous) == 0) {
        if (open_log())
            return G_SOURCE_CONTINUE;
        /* Keep using the current file if creating its replacement failed. */
        rename(log_previous, log_path);
    }
    /* Both descriptors are in append mode, so truncation needs no seek. */
    ftruncate(STDOUT_FILENO, 0);
    return G_SOURCE_CONTINUE;
}

static void logf_(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void logf_(const char *fmt, ...)
{
    va_list ap;
    GDateTime *now = g_date_time_new_now_local();
    gchar *t = g_date_time_format(now, "%H:%M:%S");
    g_date_time_unref(now);
    va_start(ap, fmt);
    gchar *m = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    printf("%s %s\n", t, m);
    fflush(stdout);
    if (log_path)
        rotate_log(NULL);
    g_free(t);
    g_free(m);
}

static gboolean inhibitor_hup(gint fd, GIOCondition cond, gpointer data)
{
    (void)cond; (void)data;
    inhibitors = g_slist_remove(inhibitors, GINT_TO_POINTER(fd));
    close(fd);
    logf_("inhibitor released (%u left)", g_slist_length(inhibitors));
    if (wait_id && !inhibitors) {
        g_source_remove(wait_id);
        wait_id = 0;
        logf_("slept (ready after %" G_GINT64_FORMAT " ms)",
              (g_get_monotonic_time() - sleep_started) / 1000);
    }
    return G_SOURCE_REMOVE;
}

static void emit(gboolean sleeping);

static void method_call(GDBusConnection *c, const gchar *sender, const gchar *path,
                        const gchar *iface, const gchar *method, GVariant *params,
                        GDBusMethodInvocation *inv, gpointer data)
{
    (void)c; (void)sender; (void)path; (void)iface; (void)data;
    if (g_strcmp0(method, "Inhibit") != 0) {
        g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.UnknownMethod", method);
        return;
    }
    const gchar *what, *mode;
    g_variant_get(params, "(&s&s&s&s)", &what, NULL, NULL, &mode);
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) {
        g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.Failed", "pipe");
        return;
    }
    GUnixFDList *fds = g_unix_fd_list_new_from_array(&p[1], 1); /* takes p[1] */
    gboolean track = FALSE;
    g_auto(GStrv) events = g_strsplit(what, ":", -1);
    for (gchar **event = events; *event; event++)
        if (g_str_equal(*event, "sleep") && g_str_equal(mode, "delay"))
            track = TRUE;
    if (track) {
        inhibitors = g_slist_prepend(inhibitors, GINT_TO_POINTER(p[0]));
        g_unix_fd_add(p[0], G_IO_HUP | G_IO_ERR, inhibitor_hup, NULL);
    } else {
        close(p[0]);
    }
    g_dbus_method_invocation_return_value_with_unix_fd_list(inv, g_variant_new("(h)", 0), fds);
    g_object_unref(fds);
    /* A client starting after the sleep signal still needs to quiesce. */
    if (track && asleep)
        emit(TRUE);
}

static const GDBusInterfaceVTable vtable = { method_call, NULL, NULL, { 0 } };

static gboolean wait_timeout(gpointer data)
{
    (void)data;
    wait_id = 0;
    logf_("slept (timeout, %u inhibitors still held)", g_slist_length(inhibitors));
    return G_SOURCE_REMOVE;
}

static void emit(gboolean sleeping)
{
    if (!sleeping && wait_id) {
        g_source_remove(wait_id);
        wait_id = 0;
    }
    GError *err = NULL;
    if (!g_dbus_connection_emit_signal(conn, NULL, "/org/freedesktop/login1",
                                       "org.freedesktop.login1.Manager", "PrepareForSleep",
                                       g_variant_new("(b)", sleeping), &err)) {
        logf_("emit failed: %s", err->message);
        g_error_free(err);
        return;
    }
    asleep = sleeping;
    logf_("PrepareForSleep(%s)", sleeping ? "true" : "false");
    if (sleeping && !wait_id) {
        sleep_started = g_get_monotonic_time();
        wait_id = inhibitors ? g_timeout_add(INHIBITOR_TIMEOUT_MS, wait_timeout, NULL) : 0;
        if (!wait_id)
            logf_("slept (no inhibitors)");
    }
}

static gboolean fifo_in(gint fd, GIOCondition cond, gpointer data)
{
    static char line[32];
    static gsize len;
    static gboolean invalid, warned;
    char buf[256];
    ssize_t n = read(fd, buf, sizeof buf);
    gboolean sleeping = asleep;

    (void)cond; (void)data;
    if (n < 0 && errno != EAGAIN && errno != EINTR) {
        logf_("control FIFO read failed: %s", g_strerror(errno));
        return G_SOURCE_REMOVE;
    }
    for (ssize_t i = 0; i < n; i++) {
        if (buf[i] == '\n') {
            if (!invalid && len == 5 && !memcmp(line, "sleep", len)) {
                sleeping = TRUE;
            } else if (!invalid && len == 4 && !memcmp(line, "wake", len)) {
                sleeping = FALSE;
            } else if (!warned) {
                /* Once: the writer may repeat it, and the log is on the small /data. */
                logf_("invalid control command");
                warned = TRUE;
            }
            len = 0;
            invalid = FALSE;
        } else if (!invalid) {
            if (buf[i] == '\0' || len == sizeof line)
                invalid = TRUE;
            else
                line[len++] = buf[i];
        }
    }
    /* The last valid command in a read is the state the client wants now. */
    if (sleeping != asleep)
        emit(sleeping);
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[2], "--log") == 0) {
        log_path = argv[3];
        log_previous = g_strconcat(log_path, ".1", NULL);
        const char *limit = g_getenv("LOGIN1_SHIM_LOG_LIMIT");
        guint64 bytes;
        if (limit && g_ascii_string_to_unsigned(limit, 10, 1, log_limit, &bytes, NULL))
            log_limit = bytes;
        if (!open_log()) {
            fprintf(stderr, "open log: %s\n", g_strerror(errno));
            return 1;
        }
        /* Checked on each log line only: a timer would wake the idle phone. GLib's own
         * rare warnings on stderr are counted at the next line. */
    } else if (argc != 2) {
        fprintf(stderr, "usage: %s CONTROL_FIFO [--log FILE]\n", argv[0]);
        return 2;
    }
    /* Keep the FIFO open across writers and reject replacement files. */
    int fd = open(argv[1], O_RDWR | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    uid_t owner = 0;
#ifdef TEST_FIFO_OWNER
    owner = getuid();
#endif
    if (fd < 0 || fstat(fd, &st) < 0 || !S_ISFIFO(st.st_mode) || st.st_uid != owner) {
        fprintf(stderr, "invalid control FIFO\n");
        return 1;
    }
    GError *err = NULL;
    conn = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &err);
    if (!conn) {
        fprintf(stderr, "bus: %s\n", err->message);
        return 1;
    }
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(xml, NULL);
    if (!g_dbus_connection_register_object(conn, "/org/freedesktop/login1", node->interfaces[0],
                                           &vtable, NULL, NULL, &err)) {
        fprintf(stderr, "register login1: %s\n", err->message);
        return 1;
    }
    GVariant *r = g_dbus_connection_call_sync(conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                              "org.freedesktop.DBus", "RequestName",
                                              g_variant_new("(su)", "org.freedesktop.login1", 4),
                                              G_VARIANT_TYPE("(u)"), 0, -1, NULL, &err);
    guint32 rc = 0;
    if (r)
        g_variant_get(r, "(u)", &rc);
    if (rc != 1) {
        fprintf(stderr, "could not own org.freedesktop.login1 (%u) %s\n", rc, err ? err->message : "");
        return 1;
    }
    g_unix_fd_add(fd, G_IO_IN, fifo_in, NULL);
    logf_("login1 shim ready");
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return 0;
}
