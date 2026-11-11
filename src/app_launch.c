/* Shared launch tracking keeps unrelated background windows covered. */
#define G_LOG_DOMAIN "bsh-app-launch"
#include "app_launch.h"
#include "shell.h"
#include "homescreen.h"
#include "window_manager.h"
#include "util.h"
#include "dialer.h"

static GDesktopAppInfo *pending;
static guint timer, generation;
static gint64 deadline, exited_at;

void bsh_app_launch_cancel(void)
{
    if (timer) g_source_remove(timer);
    timer = 0;
    g_clear_object(&pending);
    generation++;
}
static void failed(void)
{
    BshShell *shell = bsh_shell_get_default();
    g_autofree char *text = g_strdup_printf("%s を起動できませんでした", g_app_info_get_display_name(G_APP_INFO(pending)));
    g_debug("Launch failed: %s (%s)", g_app_info_get_id(G_APP_INFO(pending)), exited_at ? "exited before mapping" : "no matching window");
    bsh_app_launch_cancel();
    homescreen_show(shell->homescreen);
    homescreen_toast(shell->homescreen, text);
}
static gboolean check(gpointer data)
{
    gint64 now = g_get_monotonic_time();
    if (now >= deadline || (exited_at && now - exited_at >= 200000)) {
        timer = 0; failed(); return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}
static void child_exited(GPid pid, gint status, gpointer data)
{
    if (pending && GPOINTER_TO_UINT(data) == generation) exited_at = g_get_monotonic_time();
    g_spawn_close_pid(pid);
}
static void child_started(GDesktopAppInfo *app, GPid pid, gpointer data)
{
    g_child_watch_add(pid, child_exited, data);
}
static void launch_idle(gpointer data)
{
    GDesktopAppInfo *app = data;
    BshShell *shell = bsh_shell_get_default();
    bsh_app_launch_cancel();
    bsh_dialer_hide(shell->dialer);
    if (window_manager_open_app(shell->window_manager, G_APP_INFO(app))) {
        g_object_unref(app);
        homescreen_hide(shell->homescreen);
        return;
    }
    g_debug("Launching: %s", g_app_info_get_id(G_APP_INFO(app)));
    pending = app;
    exited_at = 0; deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    homescreen_show(shell->homescreen);
    GError *error = NULL;
    gboolean ok = g_desktop_app_info_launch_uris_as_manager(app, NULL, shell->launch_context,
        G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL,
        child_started, GUINT_TO_POINTER(generation), &error);
    if (!ok) { g_clear_error(&error); failed(); return; }
    timer = g_timeout_add(100, check, NULL);
}
void bsh_app_launch(GDesktopAppInfo *app)
{
    g_idle_add_once(launch_idle, g_object_ref(app));
}
gboolean bsh_app_matches(GAppInfo *app, const char *app_id)
{
    if (!app_id) return FALSE;
    g_autoptr(GDesktopAppInfo) mapped = bsh_get_desktop_app_info_for_app_id(app_id);
    if (mapped && g_app_info_equal(G_APP_INFO(mapped), app)) return TRUE;
    if (G_IS_DESKTOP_APP_INFO(app) &&
        g_strcmp0(g_desktop_app_info_get_startup_wm_class(G_DESKTOP_APP_INFO(app)), app_id) == 0) return TRUE;
    const char *executable = g_app_info_get_executable(app);
    g_autofree char *base = executable ? g_path_get_basename(executable) : NULL;
    return g_strcmp0(base, app_id) == 0;
}
void bsh_app_launch_mapped(const char *app_id)
{
    if (!pending || !app_id) return;
    if (!bsh_app_matches(G_APP_INFO(pending), app_id)) return;
    BshShell *shell = bsh_shell_get_default();
    g_debug("Mapped requested app: %s", app_id);
    /* Activate only the matching toplevel; never the previous background app. */
    window_manager_open_app(shell->window_manager, G_APP_INFO(pending));
    bsh_app_launch_cancel();
    homescreen_hide(shell->homescreen);
}

gboolean bsh_app_launch_pending(void)
{
    return pending != NULL;
}
