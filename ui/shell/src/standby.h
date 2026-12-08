/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <gio/gio.h>
#include <cairo.h>

G_BEGIN_DECLS

#define BSH_TYPE_STANDBY (bsh_standby_get_type())
G_DECLARE_FINAL_TYPE(BshStandby, bsh_standby, BSH, STANDBY, GObject)

typedef struct {
  const char *app;
  const char *summary;
  const char *body;
} BshStandbyNotice;

/* NULL paths select XDG configuration and the real power_supply class, unless
 * BANANUI_TEST_POWER_SUPPLY_DIR overrides the latter for testing. */
BshStandby *bsh_standby_new(const char *config_path, const char *power_path,
                          gboolean watch_system);
void bsh_standby_stop(BshStandby *self);
void bsh_standby_reload(BshStandby *self);
void bsh_standby_refresh_power(BshStandby *self);
void bsh_standby_set_cellular(BshStandby *self, const char *operator_name,
                             int signal_percent);
/* Wi-Fi signal 0-100 while connected, -1 otherwise. */
void bsh_standby_set_wifi(BshStandby *self, int signal_percent);
const char *bsh_standby_operator_name(BshStandby *self);
int bsh_standby_cellular_signal(BshStandby *self);
void bsh_standby_set_cellular_technology(BshStandby *self, const char *technology);
const char *bsh_standby_cellular_technology(BshStandby *self);
int bsh_standby_wifi_signal(BshStandby *self);
const char *bsh_standby_shortcut(BshStandby *self, gboolean right);
const char *bsh_standby_shortcut_label(BshStandby *self, gboolean right);
const char *bsh_standby_power_label(BshStandby *self);
const char *bsh_standby_status_label(BshStandby *self);
int bsh_standby_battery_percent(BshStandby *self);
const char *bsh_standby_battery_icon(BshStandby *self);
guint bsh_standby_frame_interval(BshStandby *self);
guint bsh_standby_animation_seconds(BshStandby *self);
void bsh_standby_flash_pause(BshStandby *self);
void bsh_standby_set_animating(BshStandby *self, gboolean animating);
gboolean bsh_standby_clock_has_seconds(BshStandby *self);
char *bsh_standby_format_clock(BshStandby *self, GDateTime *now);
void bsh_standby_message(BshStandby *self, const char *message);
void bsh_standby_draw(BshStandby *self, cairo_t *cr, int width, int height,
                      GDateTime *now, guint notice_count,
                      const char *latest_summary);
/* Like bsh_standby_draw. With reuse (the canvas holds what the last call drew, and
 * nothing else changed it), only what changed is drawn: returns TRUE, *damage (surface
 * units, possibly empty) is that part and the clip is set to it, so that the caller's
 * own drawing on top stays within it too. FALSE: everything was drawn. */
gboolean bsh_standby_draw_update(BshStandby *self, cairo_t *cr, int width, int height,
                                 GDateTime *now, guint notice_count,
                                 const char *latest_summary, gboolean reuse,
                                 cairo_rectangle_t *damage);
void bsh_standby_draw_notices(BshStandby *self, cairo_t *cr, int width,
                              int height, const BshStandbyNotice *rows,
                              guint count, guint selected);

G_END_DECLS
