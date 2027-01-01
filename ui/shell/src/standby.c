/* SPDX-License-Identifier: GPL-3.0-or-later */
#define G_LOG_DOMAIN "bsh-standby"
#include "standby.h"
#include "jp_holiday.h"
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <errno.h>
#include <glib-unix.h>
#include <linux/netlink.h>
#include <sys/socket.h>
#include <unistd.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <pango/pangocairo.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

struct _BshStandby {
  GObject parent;
  char *config_path, *user_config, *power_path;
  char *wallpaper, *flash_command, *flash_quality, *frame_path, *font, *date_format, *clock_format;
  char *apps[2], *labels[2], *message;
  char *operator_name, *technology, *power_label, *status_label;
  int battery, signal, wifi;
  gboolean charging, full, contain, stopped;
  gboolean calendar, status_line, show_date;
  gboolean animate, animating, flash, flash_running, flash_owned;
  GPid flash_pid;
  guint flash_attempts;
  /* Sequence of the frame in image: an unchanged frame is not copied again. */
  guint32 flash_seq;
  int flash_width, flash_height;
  /* Render the Flash at the screen's device pixels (TRUE) or at surface units, scaled up. */
  gboolean flash_device;
  guint animation_fps, animation_seconds;
  cairo_surface_t *image;
  /* The still part of the background (gradient, wallpaper, dimming) at the
   * target's device size: an animation frame only copies it. */
  cairo_surface_t *backdrop;
  /* The backdrop's gradient alone: pixman takes ~65 ms for it on the phone, so a
   * Flash frame that changes the whole screen copies it instead. */
  cairo_surface_t *gradient;
  /* Frame pixels of the Flash image changed by the last flash_frame (x0, y0, x1, y1);
   * all when flash_full. Consumed by background(). */
  int flash_damage[4];
  gboolean flash_full;
  /* Everything drawn over the backdrop (text, calendar, boxes) on a transparent
   * surface, kept while overlay_key is unchanged: a Flash frame only composites. */
  cairo_surface_t *overlay;
  char *overlay_key;
  GFileMonitor *monitor, *user_monitor;
  GDBusProxy *network, *bluetooth;
  GCancellable *cancel;
  guint poll, message_timeout;
  /* Kernel uevents of the power supplies, so plugging in shows at once */
  int uevent_fd;
  guint uevent_watch, uevent_delay;
};

G_DEFINE_TYPE(BshStandby, bsh_standby, G_TYPE_OBJECT)
static guint changed_signal, power_sample_signal;

static void changed(BshStandby *self)
{
  g_clear_pointer(&self->overlay, cairo_surface_destroy);
  if (!self->stopped)
    g_signal_emit(self, changed_signal, 0);
}

static char *setting(GKeyFile *file, const char *key, const char *fallback)
{
  char *value = g_key_file_get_string(file, "home", key, NULL);
  if (!value || !g_utf8_validate(value, -1, NULL) || strlen(value) > 4096) {
    g_free(value);
    return g_strdup(fallback);
  }
  return value;
}

static void flash_stop(BshStandby *self)
{
  if (self->flash_pid) {
    kill(self->flash_pid, SIGCONT);
    kill(self->flash_pid, SIGTERM);
    self->flash_pid = 0;
  }
  self->flash_running = FALSE;
  if (self->flash_owned && self->frame_path) unlink(self->frame_path);
  self->flash_owned = FALSE;
}
static void flash_exited(GPid pid, gint status, gpointer data)
{
  BshStandby *self = data;
  if (self->flash_pid == pid) {
    self->flash_pid = 0; self->flash_running = FALSE;
    if (self->flash_attempts >= 3) {
      g_clear_pointer(&self->image, cairo_surface_destroy);
      g_clear_pointer(&self->backdrop, cairo_surface_destroy);
      bsh_standby_message(self, "Flashが繰り返し終了しました");
    }
    changed(self);
  }
  g_spawn_close_pid(pid);
  g_object_unref(self);
}
static void flash_active(BshStandby *self, gboolean active, int width, int height)
{
  if (!self->flash || self->stopped) return;
  if (self->flash_pid && width > 0 && height > 0 &&
      (self->flash_width != width || self->flash_height != height)) {
    flash_stop(self); self->flash_attempts = 0;
  }
  if (active && !self->flash_pid && self->flash_attempts < 3 && width > 0 && height > 0) {
    g_autofree char *size = g_strdup_printf("%dx%d", width, height);
    g_autofree char *fps = g_strdup_printf("%u", self->animation_fps);
    char *argv[] = { self->flash_command, "--wallpaper", self->frame_path, "--size", size,
                     "--fps", fps, "--quality", self->flash_quality, self->wallpaper, NULL };
    g_autoptr(GError) error = NULL;
    self->flash_attempts++;
    self->flash_seq = 0;
    unlink(self->frame_path);
    self->flash_owned = TRUE;
    if (g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD,
                      NULL, NULL, &self->flash_pid, &error)) {
      self->flash_width = width; self->flash_height = height; self->flash_running = TRUE;
      g_child_watch_add(self->flash_pid, flash_exited, g_object_ref(self));
    } else if (self->flash_attempts >= 3) bsh_standby_message(self, "Flashプレーヤーを起動できません");
  }
  if (self->flash_pid && active != self->flash_running) {
    kill(self->flash_pid, active ? SIGCONT : SIGSTOP);
    self->flash_running = active;
  }
}
void bsh_standby_flash_pause(BshStandby *self) { flash_active(self, FALSE, 0, 0); }

/* Copy a stable shared frame; a changing frame is retried on the next tick. A BFW2 frame
 * names the frame it differs from only in its damage rectangle: when that is the frame
 * held, only the damage is copied. BFW1 (24-byte header) frames are copied whole. */
static void flash_frame(BshStandby *self, int width, int height)
{
  if (!self->frame_path) return;
  int fd = open(self->frame_path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  if (fd < 0) return;
  struct stat st;
  gsize pixels = (gsize)width * height * 4;
  if (fstat(fd, &st) || (st.st_size != (off_t)(24 + pixels) && st.st_size != (off_t)(48 + pixels))) {
    close(fd);
    return;
  }
  gsize len = st.st_size, header = len - pixels;
  const guint8 *map = mmap(NULL, len, PROT_READ, MAP_SHARED, fd, 0);
  close(fd);
  if (map == MAP_FAILED) return;
  const guint32 *h = (const guint32 *)map;
  guint32 seq = __atomic_load_n(h + 5, __ATOMIC_ACQUIRE);
  gboolean v2 = header == 48 && !memcmp(map, "BFW2", 4);
  if (!(seq & 1) && seq && seq != self->flash_seq && (v2 || (header == 24 && !memcmp(map, "BFW1", 4))) &&
      h[1] == (guint)width && h[2] == (guint)height && h[3] == (guint)width * 4 && h[4] == 1) {
    int r[4] = { 0, 0, width, height };
    gboolean partial = FALSE;
    if (v2 && self->image && self->flash_seq && h[6] == self->flash_seq &&
        cairo_image_surface_get_width(self->image) == width &&
        cairo_image_surface_get_height(self->image) == height) {
      for (int i = 0; i < 4; i++) r[i] = (int)MIN(h[7 + i], (guint)(i % 2 ? height : width));
      partial = r[0] < r[2] && r[1] < r[3];
    }
    if (partial) {
      /* Into the held image: a frame torn by a concurrent write is replaced whole later. */
      int stride = cairo_image_surface_get_stride(self->image);
      cairo_surface_flush(self->image);
      guint8 *dst = cairo_image_surface_get_data(self->image);
      for (int y = r[1]; y < r[3]; y++)
        memcpy(dst + (gsize)y * stride + r[0] * 4, map + header + ((gsize)y * width + r[0]) * 4,
               (gsize)(r[2] - r[0]) * 4);
      __atomic_thread_fence(__ATOMIC_ACQUIRE);
      cairo_surface_mark_dirty(self->image);
      gboolean torn = __atomic_load_n(h + 5, __ATOMIC_RELAXED) != seq;
      self->flash_seq = torn ? 0 : seq;
      if (!self->flash_full) {
        if (self->flash_damage[2] <= self->flash_damage[0]) {
          memcpy(self->flash_damage, r, sizeof r);
        } else {
          self->flash_damage[0] = MIN(self->flash_damage[0], r[0]);
          self->flash_damage[1] = MIN(self->flash_damage[1], r[1]);
          self->flash_damage[2] = MAX(self->flash_damage[2], r[2]);
          self->flash_damage[3] = MAX(self->flash_damage[3], r[3]);
        }
      }
    } else {
      cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
      if (cairo_surface_status(image) == CAIRO_STATUS_SUCCESS) {
        memcpy(cairo_image_surface_get_data(image), map + header, pixels);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(h + 5, __ATOMIC_RELAXED) == seq) {
          cairo_surface_mark_dirty(image);
          g_clear_pointer(&self->image, cairo_surface_destroy);
          self->image = image; image = NULL;
          self->flash_seq = seq;
          self->flash_full = TRUE;
        }
      }
      if (image) cairo_surface_destroy(image);
    }
  }
  munmap((void *)map, len);
}

static void load_wallpaper(BshStandby *self)
{
  g_autoptr(GError) error = NULL;
  g_autoptr(GdkPixbuf) pixbuf = NULL;
  int width, height, stride, channels;
  guchar *source, *target;
  g_clear_pointer(&self->image, cairo_surface_destroy);
  g_clear_pointer(&self->backdrop, cairo_surface_destroy);
  if (!self->wallpaper[0] || self->flash)
    return;
  /* Decode at a bounded size, irrespective of the source resolution. */
  pixbuf = gdk_pixbuf_new_from_file_at_scale(self->wallpaper, 1280, 1280,
                                            TRUE, &error);
  if (!pixbuf) {
    g_message("Cannot load standby wallpaper: %s", error->message);
    return;
  }
  width = gdk_pixbuf_get_width(pixbuf);
  height = gdk_pixbuf_get_height(pixbuf);
  stride = gdk_pixbuf_get_rowstride(pixbuf);
  channels = gdk_pixbuf_get_n_channels(pixbuf);
  self->image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  if (cairo_surface_status(self->image) != CAIRO_STATUS_SUCCESS) {
    g_clear_pointer(&self->image, cairo_surface_destroy);
    return;
  }
  source = gdk_pixbuf_get_pixels(pixbuf);
  target = cairo_image_surface_get_data(self->image);
  for (int y = 0; y < height; y++) {
    uint32_t *row = (uint32_t *)(target + y * cairo_image_surface_get_stride(self->image));
    for (int x = 0; x < width; x++) {
      const guchar *p = source + y * stride + x * channels;
      guint a = channels == 4 ? p[3] : 255;
      row[x] = (a << 24) | (((p[0] * a + 127) / 255) << 16) |
               (((p[1] * a + 127) / 255) << 8) | ((p[2] * a + 127) / 255);
    }
  }
  cairo_surface_mark_dirty(self->image);
}

void bsh_standby_reload(BshStandby *self)
{
  g_autoptr(GKeyFile) file = g_key_file_new();
  g_autofree char *mode = NULL;
  g_autofree char *animation = NULL;
  /* Prefer the entire user file when present. */
  if (self->user_config) {
    g_free(self->config_path);
    self->config_path = g_strdup(g_file_test(self->user_config, G_FILE_TEST_EXISTS) ? self->user_config : "/etc/bananui/home.ini");
  }
  if (self->config_path) {
    g_autoptr(GError) error = NULL;
    if (!g_key_file_load_from_file(file, self->config_path, G_KEY_FILE_NONE, &error) &&
        !g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
      g_message("Keeping standby settings: %s", error->message);
      if (self->font) return;
      g_key_file_remove_group(file, "home", NULL);
    }
  }
  flash_stop(self); self->flash_attempts = 0;
  g_free(self->flash_command);
  self->flash_command = setting(file, "flash-command", "flashlite-run");
  /* Software rendering: high (4x MSAA) costs ~40% more CPU than low on the phone. */
  g_free(self->flash_quality);
  self->flash_quality = setting(file, "flash-quality", "low");
  {
    g_autofree char *res = setting(file, "flash-resolution", "device");
    self->flash_device = !g_str_equal(res, "surface");
  }
  g_free(self->wallpaper);
  g_free(self->font);
  g_free(self->date_format);
  g_free(self->clock_format);
  self->wallpaper = setting(file, "wallpaper", "");
  self->font = setting(file, "font", "Noto Sans CJK JP");
  self->date_format = setting(file, "date-format", "%Y/%m/%d (%a)");
  /* Minutes by default: a seconds clock repaints the panel every second. */
  self->clock_format = setting(file, "clock-format", "%H:%M");
  /* A month calendar in the upper half of the standby (KYF31 turns it on). */
  self->calendar = g_key_file_get_boolean(file, "home", "calendar", NULL);
  /* The operator and network line under the top bar (KYF31 hides it). */
  g_autoptr(GError) status_error = NULL;
  self->status_line = g_key_file_get_boolean(file, "home", "status-line", &status_error);
  if (status_error) self->status_line = TRUE;
  /* date=false: for a Flash wallpaper that draws its own date. */
  g_autoptr(GError) date_error = NULL;
  self->show_date = g_key_file_get_boolean(file, "home", "date", &date_error);
  if (date_error) self->show_date = TRUE;
  animation = setting(file, "wallpaper-animation", "orbit");
  self->animate = g_str_equal(animation, "orbit");
  int fps = g_key_file_get_integer(file, "home", "animation-fps", NULL);
  self->animation_fps = fps ? CLAMP(fps, 1, 30) : 12;
  /* How long the wallpaper moves after the standby appears or a key is pressed;
   * then it rests on a still frame. 0 keeps it moving while the standby is shown. */
  g_autoptr(GError) seconds_error = NULL;
  int seconds = g_key_file_get_integer(file, "home", "animation-seconds", &seconds_error);
  self->animation_seconds = seconds_error ? 10 : CLAMP(seconds, 0, 3600);
  mode = setting(file, "wallpaper-mode", "cover");
  self->contain = g_str_equal(mode, "contain");
  g_clear_pointer(&self->backdrop, cairo_surface_destroy);
  for (int i = 0; i < 2; i++) {
    g_free(self->apps[i]);
    g_free(self->labels[i]);
    self->apps[i] = setting(file, i ? "right-app" : "left-app",
                            i ? "micromidp.desktop" : "");
    self->labels[i] = setting(file, i ? "right-label" : "left-label",
                              i ? "J2ME" : "電話帳");
  }
  if (self->wallpaper[0] && !g_path_is_absolute(self->wallpaper)) {
    g_autofree char *directory = g_path_get_dirname(self->config_path);
    char *absolute = g_build_filename(directory, self->wallpaper, NULL);
    g_free(self->wallpaper);
    self->wallpaper = absolute;
  }
  g_autofree char *lower = g_ascii_strdown(self->wallpaper, -1);
  self->flash = g_str_has_suffix(lower, ".swf");
  load_wallpaper(self);
  changed(self);
}

static char *read_attribute(const char *directory, const char *name)
{
  g_autofree char *path = g_build_filename(directory, name, NULL);
  char *text = NULL;
  if (!g_file_get_contents(path, &text, NULL, NULL))
    return NULL;
  return g_strstrip(text);
}

void bsh_standby_refresh_power(BshStandby *self)
{
  g_autoptr(GDir) directory = g_dir_open(self->power_path, 0, NULL);
  const char *name;
  int capacity = -1;
  gboolean charging = FALSE, full = FALSE;
  /* Only a present Battery device is eligible. Never substitute AC/USB capacity. */
  while (directory && (name = g_dir_read_name(directory))) {
    g_autofree char *path = g_build_filename(self->power_path, name, NULL);
    g_autofree char *type = read_attribute(path, "type");
    g_autofree char *present = read_attribute(path, "present");
    g_autofree char *value = read_attribute(path, "capacity");
    g_autofree char *status = read_attribute(path, "status");
    char *end = NULL;
    gint64 parsed;
    if (g_strcmp0(type, "Battery") || (present && g_str_equal(present, "0")) || !value)
      continue;
    parsed = g_ascii_strtoll(value, &end, 10);
    if (end == value || *end || parsed < 0 || parsed > 100)
      continue;
    capacity = parsed;
    charging = !g_strcmp0(status, "Charging");
    full = !g_strcmp0(status, "Full");
    break;
  }
  g_signal_emit(self, power_sample_signal, 0, capacity, charging || full);
  if (self->battery == capacity && self->charging == charging && self->full == full && self->power_label)
    return;
  self->battery = capacity;
  self->charging = charging;
  self->full = full;
  g_free(self->power_label);
  self->power_label = capacity < 0 ? g_strdup("電池 --") :
    g_strdup_printf("%d%%%s", capacity, charging ? " 充電中" : "");
  changed(self);
}

static void refresh_status(BshStandby *self)
{
  g_autoptr(GVariant) type = self->network ?
    g_dbus_proxy_get_cached_property(self->network, "PrimaryConnectionType") : NULL;
  g_autoptr(GVariant) state = self->network ?
    g_dbus_proxy_get_cached_property(self->network, "State") : NULL;
  g_autoptr(GVariant) powered = self->bluetooth ?
    g_dbus_proxy_get_cached_property(self->bluetooth, "Powered") : NULL;
  const char *network = "";
  const char *bt = powered && g_variant_is_of_type(powered, G_VARIANT_TYPE_BOOLEAN) &&
                   g_variant_get_boolean(powered) ? " BT" : "";
  if (type && state && g_variant_is_of_type(type, G_VARIANT_TYPE_STRING) &&
      g_variant_is_of_type(state, G_VARIANT_TYPE_UINT32) &&
      g_variant_get_uint32(state) >= 50) {
    const char *t = g_variant_get_string(type, NULL);
    if (g_str_equal(t, "802-11-wireless")) network = "Wi-Fi";
    else if (g_str_equal(t, "gsm") || g_str_equal(t, "cdma")) network = "モバイル";
    else if (t[0]) network = "接続中";
  }
  /* Without NetworkManager, from the radio status poll. */
  if (!network[0] && self->wifi >= 0) network = "Wi-Fi";
  g_free(self->status_label);
  self->status_label = g_strdup_printf("%s%s", network, bt);
  changed(self);
}

static void proxy_changed(GDBusProxy *proxy, GVariant *values,
                           const char *const *invalidated, BshStandby *self)
{
  refresh_status(self);
}

static void proxy_ready(GObject *source, GAsyncResult *result, gpointer data)
{
  BshStandby *self = data;
  g_autoptr(GDBusProxy) proxy = g_dbus_proxy_new_for_bus_finish(result, NULL);
  if (!self->stopped && proxy) {
    if (g_str_equal(g_dbus_proxy_get_name(proxy), "org.bluez"))
      g_set_object(&self->bluetooth, proxy);
    else
      g_set_object(&self->network, proxy);
    g_signal_connect_object(proxy, "g-properties-changed", G_CALLBACK(proxy_changed), self, 0);
    refresh_status(self);
  }
  g_object_unref(self);
}

static gboolean poll_power(gpointer data)
{
  bsh_standby_refresh_power(data);
  return G_SOURCE_CONTINUE;
}

static gboolean uevent_refresh(gpointer data)
{
  BshStandby *self = data;
  self->uevent_delay = 0;
  bsh_standby_refresh_power(self);
  return G_SOURCE_REMOVE;
}

static gboolean uevent_ready(int fd, GIOCondition condition, gpointer data)
{
  BshStandby *self = data;
  char buffer[4096];
  gboolean power = FALSE;
  ssize_t length;
  while ((length = recv(fd, buffer, sizeof(buffer) - 1, MSG_DONTWAIT)) > 0) {
    buffer[length] = 0;
    /* NUL-separated "action@devpath", then KEY=value lines */
    for (char *line = buffer; line < buffer + length; line += strlen(line) + 1)
      if (g_str_equal(line, "SUBSYSTEM=power_supply"))
        power = TRUE;
  }
  if (condition & (G_IO_ERR | G_IO_HUP)) {
    self->uevent_watch = 0;
    return G_SOURCE_REMOVE;
  }
  /* A plug-in sends a burst (USB, charger, battery): read the state once it settles */
  if (power && !self->uevent_delay)
    self->uevent_delay = g_timeout_add(300, uevent_refresh, self);
  return G_SOURCE_CONTINUE;
}

static void watch_uevents(BshStandby *self)
{
  struct sockaddr_nl address = { .nl_family = AF_NETLINK, .nl_groups = 1 };
  int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
  if (fd < 0 || bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
    g_debug("No kernel uevents, polling the battery only: %s", g_strerror(errno));
    if (fd >= 0) close(fd);
    return;
  }
  self->uevent_fd = fd;
  self->uevent_watch = g_unix_fd_add(fd, G_IO_IN | G_IO_ERR | G_IO_HUP, uevent_ready, self);
}

static void config_changed(GFileMonitor *monitor, GFile *file, GFile *other,
                            GFileMonitorEvent event, BshStandby *self)
{
  g_autofree char *path = g_file_get_path(file);
  g_autofree char *other_path = other ? g_file_get_path(other) : NULL;
  g_debug("Configuration event %d: %s", event, path);
  if ((!g_strcmp0(path, self->config_path) || !g_strcmp0(path, self->user_config) ||
       (other_path && (!g_strcmp0(other_path, self->config_path) || !g_strcmp0(other_path, self->user_config)))) &&
      (event == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT ||
       event == G_FILE_MONITOR_EVENT_CREATED || event == G_FILE_MONITOR_EVENT_DELETED ||
       event == G_FILE_MONITOR_EVENT_MOVED_IN || event == G_FILE_MONITOR_EVENT_RENAMED))
    bsh_standby_reload(self);
}

static gboolean clear_message(gpointer data)
{
  BshStandby *self = data;
  self->message_timeout = 0;
  g_clear_pointer(&self->message, g_free);
  changed(self);
  return G_SOURCE_REMOVE;
}

void bsh_standby_message(BshStandby *self, const char *message)
{
  if (self->message_timeout) g_source_remove(self->message_timeout);
  g_free(self->message);
  self->message = g_strdup(message);
  self->message_timeout = g_timeout_add_seconds(5, clear_message, self);
  changed(self);
}

void bsh_standby_stop(BshStandby *self)
{
  self->stopped = TRUE;
  flash_stop(self);
  if (self->poll) { g_source_remove(self->poll); self->poll = 0; }
  if (self->uevent_watch) { g_source_remove(self->uevent_watch); self->uevent_watch = 0; }
  if (self->uevent_delay) { g_source_remove(self->uevent_delay); self->uevent_delay = 0; }
  if (self->uevent_fd >= 0) { close(self->uevent_fd); self->uevent_fd = -1; }
  if (self->message_timeout) { g_source_remove(self->message_timeout); self->message_timeout = 0; }
  if (self->monitor) g_file_monitor_cancel(self->monitor);
  if (self->user_monitor) g_file_monitor_cancel(self->user_monitor);
  if (self->cancel) g_cancellable_cancel(self->cancel);
}

static void standby_dispose(GObject *object)
{
  BshStandby *self = BSH_STANDBY(object);
  bsh_standby_stop(self);
  g_clear_object(&self->monitor);
  g_clear_object(&self->user_monitor);
  g_clear_object(&self->network);
  g_clear_object(&self->bluetooth);
  g_clear_object(&self->cancel);
  G_OBJECT_CLASS(bsh_standby_parent_class)->dispose(object);
}

static void standby_finalize(GObject *object)
{
  BshStandby *self = BSH_STANDBY(object);
  g_free(self->config_path); g_free(self->user_config); g_free(self->power_path);
  g_free(self->flash_command); g_free(self->flash_quality); g_free(self->frame_path);
  g_free(self->wallpaper); g_free(self->font);
  g_free(self->date_format); g_free(self->clock_format);
  g_free(self->operator_name); g_free(self->technology); g_free(self->power_label); g_free(self->status_label);
  g_free(self->message);
  for (int i = 0; i < 2; i++) { g_free(self->apps[i]); g_free(self->labels[i]); }
  g_clear_pointer(&self->image, cairo_surface_destroy);
  g_clear_pointer(&self->backdrop, cairo_surface_destroy);
  g_clear_pointer(&self->overlay, cairo_surface_destroy);
  g_clear_pointer(&self->gradient, cairo_surface_destroy);
  g_free(self->overlay_key);
  G_OBJECT_CLASS(bsh_standby_parent_class)->finalize(object);
}

static void bsh_standby_class_init(BshStandbyClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS(klass);
  object_class->dispose = standby_dispose;
  object_class->finalize = standby_finalize;
  power_sample_signal = g_signal_new("power-sample", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
                                     0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_BOOLEAN);
  changed_signal = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
                                0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void bsh_standby_init(BshStandby *self)
{
  self->battery = self->signal = self->wifi = -1;
  self->uevent_fd = -1;
  self->animating = TRUE;
  self->status_label = g_strdup("");
  self->operator_name = g_strdup("");
}

BshStandby *bsh_standby_new(const char *config_path, const char *power_path,
                          gboolean watch_system)
{
  BshStandby *self = g_object_new(BSH_TYPE_STANDBY, NULL);
  g_autofree char *user_path = g_build_filename(g_get_user_config_dir(), "bananui", "home.ini", NULL);
  if (!config_path) self->user_config = g_strdup(user_path);
  self->frame_path = g_build_filename(g_get_user_runtime_dir(), "standby-flash.frame", NULL);
  self->config_path = g_strdup(config_path ? config_path :
    (g_file_test(user_path, G_FILE_TEST_EXISTS) ? user_path : "/etc/bananui/home.ini"));
  const char *test_power_path = g_getenv("BANANUI_TEST_POWER_SUPPLY_DIR");
  self->power_path = g_strdup(power_path ? power_path :
    (test_power_path && *test_power_path ? test_power_path : "/sys/class/power_supply"));
  bsh_standby_reload(self);
  bsh_standby_refresh_power(self);
  if (watch_system) {
    g_autofree char *parent = g_path_get_dirname(self->user_config ? "/etc/bananui/home.ini" : self->config_path);
    g_autoptr(GFile) directory = g_file_new_for_path(parent);
    self->monitor = g_file_monitor_directory(directory, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
    if (self->monitor)
      g_signal_connect(self->monitor, "changed", G_CALLBACK(config_changed), self);
    if (self->user_config) {
      g_autofree char *user_parent = g_path_get_dirname(self->user_config);
      g_mkdir_with_parents(user_parent, 0700);
      g_autoptr(GFile) user_dir = g_file_new_for_path(user_parent);
      self->user_monitor = g_file_monitor_directory(user_dir, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
      if (self->user_monitor) g_signal_connect(self->user_monitor, "changed", G_CALLBACK(config_changed), self);
    }
    self->poll = g_timeout_add_seconds(30, poll_power, self);
    if (!g_getenv("BANANUI_TEST_POWER_SUPPLY_DIR"))
      watch_uevents(self);
    self->cancel = g_cancellable_new();
    g_dbus_proxy_new_for_bus(G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
      NULL, "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager",
      "org.freedesktop.NetworkManager", self->cancel, proxy_ready, g_object_ref(self));
    g_dbus_proxy_new_for_bus(G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
      NULL, "org.bluez", "/org/bluez/hci0", "org.bluez.Adapter1", self->cancel,
      proxy_ready, g_object_ref(self));
  }
  return self;
}

void bsh_standby_set_cellular(BshStandby *self, const char *operator_name, int signal)
{
  if (!g_strcmp0(self->operator_name, operator_name) && self->signal == signal) return;
  g_free(self->operator_name);
  self->operator_name = g_strdup(operator_name ? operator_name : "");
  self->signal = signal >= 0 && signal <= 100 ? signal : -1;
  changed(self);
}

void bsh_standby_set_wifi(BshStandby *self, int signal)
{
  signal = signal >= 0 && signal <= 100 ? signal : -1;
  if (self->wifi == signal) return;
  self->wifi = signal;
  refresh_status(self);
}

/* The radio technology of the registered network, as the cellular manager names it ("lte",
 * "umts", ...), or NULL when unknown. */
void bsh_standby_set_cellular_technology(BshStandby *self, const char *technology)
{
  if (technology && (!*technology || !strcmp(technology, "none"))) technology = NULL;
  if (!g_strcmp0(self->technology, technology)) return;
  g_free(self->technology);
  self->technology = g_strdup(technology);
  changed(self);
}

const char *bsh_standby_cellular_technology(BshStandby *self) { return self->technology; }
const char *bsh_standby_operator_name(BshStandby *self) { return self->operator_name; }
int bsh_standby_cellular_signal(BshStandby *self) { return self->signal; }
int bsh_standby_wifi_signal(BshStandby *self) { return self->wifi; }
const char *bsh_standby_shortcut(BshStandby *self, gboolean right) { return self->apps[!!right]; }
const char *bsh_standby_shortcut_label(BshStandby *self, gboolean right) { return self->labels[!!right]; }
const char *bsh_standby_power_label(BshStandby *self) { return self->power_label; }
const char *bsh_standby_status_label(BshStandby *self) { return self->status_label; }
int bsh_standby_battery_percent(BshStandby *self) { return self->battery; }
const char *bsh_standby_battery_icon(BshStandby *self)
{
  static const char *const normal[] = {
    "battery-level-0-symbolic", "battery-level-10-symbolic", "battery-level-20-symbolic",
    "battery-level-30-symbolic", "battery-level-40-symbolic", "battery-level-50-symbolic",
    "battery-level-60-symbolic", "battery-level-70-symbolic", "battery-level-80-symbolic",
    "battery-level-90-symbolic", "battery-level-100-symbolic" };
  static const char *const charging[] = {
    "battery-level-0-charging-symbolic", "battery-level-10-charging-symbolic",
    "battery-level-20-charging-symbolic", "battery-level-30-charging-symbolic",
    "battery-level-40-charging-symbolic", "battery-level-50-charging-symbolic",
    "battery-level-60-charging-symbolic", "battery-level-70-charging-symbolic",
    "battery-level-80-charging-symbolic", "battery-level-90-charging-symbolic",
    "battery-level-100-charged-symbolic" };
  if (self->battery < 0) return "battery-missing-symbolic";
  if (self->full) return "battery-level-100-charged-symbolic";
  int level = (self->battery + 5) / 10;
  return self->charging ? charging[level] : normal[level];
}
guint bsh_standby_animation_seconds(BshStandby *self) { return self->animation_seconds; }

void bsh_standby_set_animating(BshStandby *self, gboolean animating)
{
  self->animating = animating;
}

gboolean bsh_standby_clock_has_seconds(BshStandby *self)
{
  static const char *const seconds[] = { "S", "T", "X", "r", "s", "c" };
  for (const char *p = strchr(self->clock_format, '%'); p && p[1]; p = strchr(p + 2, '%')) {
    const char *conversion = p + 1;
    /* Skip flags and widths such as %-S or %02S. */
    while (*conversion && strchr("-_0^#:123456789", *conversion)) conversion++;
    for (guint i = 0; i < G_N_ELEMENTS(seconds); i++)
      if (*conversion == seconds[i][0]) return TRUE;
  }
  return FALSE;
}

guint bsh_standby_frame_interval(BshStandby *self)
{
  return (self->animate || self->flash) ? (1000 + self->animation_fps - 1) / self->animation_fps : 0;
}

char *bsh_standby_format_clock(BshStandby *self, GDateTime *now)
{
  char *value = g_date_time_format(now, self->clock_format);
  return value ? value : g_strdup("--:--:--");
}

static void text(BshStandby *self, cairo_t *cr, const char *value, double x,
                  double y, double width, double size, PangoAlignment align,
                  gboolean bold, int lines)
{
  PangoLayout *layout = pango_cairo_create_layout(cr);
  PangoFontDescription *font = pango_font_description_new();
  pango_font_description_set_family(font, self->font);
  pango_font_description_set_absolute_size(font, size * PANGO_SCALE);
  pango_font_description_set_weight(font, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
  pango_layout_set_font_description(layout, font);
  pango_layout_set_text(layout, value ? value : "", -1);
  pango_layout_set_width(layout, MAX(1, width) * PANGO_SCALE);
  pango_layout_set_alignment(layout, align);
  pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
  pango_layout_set_height(layout, -MAX(1, lines));
  pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
  cairo_move_to(cr, x, y);
  pango_cairo_show_layout(cr, layout);
  pango_font_description_free(font);
  g_object_unref(layout);
}

/* The clock, including fractional seconds, is the only animation input. A
 * dropped frame or a blanked display cannot accumulate timing drift. */
static void orbit(cairo_t *cr, int width, int height, GDateTime *now)
{
  double seconds = g_date_time_get_second(now) + g_date_time_get_microsecond(now) / 1e6;
  double day_seconds = g_date_time_get_hour(now) * 3600 + g_date_time_get_minute(now) * 60 + seconds;
  double phase = seconds * 2 * G_PI / 60 - G_PI / 2;
  double cx = width * .5, cy = height * .43;
  /* A true circle: the same radius across and down. */
  double r = MIN(width * .36, (height - 160) * .36);
  cairo_save(cr);
  /* Slow ribbons remain visible behind the orbit without obscuring text. */
  for (int ribbon = 0; ribbon < 3; ribbon++) {
    cairo_new_path(cr);
    for (int x = -8; x <= width + 8; x += 8) {
      double y = cy + 35 * ribbon + 15 * sin(x * .016 + day_seconds * .13 + ribbon);
      if (x == -8) cairo_move_to(cr, x, y); else cairo_line_to(cr, x, y);
    }
    cairo_line_to(cr, width + 8, height); cairo_line_to(cr, -8, height); cairo_close_path(cr);
    cairo_set_source_rgba(cr, .16, .43 + ribbon * .06, .65, .08); cairo_fill(cr);
  }
  cairo_set_line_width(cr, 1);
  cairo_new_path(cr);
  cairo_arc(cr, cx, cy, r, 0, 2 * G_PI);
  cairo_set_source_rgba(cr, .52, .8, .94, .24); cairo_stroke(cr);
  cairo_arc(cr, cx, cy, r * .78, 0, 2 * G_PI);
  cairo_set_source_rgba(cr, .52, .8, .94, .1); cairo_stroke(cr);
  for (int tick = 0; tick < 60; tick++) {
    double a = tick * 2 * G_PI / 60 - G_PI / 2;
    cairo_arc(cr, cx + r * cos(a), cy + r * sin(a), tick % 5 ? .7 : 1.6, 0, 2 * G_PI);
    cairo_set_source_rgba(cr, .65, .86, .98, tick % 5 ? .2 : .6); cairo_fill(cr);
  }
  for (int i = 18; i >= 0; i--) {
    double a = phase - i * .026;
    double opacity = (19. - i) / 19.;
    cairo_arc(cr, cx + r * cos(a), cy + r * sin(a), 1.3 + opacity * 1.8, 0, 2 * G_PI);
    cairo_set_source_rgba(cr, .35, .83, 1, opacity * .65); cairo_fill(cr);
  }
  double px = cx + r * cos(phase), py = cy + r * sin(phase);
  double pulse = .8 + .2 * cos(seconds * 2 * G_PI);
  cairo_pattern_t *glow = cairo_pattern_create_radial(px, py, 0, px, py, 17);
  cairo_pattern_add_color_stop_rgba(glow, 0, .5, .9, 1, .7 * pulse);
  cairo_pattern_add_color_stop_rgba(glow, 1, .3, .8, 1, 0);
  cairo_set_source(cr, glow); cairo_arc(cr, px, py, 17, 0, 2 * G_PI); cairo_fill(cr);
  cairo_pattern_destroy(glow);
  cairo_arc(cr, px, py, 3.1, 0, 2 * G_PI);
  cairo_set_source_rgb(cr, .86, .98, 1); cairo_fill(cr);
  cairo_restore(cr);
}

static void paint_gradient(cairo_t *cr, int width, int height)
{
  cairo_pattern_t *gradient = cairo_pattern_create_linear(0, 0, width, height);
  cairo_pattern_add_color_stop_rgb(gradient, 0, .05, .14, .23);
  cairo_pattern_add_color_stop_rgb(gradient, 1, .02, .055, .10);
  cairo_set_source(cr, gradient); cairo_paint(cr); cairo_pattern_destroy(gradient);
}

static void backdrop(BshStandby *self, cairo_t *cr, int width, int height)
{
  cairo_surface_t *target = cairo_get_target(cr);
  double sx, sy;
  cairo_surface_get_device_scale(target, &sx, &sy);
  int dw = cairo_image_surface_get_width(target), dh = cairo_image_surface_get_height(target);
  if (self->gradient) {
    double gx, gy;
    cairo_surface_get_device_scale(self->gradient, &gx, &gy);
    if (cairo_image_surface_get_width(self->gradient) != dw ||
        cairo_image_surface_get_height(self->gradient) != dh || gx != sx || gy != sy)
      g_clear_pointer(&self->gradient, cairo_surface_destroy);
  }
  if (!self->gradient && cairo_surface_get_type(target) == CAIRO_SURFACE_TYPE_IMAGE) {
    self->gradient = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dw, dh);
    if (cairo_surface_status(self->gradient) == CAIRO_STATUS_SUCCESS) {
      cairo_surface_set_device_scale(self->gradient, sx, sy);
      cairo_t *gcr = cairo_create(self->gradient);
      paint_gradient(gcr, width, height);
      cairo_destroy(gcr);
    } else {
      g_clear_pointer(&self->gradient, cairo_surface_destroy);
    }
  }
  if (self->gradient) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, self->gradient, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
  } else {
    paint_gradient(cr, width, height);
  }
  if (self->image) {
    double iw = cairo_image_surface_get_width(self->image);
    double ih = cairo_image_surface_get_height(self->image);
    double scale = self->contain ? MIN(width / iw, height / ih) : MAX(width / iw, height / ih);
    cairo_save(cr);
    if (iw == dw && ih == dh) {
      /* A Flash frame at device pixels: a plain copy. */
      cairo_identity_matrix(cr);
      cairo_scale(cr, 1 / sx, 1 / sy);
      cairo_set_source_surface(cr, self->image, 0, 0);
      cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    } else {
      cairo_translate(cr, (width - iw * scale) / 2, (height - ih * scale) / 2);
      cairo_scale(cr, scale, scale);
      cairo_set_source_surface(cr, self->image, 0, 0);
    }
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_set_source_rgba(cr, 0, 0, 0, .28); cairo_paint(cr);
  }
}

/* Brings the backdrop up to date. Returns FALSE when it was (re)drawn whole, else TRUE
 * with *changed (device pixels, possibly empty) holding what changed since the last call. */
static gboolean update_backdrop(BshStandby *self, cairo_t *cr, int width, int height,
                                GDateTime *now, cairo_rectangle_int_t *changed)
{
  cairo_surface_t *target = cairo_get_target(cr);
  double sx, sy;
  cairo_surface_get_device_scale(target, &sx, &sy);
  int dw = (int)(width * sx + .5), dh = (int)(height * sy + .5);
  /* Vector content is sharpest drawn at the screen's own pixels, and then needs no
   * scaling here (scaling up was most of the cost of a frame). */
  int fw = self->flash_device ? dw : width, fh = self->flash_device ? dh : height;
  flash_active(self, self->animating && now != NULL, fw, fh);
  if (self->flash && self->animating && now) flash_frame(self, fw, fh);
  *changed = (cairo_rectangle_int_t){ 0 };
  gboolean full = self->flash_full;
  int r[4];
  memcpy(r, self->flash_damage, sizeof r);
  self->flash_full = FALSE;
  memset(self->flash_damage, 0, sizeof self->flash_damage);
  if (self->backdrop) {
    double bx, by;
    cairo_surface_get_device_scale(self->backdrop, &bx, &by);
    if (cairo_image_surface_get_width(self->backdrop) != dw ||
        cairo_image_surface_get_height(self->backdrop) != dh || bx != sx || by != sy)
      g_clear_pointer(&self->backdrop, cairo_surface_destroy);
  }
  if (self->backdrop && full) {
    /* A whole new image: redraw into the same surface. */
    cairo_t *bcr = cairo_create(self->backdrop);
    backdrop(self, bcr, width, height);
    cairo_destroy(bcr);
    return FALSE;
  }
  if (!self->backdrop) {
    self->backdrop = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dw, dh);
    if (cairo_surface_status(self->backdrop) == CAIRO_STATUS_SUCCESS) {
      cairo_surface_set_device_scale(self->backdrop, sx, sy);
      cairo_t *bcr = cairo_create(self->backdrop);
      backdrop(self, bcr, width, height);
      cairo_destroy(bcr);
    } else {
      g_clear_pointer(&self->backdrop, cairo_surface_destroy);
    }
    return FALSE;
  }
  if (r[2] <= r[0] || r[3] <= r[1] || !self->image) return TRUE;
  /* The image's placement in device pixels, grown by two for the scaling filter. */
  double iw = cairo_image_surface_get_width(self->image);
  double ih = cairo_image_surface_get_height(self->image);
  double scale = self->contain ? MIN(width / iw, height / ih) : MAX(width / iw, height / ih);
  double ox = (width - iw * scale) / 2, oy = (height - ih * scale) / 2;
  int x0 = MAX(0, (int)floor((ox + r[0] * scale) * sx) - 2);
  int y0 = MAX(0, (int)floor((oy + r[1] * scale) * sy) - 2);
  int x1 = MIN(dw, (int)ceil((ox + r[2] * scale) * sx) + 2);
  int y1 = MIN(dh, (int)ceil((oy + r[3] * scale) * sy) + 2);
  if (x1 <= x0 || y1 <= y0) return TRUE;
  *changed = (cairo_rectangle_int_t){ x0, y0, x1 - x0, y1 - y0 };
  cairo_t *bcr = cairo_create(self->backdrop);
  cairo_rectangle(bcr, x0 / sx, y0 / sy, (x1 - x0) / sx, (y1 - y0) / sy);
  cairo_clip(bcr);
  backdrop(self, bcr, width, height);
  cairo_destroy(bcr);
  return TRUE;
}

static void background(BshStandby *self, cairo_t *cr, int width, int height, GDateTime *now)
{
  cairo_rectangle_int_t changed;
  update_backdrop(self, cr, width, height, now, &changed);
  if (self->backdrop) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, self->backdrop, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
  } else {
    backdrop(self, cr, width, height);
  }
  if (!self->flash && self->animate && self->animating && now) orbit(cr, width, height, now);
}

static void footer(BshStandby *self, cairo_t *cr, int width, int height,
                    const char *left, const char *center, const char *right)
{
  double third = width / 3.;
  cairo_set_source_rgba(cr, 0, 0, 0, .65);
  cairo_rectangle(cr, 0, height - 31, width, 31); cairo_fill(cr);
  cairo_set_source_rgb(cr, 1, 1, 1);
  text(self, cr, left, 6, height - 26, third - 10, 13, PANGO_ALIGN_LEFT, FALSE, 1);
  text(self, cr, center, third, height - 26, third, 13, PANGO_ALIGN_CENTER, TRUE, 1);
  text(self, cr, right, third * 2, height - 26, third - 6, 13, PANGO_ALIGN_RIGHT, FALSE, 1);
}

/* This month, Sunday first: Sundays and holidays red, Saturdays blue, today marked. */
static void calendar(BshStandby *self, cairo_t *cr, double x, double top, double width,
                     double bottom, GDateTime *now)
{
  static const char *const names[] = {"日", "月", "火", "水", "木", "金", "土"};
  int year = g_date_time_get_year(now), month = g_date_time_get_month(now);
  int today = g_date_time_get_day_of_month(now);
  int days = g_date_get_days_in_month(month, year);
  g_autoptr(GDateTime) first = g_date_time_new_local(year, month, 1, 0, 0, 0);
  int lead = first ? g_date_time_get_day_of_week(first) % 7 : 0; /* 0 = Sunday */
  int rows = (lead + days + 6) / 7;
  double cell = width / 7, header = 13, row = MIN(17, (bottom - top - header - 6) / rows);
  double size = MIN(11, row * .7);
  cairo_set_source_rgba(cr, 0, 0, 0, .38);
  cairo_rectangle(cr, x, top, width, header + rows * row + 6); cairo_fill(cr);
  for (int c = 0; c < 7; c++) {
    if (c == 0) cairo_set_source_rgb(cr, 1, .55, .55);
    else if (c == 6) cairo_set_source_rgb(cr, .55, .72, 1);
    else cairo_set_source_rgb(cr, .8, .85, .9);
    text(self, cr, names[c], x + c * cell, top + 2, cell, 9, PANGO_ALIGN_CENTER, FALSE, 1);
  }
  for (int d = 1; d <= days; d++) {
    int i = lead + d - 1, c = i % 7;
    double cx = x + c * cell, cy = top + header + 3 + (i / 7) * row;
    g_autofree char *label = g_strdup_printf("%d", d);
    gboolean holiday = jp_holiday(year, month, d) != NULL;
    if (d == today) {
      cairo_set_source_rgb(cr, .85, .93, 1);
      cairo_arc(cr, cx + cell / 2, cy + row / 2, MIN(cell, row) / 2 - .5, 0, 2 * G_PI);
      cairo_fill(cr);
    }
    if (c == 0 || holiday)
      d == today ? cairo_set_source_rgb(cr, .8, .1, .1) : cairo_set_source_rgb(cr, 1, .55, .55);
    else if (c == 6)
      d == today ? cairo_set_source_rgb(cr, .1, .3, .8) : cairo_set_source_rgb(cr, .55, .72, 1);
    else
      d == today ? cairo_set_source_rgb(cr, .05, .1, .2) : cairo_set_source_rgb(cr, 1, 1, 1);
    text(self, cr, label, cx, cy + (row - size * 1.35) / 2, cell, size, PANGO_ALIGN_CENTER,
         d == today, 1);
  }
}

/* Everything over the backdrop. */
static void foreground(BshStandby *self, cairo_t *cr, int width, int height,
                       GDateTime *now, guint notice_count, const char *latest_summary)
{
  g_autofree char *date = g_date_time_format(now, self->date_format);
  g_autofree char *notices = notice_count ? g_strdup_printf("新着通知  %u件", notice_count) :
                                           g_strdup("新着通知はありません");
  double y = height - 110;
  cairo_save(cr);
  double date_y = 57;
  if (self->status_line) {
    cairo_set_source_rgb(cr, .78, .87, .93);
    text(self, cr, self->operator_name, 12, 32, width * .47, 10, PANGO_ALIGN_LEFT, FALSE, 1);
    text(self, cr, self->status_label, width * .48, 32, width * .52 - 12, 10, PANGO_ALIGN_RIGHT, FALSE, 1);
  } else {
    date_y = 30;
  }
  cairo_set_source_rgb(cr, 1, 1, 1);
  if (self->show_date)
    text(self, cr, date ? date : "", 8, date_y, width - 16, 14, PANGO_ALIGN_CENTER, FALSE, 1);
  if (self->calendar)
    calendar(self, cr, 10, self->show_date ? date_y + 23 : date_y, width - 20,
             notice_count || self->status_line ? MIN(height * .58, y - 8) : height * .6, now);
  /* With the status line hidden (KYF31) an empty notice box is left out too. */
  if (notice_count || self->status_line) {
    cairo_set_source_rgba(cr, 0, 0, 0, .42);
    cairo_rectangle(cr, 10, y, width - 20, 76); cairo_fill(cr);
    cairo_set_source_rgb(cr, .68, .84, .97);
    text(self, cr, notices, 20, y + 9, width - 40, 14, PANGO_ALIGN_LEFT, TRUE, 1);
    cairo_set_source_rgb(cr, 1, 1, 1);
    text(self, cr, notice_count ? latest_summary : "↑ 設定   ↓ 通知一覧", 20,
         y + 36, width - 40, 12, PANGO_ALIGN_LEFT, FALSE, 1);
  }
  if (self->message)
    text(self, cr, self->message, 10, height - 28, width - 20, 12, PANGO_ALIGN_CENTER, FALSE, 1);
  cairo_restore(cr);
}

/* Marks a canvas as holding this standby's last frame. */
static cairo_user_data_key_t canvas_key;

gboolean bsh_standby_draw_update(BshStandby *self, cairo_t *cr, int width, int height,
                                 GDateTime *now, guint notice_count, const char *latest_summary,
                                 gboolean reuse, cairo_rectangle_t *damage)
{
  cairo_surface_t *target = cairo_get_target(cr);
  double sx, sy;
  cairo_surface_get_device_scale(target, &sx, &sy);
  int dw = (int)(width * sx + .5), dh = (int)(height * sy + .5);
  reuse = reuse && cairo_surface_get_user_data(target, &canvas_key) == self;
  /* Orbit moves over the whole screen: no partial frames. */
  if (!self->flash && self->animate && self->animating && now) reuse = FALSE;
  cairo_rectangle_int_t changed;
  gboolean kept = update_backdrop(self, cr, width, height, now, &changed);
  g_autofree char *date = g_date_time_format(now, "%F");
  g_autofree char *key = g_strdup_printf("%dx%d@%gx%g|%s|%u|%s|%s|%s|%s|%d%d%d|%s|%s", width,
    height, sx, sy, date ? date : "", notice_count, latest_summary ? latest_summary : "",
    self->operator_name ? self->operator_name : "", self->status_label ? self->status_label : "",
    self->message ? self->message : "", self->status_line, self->calendar, self->show_date,
    self->font ? self->font : "", self->date_format ? self->date_format : "");
  if (self->overlay && g_strcmp0(key, self->overlay_key))
    g_clear_pointer(&self->overlay, cairo_surface_destroy);
  if (!self->overlay) {
    reuse = FALSE;
    self->overlay = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, dw, dh);
    if (cairo_surface_status(self->overlay) == CAIRO_STATUS_SUCCESS) {
      cairo_surface_set_device_scale(self->overlay, sx, sy);
      cairo_t *ocr = cairo_create(self->overlay);
      foreground(self, ocr, width, height, now, notice_count, latest_summary);
      cairo_destroy(ocr);
      g_free(self->overlay_key);
      self->overlay_key = g_steal_pointer(&key);
    } else {
      g_clear_pointer(&self->overlay, cairo_surface_destroy);
    }
  }
  if (!self->backdrop || !self->overlay) {
    /* Out of memory: draw directly. */
    if (self->backdrop) {
      cairo_save(cr);
      cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
      cairo_set_source_surface(cr, self->backdrop, 0, 0);
      cairo_paint(cr);
      cairo_restore(cr);
    } else {
      backdrop(self, cr, width, height);
    }
    foreground(self, cr, width, height, now, notice_count, latest_summary);
    cairo_surface_set_user_data(target, &canvas_key, NULL, NULL);
    return FALSE;
  }
  gboolean partial = reuse && kept;
  if (partial) {
    *damage = (cairo_rectangle_t){ changed.x / sx, changed.y / sy, changed.width / sx,
                                   changed.height / sy };
    cairo_rectangle(cr, damage->x, damage->y, damage->width, damage->height);
    cairo_clip(cr);
  }
  if (!partial || (changed.width > 0 && changed.height > 0)) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, self->backdrop, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_source_surface(cr, self->overlay, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    if (!self->flash && self->animate && self->animating && now) orbit(cr, width, height, now);
  }
  cairo_surface_set_user_data(target, &canvas_key, self, NULL);
  return partial;
}

void bsh_standby_draw(BshStandby *self, cairo_t *cr, int width, int height,
                      GDateTime *now, guint notice_count, const char *latest_summary)
{
  cairo_rectangle_t damage;
  cairo_save(cr);
  bsh_standby_draw_update(self, cr, width, height, now, notice_count, latest_summary, FALSE,
                          &damage);
  cairo_restore(cr);
}

void bsh_standby_draw_notices(BshStandby *self, cairo_t *cr, int width, int height,
                              const BshStandbyNotice *rows, guint count, guint selected)
{
  guint visible = MAX(1, (height - 128) / 78);
  guint start = count ? (MIN(selected, count - 1) / visible) * visible : 0;
  g_autofree char *heading = g_strdup_printf("新着通知  %u件", count);
  cairo_save(cr);
  background(self, cr, width, height, NULL);
  cairo_set_source_rgb(cr, 1, 1, 1);
  text(self, cr, heading, 12, 36, width - 24, 18, PANGO_ALIGN_LEFT, TRUE, 1);
  if (!count)
    text(self, cr, "新着通知はありません", 12, 110, width - 24, 14, PANGO_ALIGN_CENTER, FALSE, 1);
  for (guint i = start; i < MIN(count, start + visible); i++) {
    double y = 73 + (i - start) * 78;
    cairo_set_source_rgba(cr, i == selected ? .15 : 0, i == selected ? .38 : 0,
                         i == selected ? .55 : 0, .85);
    cairo_rectangle(cr, 8, y, width - 16, 73); cairo_fill(cr);
    cairo_set_source_rgb(cr, .67, .83, .94);
    text(self, cr, rows[i].app, 16, y + 4, width - 32, 10, PANGO_ALIGN_LEFT, FALSE, 1);
    cairo_set_source_rgb(cr, 1, 1, 1);
    text(self, cr, rows[i].summary, 16, y + 21, width - 32, 14, PANGO_ALIGN_LEFT, TRUE, 1);
    text(self, cr, rows[i].body, 16, y + 44, width - 32, 11, PANGO_ALIGN_LEFT, FALSE, 1);
  }
  if (self->message)
    text(self, cr, self->message, 10, height - 55, width - 20, 11, PANGO_ALIGN_CENTER, FALSE, 1);
  footer(self, cr, width, height, count ? "消去" : "", count ? "開く" : "", "戻る");
  cairo_restore(cr);
}
