/*
 * This file is part of bananui-shell.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */
#define G_LOG_DOMAIN "bsh-shell"

#define LIBFEEDBACK_USE_UNSTABLE_API

#include "shell.h"
#include "screen_record.h"

#include <bananui/bananui.h>
#include <libcallaudio.h>
#include <libfeedback.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <linux/input.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>
#include "bsh_wayland.h"
#include "cellular_manager.h"
#include "homescreen.h"
#include "input_method.h"
#include "launch_context.h"
#include "power_request.h"
#include "settings.h"
#include "top_panel.h"
#include "manner.h"
#include "system_softkeys.h"
#include "softkey_server.h"
#include "window_manager.h"
#include "input_dialog.h"

#define BANANUI_SHELL_APP_ID "de.abscue.obp.Bananui.Shell"

static gint app_command_line(GApplication *self, GVariantDict *options,
		BshShell *shell)
{
	return -1;
}

static void
notify_ready (BshShell *shell)
{
  BshWayland *wl = bsh_wayland_get_default ();
  struct phosh_private *pp = bsh_wayland_get_phosh_private (wl);

  /* notify compositor that we're ready */
 if (pp)
   phosh_private_set_shell_state (pp, PHOSH_PRIVATE_SHELL_STATE_UP);
}

static void
softkey_labels_changed (const char *const labels[4], void *data)
{
  BshShell *shell = data;
  system_softkeys_set (shell->system_softkeys, labels);
}

static void
initialize_ui (BshShell *shell)
{
  if (shell->dialer)
    g_object_unref (shell->dialer);
  g_clear_pointer (&shell->top_panel, destroy_top_panel);
  g_clear_pointer (&shell->system_softkeys, system_softkeys_destroy);
  if (shell->homescreen)
    destroy_homescreen (shell->homescreen);
  if (shell->settings)
    destroy_settings (shell->settings);

  shell->dialer = bsh_dialer_new (shell->primary_monitor->wl_output);
  if (!shell->dialer)
    g_error ("Failed to initialize dialer");
  shell->top_panel = create_top_panel (shell->primary_monitor->wl_output, 30);
  if (!shell->top_panel)
    g_error ("Failed to initialize top panel");
  shell->system_softkeys = system_softkeys_create (shell->primary_monitor->wl_output);
  if (!shell->system_softkeys)
    g_error ("Failed to initialize system softkeys");
  softkey_server_refresh (shell->softkey_server);
  shell->homescreen = create_homescreen (shell->primary_monitor->wl_output);
  if (!shell->homescreen)
    g_error ("Failed to initialize homescreen");
  shell->settings = create_settings (shell->primary_monitor->wl_output);
  if (!shell->settings)
    g_error ("Failed to initialize settings");
}

static void
find_new_primary_monitor (BshShell *shell)
{
  int i, num = bsh_monitor_manager_get_num_monitors (shell->monitor_manager);

  if (num == 0)
    g_error ("No monitors available!");
  else
    g_debug ("Found %d monitors", num);

  for (i = 0; i < num; i++) {
    BshMonitor *tmp = bsh_monitor_manager_get_monitor (shell->monitor_manager, i);
    if (tmp != shell->primary_monitor && bsh_monitor_is_builtin (tmp)) {
      g_debug ("Setting primary monitor (%s)", tmp->name);
      shell->primary_monitor = tmp;
      return;
    }
  }

  shell->primary_monitor = bsh_monitor_manager_get_monitor (shell->monitor_manager, 0);
  g_debug ("Falling back to non-builtin primary monitor (%s)",
           shell->primary_monitor->name);
}

static void
on_monitor_added (BshShell *shell, BshMonitor *monitor)
{
  g_debug ("Monitor added (%s)", monitor->name);
}

static void
on_monitor_removed (BshShell *shell, BshMonitor *monitor)
{
  if (shell->primary_monitor == monitor) {
    g_debug ("Primary monitor removed (%s)", monitor->name);
    find_new_primary_monitor (shell);
    initialize_ui (shell);
  } else {
    g_debug ("Monitor removed (%s)", monitor->name);
  }
}

void
bsh_shell_set_primary_monitor (BshShell *shell, BshMonitor *monitor)
{
  if (shell->primary_monitor != monitor) {
    g_debug ("Setting primary monitor (%s)", monitor->name);
    shell->primary_monitor = monitor;
    initialize_ui (shell);
  }
}

/*
 * simpledrm has no backlight link, so output power alone leaves the LCD lit:
 * switch every backlight class device too (best effort, errors ignored).
 */
static const char *backlight_root(void)
{
  const char *root = g_getenv("BANANUI_BACKLIGHT_DIR");
  return root && *root ? root : "/sys/class/backlight";
}

static void
set_backlight_power (gboolean on)
{
  GDir *dir = g_dir_open (backlight_root(), 0, NULL);
  const gchar *name;

  if (!dir)
    return;
  while ((name = g_dir_read_name (dir))) {
    g_autofree gchar *path =
      g_build_filename (backlight_root(), name, "bl_power", NULL);
    /* sysfs: write in place (g_file_set_contents would rename a temp file) */
    FILE *f = fopen (path, "w");
    gboolean ok = f && fputs (on ? "0" : "4", f) >= 0;

    if (f && fclose (f) != 0)
      ok = FALSE;
    if (!ok)
      g_debug ("Cannot set %s", path);
  }
  g_dir_close (dir);
}

static gint64 idle_since;
static guint idle_timer;
static guint dim_after = 15, blank_after = 30;
static guint suspend_after_blank = 60;
static gboolean idle_blank, lid_closed;
/* Monotonic times (they stop while the system sleeps); 0 means not set. */
static gint64 blank_since, resumed_at, suspend_requested_at;
/* CLOCK_BOOTTIME - CLOCK_MONOTONIC: grows by the time spent in system sleep */
static gint64 slept_total;
static GHashTable *dimmed;

static gboolean brightness_write(const char *path, const char *value)
{
  FILE *f = fopen(path, "w");
  if (!f) return FALSE;
  gboolean ok = fputs(value, f) >= 0;
  return fclose(f) == 0 && ok;
}

/* The runtime directory is tmpfs on the device and survives UI crashes. */
static char *brightness_journal(void)
{
  return g_build_filename(g_get_user_runtime_dir(), "brightness.orig", NULL);
}

/* Serialize journal and sysfs transactions with the settings app. */
static int brightness_lock(void)
{
  g_autofree char *path = g_build_filename(g_get_user_runtime_dir(), "brightness.control.lock", NULL);
  int fd = open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (fd >= 0 && flock(fd, LOCK_EX) == 0) return fd;
  if (fd >= 0) close(fd);
  return -1;
}

static gboolean brightness_save(void)
{
  GKeyFile *file = g_key_file_new();
  GHashTableIter iter;
  gpointer path, value;
  g_hash_table_iter_init(&iter, dimmed);
  while (g_hash_table_iter_next(&iter, &path, &value))
    g_key_file_set_string(file, "brightness", path, value);
  g_autofree char *journal = brightness_journal();
  gboolean ok = g_key_file_save_to_file(file, journal, NULL);
  g_key_file_unref(file);
  return ok;
}

static void brightness_recover(void)
{
  g_autofree char *journal = brightness_journal();
  GKeyFile *file = g_key_file_new();
  g_clear_pointer(&dimmed, g_hash_table_unref);
  dimmed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
  g_autofree char *prefix = g_strconcat(backlight_root(), "/", NULL);
  if (g_key_file_load_from_file(file, journal, G_KEY_FILE_NONE, NULL)) {
    g_auto(GStrv) keys = g_key_file_get_keys(file, "brightness", NULL, NULL);
    for (guint i = 0; keys && keys[i]; i++) {
      g_autofree char *value = g_key_file_get_string(file, "brightness", keys[i], NULL);
      gint64 number;
      if (g_str_has_prefix(keys[i], prefix) &&
          g_str_has_suffix(keys[i], "/brightness") && value &&
          g_ascii_string_to_signed(value, 10, 0, G_MAXINT, &number, NULL))
        g_hash_table_insert(dimmed, g_strdup(keys[i]), g_strdup(value));
    }
  }
  g_key_file_unref(file);
}

static void brightness_restore(void)
{
  int lock = brightness_lock();
  if (lock < 0) return;
  /* Settings may have updated recovery values while the display was dimmed. */
  brightness_recover();
  GHashTableIter iter;
  gpointer path, value;
  g_hash_table_iter_init(&iter, dimmed);
  while (g_hash_table_iter_next(&iter, &path, &value))
    if (brightness_write(path, value)) g_hash_table_iter_remove(&iter);
  if (g_hash_table_size(dimmed) == 0) {
    g_autofree char *journal = brightness_journal();
    unlink(journal);
  }
  close(lock);
}

static void brightness_dim(void)
{
  int lock = brightness_lock();
  if (lock < 0) return;
  GDir *dir = g_dir_open(backlight_root(), 0, NULL);
  const char *name;
  if (!dir) { close(lock); return; }
  if (!dimmed) dimmed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
  while ((name = g_dir_read_name(dir))) {
    g_autofree char *path = g_build_filename(backlight_root(), name, "brightness", NULL);
    g_autofree char *value = NULL;
    if (g_hash_table_contains(dimmed, path)) continue;
    if (g_file_get_contents(path, &value, NULL, NULL)) {
      gint64 brightness;
      if (!g_ascii_string_to_signed(g_strstrip(value), 10, 0, G_MAXINT, &brightness, NULL)) continue;
      g_autofree char *low = g_strdup_printf("%d", (int)(brightness * 3 / 10));
      g_hash_table_insert(dimmed, g_strdup(path), g_strdup(value));
      /* Never dim unless recovery data was saved first. */
      if (brightness_save()) brightness_write(path, low);
      else g_hash_table_remove(dimmed, path);
    }
  }
  g_dir_close(dir);
  close(lock);
}

static void reload_power_config(void);

static gint64 clock_usec(clockid_t id)
{
  struct timespec ts;
  clock_gettime(id, &ts);
  return (gint64)ts.tv_sec * G_USEC_PER_SEC + ts.tv_nsec / 1000;
}

/* A USB host is attached (the debug shell runs over the USB gadget). */
static gboolean usb_host_attached(void)
{
  gboolean attached = FALSE;
  GDir *dir = g_dir_open("/sys/class/udc", 0, NULL);
  const char *name;
  while (dir && !attached && (name = g_dir_read_name(dir))) {
    g_autofree char *path = g_build_filename("/sys/class/udc", name, "state", NULL);
    g_autofree char *state = NULL;
    if (g_file_get_contents(path, &state, NULL, NULL))
      attached = g_str_equal(g_strstrip(state), "configured");
  }
  if (dir) g_dir_close(dir);
  /* The gadget is re-bound now and then (MTP starting at boot or restarting): it is
   * unconfigured for a second or two. Count the host as gone only after 10 s. */
  static gint64 attached_at;
  gint64 now = g_get_monotonic_time();
  if (attached) attached_at = now;
  return attached_at && now - attached_at < 10 * G_USEC_PER_SEC;
}

/* Ask the initramfs supervisor to put the system to sleep (suspend-to-idle).
 * The power key and opening the lid wake it; other wakeups (the RTC, for one)
 * leave the display off, and the system goes back to sleep after a grace time. */
static void maybe_suspend(gint64 since, guint after)
{
  gint64 now = g_get_monotonic_time();
  if (!after || !since || now - since < (gint64)after * G_USEC_PER_SEC)
    return;
  /* A key or the lid wakes the display, which clears blank_since; any other
   * wakeup (the modem, say) gets a moment for its event to be handled. */
  if (resumed_at && now - resumed_at < 5 * G_USEC_PER_SEC)
    return;
  if (suspend_requested_at && now - suspend_requested_at < 15 * G_USEC_PER_SEC)
    return;
  if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()) ||
      bsh_screen_record_active() || usb_host_attached())
    return;
  suspend_requested_at = now;
  bsh_power_request("suspend\n");
}

/* An app that shows something to watch (the TV) writes its pid to
 * $XDG_RUNTIME_DIR/keep-awake/<name>; while that process lives, the display
 * does not dim or blank. Files left by dead processes are removed. */
static gboolean keep_awake_held(gboolean *alarm)
{
  g_autofree char *path = g_build_filename(g_get_user_runtime_dir(), "keep-awake", NULL);
  GDir *dir = g_dir_open(path, 0, NULL);
  gboolean held = FALSE;
  const char *name;
  if (!dir) return FALSE;
  while ((name = g_dir_read_name(dir))) {
    g_autofree char *file = g_build_filename(path, name, NULL);
    g_autofree char *text = NULL;
    if (!g_file_get_contents(file, &text, NULL, NULL)) continue;
    gint64 pid = g_ascii_strtoll(text, NULL, 10);
    if (pid > 0 && pid <= G_MAXINT && (kill((pid_t)pid, 0) == 0 || errno == EPERM))
      {
        held = TRUE;
        if (g_str_equal(name, "bananui-alarm")) *alarm = TRUE;
      }
    else
      g_unlink(file);
  }
  g_dir_close(dir);
  return held;
}

static gboolean idle_check(gpointer data)
{
  reload_power_config();
  BshShell *shell = data;
  gint64 slept = clock_usec(CLOCK_BOOTTIME) - clock_usec(CLOCK_MONOTONIC);
  if (slept - slept_total > G_USEC_PER_SEC)
    resumed_at = g_get_monotonic_time();
  slept_total = slept;
  if (lid_closed) {
    brightness_restore();
    if (!idle_blank && g_get_monotonic_time() - idle_since >= 5 * G_USEC_PER_SEC) {
      idle_blank = TRUE;
      bsh_shell_sleep(shell);
    }
    return G_SOURCE_CONTINUE;
  }
  /* An alarm may wake the open display; ordinary inhibitors only keep it lit. */
  gboolean alarm = FALSE;
  gboolean held = keep_awake_held(&alarm);
  if (alarm && idle_blank)
    bsh_shell_wake(shell);
  if (bsh_cellular_manager_has_calls(bsh_cellular_manager_get_default()) ||
      (!idle_blank && (held || bsh_screen_record_keep_lit()))) {
    brightness_restore();
    idle_since = g_get_monotonic_time();
    return G_SOURCE_CONTINUE;
  }
  gint64 seconds = (g_get_monotonic_time() - idle_since) / G_USEC_PER_SEC;
  if (blank_after && seconds >= blank_after && !idle_blank) {
    idle_blank = TRUE;
    bsh_shell_sleep(shell);
  } else if (dim_after && seconds >= dim_after && !idle_blank) {
    brightness_dim();
  }
  if (idle_blank)
    maybe_suspend(blank_since, suspend_after_blank);
  return G_SOURCE_CONTINUE;
}

static void reload_power_config(void)
{
  dim_after = 15; blank_after = 30;
  suspend_after_blank = 60;
  g_autofree char *user = g_build_filename(g_get_user_config_dir(), "bananui", "shell.ini", NULL);
  const char *paths[] = { user, "/etc/bananui/shell.ini" };
  GKeyFile *file = g_key_file_new();
  for (guint i = 0; i < G_N_ELEMENTS(paths); i++) {
    if (!g_key_file_load_from_file(file, paths[i], G_KEY_FILE_NONE, NULL)) continue;
    /* suspend-on-close is read by kyf31-subdisplay, which sleeps the closed phone. */
    const char *keys[] = { "dim-after", "blank-after", "suspend-after-blank" };
    guint *values[] = { &dim_after, &blank_after, &suspend_after_blank };
    for (guint j = 0; j < G_N_ELEMENTS(keys); j++) {
      GError *error = NULL;
      gint value = g_key_file_get_integer(file, "power", keys[j], &error);
      if (!error && value >= 0) *values[j] = value;
      g_clear_error(&error);
    }
    break;
  }
  g_key_file_unref(file);
}

static void reload_config(GSimpleAction *action, GVariant *parameter, gpointer data)
{
  reload_power_config();
}

static void idle_start(BshShell *shell)
{
  if (idle_timer) return;
  brightness_restore();
  reload_power_config();
  idle_since = g_get_monotonic_time();
  idle_timer = g_timeout_add_seconds(1, idle_check, shell);
}

gboolean bsh_shell_key_activity(BshShell *shell)
{
  /* Closed, the only reachable key is the side key, which belongs to the
   * outer display (kyf31-subdisplay): keep the panel dark and drop it. */
  if (lid_closed)
    return TRUE;
  gboolean swallow = idle_blank;
  bsh_shell_wake(shell);
  return swallow;
}

void
bsh_shell_wake (BshShell *shell)
{
  idle_start(shell);
  idle_since = g_get_monotonic_time();
  idle_blank = FALSE;
  blank_since = 0;
  brightness_restore();
  g_debug ("Resuming shell...");
  bsh_monitor_set_power_save_mode (shell->primary_monitor,
                                   BSH_MONITOR_POWER_SAVE_MODE_ON);
  wl_display_flush (shell->disp);
  set_backlight_power (TRUE);
  if (shell->homescreen)
    homescreen_wake (shell->homescreen);
}

void
bsh_shell_sleep (BshShell *shell)
{
  input_dialog_cancel ();
  g_debug ("Suspending shell...");
  if (!blank_since)
    blank_since = g_get_monotonic_time();
  bsh_monitor_set_power_save_mode (shell->primary_monitor,
                                   BSH_MONITOR_POWER_SAVE_MODE_OFF);
  wl_display_flush (shell->disp);
  set_backlight_power (FALSE);
  if (shell->homescreen)
    homescreen_sleep (shell->homescreen);
}

/* Read only SW_LID; do not grab input or involve logind/suspend services. */
typedef struct {
  BshShell *shell;
  int fd;
  gboolean closed, pending, dropped;
} LidWatch;

static void
lid_sync (LidWatch *watch, gboolean initial)
{
  unsigned long state = 0;
  if (ioctl (watch->fd, EVIOCGSW (sizeof state), &state) < 0) {
    bsh_screen_record_lid_unavailable();
    g_warning ("Cannot query lid switch: %s", g_strerror (errno));
    return;
  }
  gboolean closed = !!(state & (1UL << SW_LID));
  lid_closed = closed;
  bsh_screen_record_lid(closed);
  if (!initial && (watch->pending || closed != watch->closed)) {
    if (closed) {
      bsh_shell_sleep (watch->shell);
      bsh_cellular_manager_hangup_calls (bsh_cellular_manager_get_default ());
    } else {
      bsh_shell_wake (watch->shell);
    }
  }
  watch->closed = closed;
}

static gboolean
lid_ready (gint fd, GIOCondition condition, gpointer data)
{
  LidWatch *watch = data;
  struct input_event event;
  if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
    bsh_screen_record_lid_unavailable();
    bsh_shell_wake (watch->shell);
    close (fd);
    return G_SOURCE_REMOVE;
  }
  while (read (fd, &event, sizeof event) == sizeof event) {
    if (event.type == EV_SYN && event.code == SYN_DROPPED) {
      watch->dropped = TRUE;
      watch->pending = FALSE;
    } else if (event.type == EV_SYN && event.code == SYN_REPORT) {
      if (watch->pending || watch->dropped)
        lid_sync (watch, FALSE);
      watch->pending = watch->dropped = FALSE;
    } else if (!watch->dropped && event.type == EV_SW && event.code == SW_LID) {
      watch->pending = TRUE;
    }
  }
  return G_SOURCE_CONTINUE;
}

static void
watch_lid (BshShell *shell)
{
  glob_t paths = {0};
  if (!g_getenv ("BANANUI_DIRECT_LID"))
    return;
  /* Only a successful initial SW_LID query enables recording in direct mode. */
  bsh_screen_record_lid_unavailable();
  if (glob ("/dev/input/event*", 0, NULL, &paths) == 0) {
    for (size_t i = 0; i < paths.gl_pathc; i++) {
      unsigned long switches = 0;
      int fd = open (paths.gl_pathv[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
      if (fd < 0)
        continue;
      if (ioctl (fd, EVIOCGBIT (EV_SW, sizeof switches), &switches) >= 0 &&
          (switches & (1UL << SW_LID))) {
        LidWatch *watch = g_new0 (LidWatch, 1);
        watch->shell = shell;
        watch->fd = fd;
        lid_sync (watch, TRUE);
        g_unix_fd_add_full (G_PRIORITY_DEFAULT, fd,
                           G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL,
                           lid_ready, watch, g_free);
      } else {
        close (fd);
      }
    }
  }
  globfree (&paths);
}

static void manner_changed(void)
{
  refresh_top_panel(bsh_shell_get_default()->top_panel);
}

static void app_activate(GApplication *app, BshShell *shell)
{
	if(shell->activated){
		return;
	}
	shell->activated = 1;
	g_application_hold(app); /* Shell should run forever */

	shell->disp = bGetWaylandDisplay(bGetDefaultDisplay());
	if(!shell->disp)
		g_error("Failed to get wayland display");

	shell->monitor_manager = bsh_monitor_manager_new();
	if(!shell->monitor_manager)
		g_error("Failed to initialize monitor manager");

	g_signal_connect_swapped (shell->monitor_manager,
			"monitor-added",
			G_CALLBACK (on_monitor_added),
			shell);
	g_signal_connect_swapped (shell->monitor_manager,
			"monitor-removed",
			G_CALLBACK (on_monitor_removed),
			shell);
	bsh_wayland_roundtrip (bsh_wayland_get_default ());
	find_new_primary_monitor(shell);

	initialize_ui(shell);
	bsh_manner_start(bsh_cellular_manager_get_default(), manner_changed);
	shell->softkey_server = softkey_server_create (softkey_labels_changed, shell);

	shell->launch_context = bsh_launch_context_new();
	if(!shell->launch_context)
		g_error("Failed to initialize launch context");
	shell->window_manager = create_window_manager();
	if(!shell->window_manager)
		g_error("Failed to initialize window manager");
	shell->input_method = create_input_method();
	if(!shell->input_method)
		g_error("Failed to initialize input method");
	shell->notification_manager = bsh_notification_manager_new();
	if(!shell->notification_manager)
		g_error("Failed to initialize notification manager");

	input_dialog_start(shell);
	homescreen_show(shell->homescreen);
	notify_ready(shell);
	watch_lid(shell);
	if (bsh_cellular_manager_uses_mm ()) {
		BshMonitor *monitor = shell->primary_monitor;
		gboolean off = monitor && monitor->wlr_output_power &&
			bsh_monitor_get_power_save_mode (monitor) == BSH_MONITOR_POWER_SAVE_MODE_OFF;
		bsh_cellular_manager_start_power_save (bsh_cellular_manager_get_default (),
		                                      lid_closed || blank_since || off);
	}
	bsh_notification_manager_watch_sms(shell->notification_manager, bsh_cellular_manager_uses_mm());
	idle_start(shell);
	g_idle_add(bsh_screen_record_recover, NULL);
}

static void
flip_state_changed_cb (GDBusProxy *proxy,
                       GVariant   *changed_props,
                       GVariant   *invalidated_props,
                       BshShell   *shell)
{
  g_autofree char *state = NULL;

  if (!g_variant_lookup (changed_props, "State", "s", &state))
    return;

  lid_closed = strcmp (state, "closed") == 0;
  bsh_screen_record_lid(lid_closed);
  if (lid_closed) {
    bsh_shell_sleep (shell);
    bsh_cellular_manager_hangup_calls (bsh_cellular_manager_get_default ());
  } else {
    bsh_shell_wake (shell);
    /*
     * We should actually do
     *
     * bsh_cellular_manager_accept_calls (bsh_cellular_manager_get_default ());
     *
     * here but there is currently no way to see who's calling on flip phones
     * so the user has to open the phone before deciding whether to answer.
     */
  }
}

static void
flip_manager_init_cb (GObject      *object,
                      GAsyncResult *res,
                      BshShell     *shell)
{
  g_autoptr(GError) err = NULL;

  shell->flip_manager = g_dbus_proxy_new_finish (res, &err);
  if (shell->flip_manager == NULL) {
    g_warning ("Could not connect to flip manager service: %s",
               err->message);
    return;
  }

  g_autoptr(GVariant) initial = g_dbus_proxy_get_cached_property(shell->flip_manager, "State");
  if (initial) {
    lid_closed = !strcmp(g_variant_get_string(initial, NULL), "closed");
    bsh_screen_record_lid(lid_closed);
  }
  g_signal_connect (shell->flip_manager,
                    "g-properties-changed",
                    G_CALLBACK(flip_state_changed_cb),
                    shell);
}

static void
watch_flip_manager (BshShell *shell)
{
  g_dbus_proxy_new_for_bus (G_BUS_TYPE_SESSION,
                            G_DBUS_PROXY_FLAGS_NONE,
                            NULL,
                            "de.abscue.obp.Bananui.Power",
                            "/de/abscue/obp/Bananui/Switch/flip",
                            "de.abscue.obp.Bananui.Switch",
                            NULL,
                            (GAsyncReadyCallback)flip_manager_init_cb,
                            shell);
}

static BshShell *default_shell = NULL;

BshShell *
bsh_shell_get_default (void)
{
  return default_shell;
}

int main(int argc, char **argv)
{
	BshShell shell = {};

	/* Client protocol traces include text-input surrounding text. */
	g_unsetenv("WAYLAND_DEBUG");
	default_shell = &shell;

	lfb_init ("de.abscue.obp.Bananui.Shell", NULL);
	call_audio_init (NULL);

	bDefaultTheme(bLoadScript("themes/shell.ipt"));

	if (!g_getenv ("BANANUI_DIRECT_LID"))
		watch_flip_manager(&shell);

	shell.app = g_application_new(BANANUI_SHELL_APP_ID,
			G_APPLICATION_DEFAULT_FLAGS);
	GSimpleAction *reload = g_simple_action_new("reload-config", NULL);
	g_signal_connect(reload, "activate", G_CALLBACK(reload_config), &shell);
	g_action_map_add_action(G_ACTION_MAP(shell.app), G_ACTION(reload));
	g_object_unref(reload);
	g_signal_connect(shell.app, "activate",
			G_CALLBACK(app_activate), &shell);
	g_signal_connect(shell.app, "handle-local-options",
			G_CALLBACK(app_command_line), &shell);

	int result = g_application_run(shell.app, argc, argv);
	if (shell.activated) bsh_manner_stop();
	input_dialog_shutdown();
	return result;
}
