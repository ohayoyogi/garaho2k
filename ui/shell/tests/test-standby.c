/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "standby.h"
#include <glib/gstdio.h>
#include <stdint.h>

static char *fixture;

static void write_attribute(const char *device, const char *attribute, const char *value)
{
  g_autofree char *directory = g_build_filename(fixture, device, NULL);
  g_autofree char *path = g_build_filename(directory, attribute, NULL);
  g_mkdir_with_parents(directory, 0700);
  g_assert_true(g_file_set_contents(path, value, -1, NULL));
}

static void test_power(void)
{
  g_autoptr(BshStandby) model = bsh_standby_new("/not-present/home.ini", fixture, FALSE);
  g_assert_cmpint(bsh_standby_battery_percent(model), ==, -1);
  g_assert_cmpstr(bsh_standby_battery_icon(model), ==, "battery-missing-symbolic");
  write_attribute("usb", "type", "USB\n");
  write_attribute("usb", "capacity", "100\n");
  write_attribute("battery", "type", "Battery\n");
  write_attribute("battery", "present", "1\n");
  write_attribute("battery", "capacity", "0\n");
  write_attribute("battery", "status", "Discharging\n");
  bsh_standby_refresh_power(model);
  g_assert_cmpint(bsh_standby_battery_percent(model), ==, 0);
  write_attribute("battery", "capacity", "73\n");
  write_attribute("battery", "status", "Charging\n");
  bsh_standby_refresh_power(model);
  g_assert_cmpint(bsh_standby_battery_percent(model), ==, 73);
  g_assert_nonnull(strstr(bsh_standby_power_label(model), "充電中"));
  const struct { const char *capacity, *status, *icon; } cases[] = {
    { "57", "Discharging", "battery-level-60-symbolic" },
    { "57", "Charging", "battery-level-60-charging-symbolic" },
    { "100", "Full", "battery-level-100-charged-symbolic" },
    { "8", "Discharging", "battery-level-10-symbolic" },
    { "14", "Not charging", "battery-level-10-symbolic" },
    { "15", "Discharging", "battery-level-20-symbolic" },
    { "100", "Charging", "battery-level-100-charged-symbolic" },
  };
  for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
    write_attribute("battery", "capacity", cases[i].capacity);
    write_attribute("battery", "status", cases[i].status);
    bsh_standby_refresh_power(model);
    g_assert_cmpstr(bsh_standby_battery_icon(model), ==, cases[i].icon);
  }
  const char *invalid[] = { "101", "-2", "32percent", "", "9999999999999999999999" };
  for (guint i = 0; i < G_N_ELEMENTS(invalid); i++) {
    write_attribute("battery", "capacity", invalid[i]);
    bsh_standby_refresh_power(model);
    g_assert_cmpint(bsh_standby_battery_percent(model), ==, -1);
  }
  write_attribute("battery", "capacity", "100");
  write_attribute("battery", "present", "0");
  bsh_standby_refresh_power(model);
  g_assert_cmpint(bsh_standby_battery_percent(model), ==, -1);
}

static void test_configuration(void)
{
  g_autofree char *config = g_build_filename(fixture, "home.ini", NULL);
  g_assert_true(g_file_set_contents(config,
    "[home]\nleft-app=test.desktop\nleft-label=連絡先\nright-app=micromidp.desktop\n"
    "wallpaper=missing-image.png\ndate-format=%Y年%m月%d日\n", -1, NULL));
  g_autoptr(BshStandby) model = bsh_standby_new(config, fixture, FALSE);
  g_assert_cmpstr(bsh_standby_shortcut(model, FALSE), ==, "test.desktop");
  g_assert_cmpstr(bsh_standby_shortcut_label(model, FALSE), ==, "連絡先");
  g_assert_true(g_file_set_contents(config, "this is not an ini file", -1, NULL));
  bsh_standby_reload(model);
  g_assert_cmpstr(bsh_standby_shortcut(model, FALSE), ==, "test.desktop");
  g_assert_true(g_file_set_contents(config, "[home]\nleft-label=電話\n", -1, NULL));
  bsh_standby_reload(model);
  g_assert_cmpstr(bsh_standby_shortcut(model, FALSE), ==, "");
  g_assert_cmpstr(bsh_standby_shortcut_label(model, FALSE), ==, "電話");
  g_remove(config);
}

static void test_render(void)
{
  g_autoptr(BshStandby) model = bsh_standby_new("/not-present/home.ini", fixture, FALSE);
  g_autoptr(GDateTime) now = g_date_time_new_local(2026, 11, 9, 12, 34, 0);
  const int sizes[][2] = { {240, 427}, {240, 320}, {480, 854} };
  BshStandbyNotice rows[13];
  for (guint i = 0; i < G_N_ELEMENTS(rows); i++)
    rows[i] = (BshStandbyNotice) { "アプリ", "長い日本語の通知件名を表示します", "通知本文 <not-markup>" };
  for (guint i = 0; i < G_N_ELEMENTS(sizes); i++) {
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sizes[i][0], sizes[i][1]);
    cairo_t *cr = cairo_create(surface);
    bsh_standby_draw(model, cr, sizes[i][0], sizes[i][1], now, 13, rows[0].summary);
    bsh_standby_draw_notices(model, cr, sizes[i][0], sizes[i][1], rows, 13, 12);
    bsh_standby_draw_notices(model, cr, sizes[i][0], sizes[i][1], NULL, 0, 0);
    g_assert_cmpint(cairo_status(cr), ==, CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
  }
}

static guint32 rendered_pixel(BshStandby *model, int x, int y)
{
  g_autoptr(GDateTime) now = g_date_time_new_local(2026, 11, 9, 12, 34, 0);
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 240, 427);
  cairo_t *cr = cairo_create(surface);
  bsh_standby_draw(model, cr, 240, 427, now, 0, "");
  cairo_surface_flush(surface);
  guint32 value = *(guint32 *)(cairo_image_surface_get_data(surface) +
                             y * cairo_image_surface_get_stride(surface) + x * 4);
  cairo_destroy(cr); cairo_surface_destroy(surface);
  return value;
}

static void test_wallpaper(void)
{
  g_autofree char *image = g_build_filename(fixture, "wallpaper.png", NULL);
  g_autofree char *config = g_build_filename(fixture, "home.ini", NULL);
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 20, 10);
  cairo_t *cr = cairo_create(surface);
  cairo_set_source_rgba(cr, 1, 0, 0, .5); cairo_paint(cr);
  g_assert_cmpint(cairo_surface_write_to_png(surface, image), ==, CAIRO_STATUS_SUCCESS);
  cairo_destroy(cr); cairo_surface_destroy(surface);
  g_assert_true(g_file_set_contents(config,
    "[home]\nwallpaper=wallpaper.png\nwallpaper-mode=cover\nwallpaper-animation=none\n", -1, NULL));
  g_autoptr(BshStandby) model = bsh_standby_new(config, fixture, FALSE);
  guint red_cover = (rendered_pixel(model, 1, 70) >> 16) & 255;
  g_assert_cmpuint(red_cover, >, 80);
  g_assert_cmpuint(red_cover, <, 120); /* Half-alpha red plus the dim overlay. */
  g_assert_true(g_file_set_contents(config,
    "[home]\nwallpaper=wallpaper.png\nwallpaper-mode=contain\nwallpaper-animation=none\n", -1, NULL));
  bsh_standby_reload(model);
  g_assert_cmpuint((rendered_pixel(model, 1, 70) >> 16) & 255, <, 25);
  g_assert_cmpuint((rendered_pixel(model, 1, 200) >> 16) & 255, >, 80);
  g_remove(image); g_remove(config);
}

static GBytes *render_at(BshStandby *model, GDateTime *now)
{
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 240, 427);
  cairo_t *cr = cairo_create(surface);
  bsh_standby_draw(model, cr, 240, 427, now, 0, "");
  cairo_surface_flush(surface);
  GBytes *bytes = g_bytes_new(cairo_image_surface_get_data(surface),
                              cairo_image_surface_get_stride(surface) * 427);
  cairo_destroy(cr); cairo_surface_destroy(surface);
  return bytes;
}

static void test_animation_time(void)
{
  g_autoptr(BshStandby) model = bsh_standby_new("/not-present/home.ini", fixture, FALSE);
  g_autoptr(GDateTime) now = g_date_time_new_local(2026, 11, 9, 12, 34, 17.0);
  g_autoptr(GDateTime) later = g_date_time_add(now, 250000);
  g_autoptr(GBytes) first = render_at(model, now);
  g_autoptr(GBytes) next = render_at(model, later);
  g_autoptr(GBytes) again = render_at(model, now);
  g_assert_true(g_bytes_equal(first, again)); /* No accumulated phase/state. */
  g_assert_false(g_bytes_equal(first, next)); /* Sub-second motion. */
  g_assert_cmpuint(bsh_standby_frame_interval(model), ==, 84);
  g_autofree char *clock = bsh_standby_format_clock(model, now);
  g_assert_cmpstr(clock, ==, "12:34"); /* Minutes by default, to repaint less. */
  g_assert_false(bsh_standby_clock_has_seconds(model));
  g_assert_cmpuint(bsh_standby_animation_seconds(model), ==, 10);
  /* At rest the orbit is not drawn, so the frame no longer follows the clock. */
  bsh_standby_set_animating(model, FALSE);
  g_autoptr(GBytes) still = render_at(model, now);
  g_autoptr(GBytes) still_later = render_at(model, later);
  g_assert_true(g_bytes_equal(still, still_later));
}

static void test_animation_configuration(void)
{
  g_autofree char *config = g_build_filename(fixture, "home.ini", NULL);
  g_assert_true(g_file_set_contents(config,
    "[home]\nwallpaper-animation=none\nclock-format=%H:%M\n", -1, NULL));
  g_autoptr(BshStandby) model = bsh_standby_new(config, fixture, FALSE);
  g_assert_cmpuint(bsh_standby_frame_interval(model), ==, 0);
  g_autoptr(GDateTime) now = g_date_time_new_local(2026, 11, 9, 12, 34, 17.0);
  g_autoptr(GDateTime) later = g_date_time_add_seconds(now, 1);
  g_autoptr(GBytes) first = render_at(model, now);
  g_autoptr(GBytes) next = render_at(model, later);
  g_assert_true(g_bytes_equal(first, next));
  g_autofree char *clock = bsh_standby_format_clock(model, now);
  g_assert_cmpstr(clock, ==, "12:34");
  const struct { const char *format; gboolean seconds; } clocks[] = {
    { "%H:%M", FALSE }, { "%H:%M:%S", TRUE }, { "%T", TRUE }, { "%-S", TRUE },
    { "%%S %H", FALSE }, { "%R", FALSE },
  };
  for (guint i = 0; i < G_N_ELEMENTS(clocks); i++) {
    g_autofree char *contents = g_strdup_printf("[home]\nclock-format=%s\n", clocks[i].format);
    g_assert_true(g_file_set_contents(config, contents, -1, NULL));
    bsh_standby_reload(model);
    g_assert_cmpint(bsh_standby_clock_has_seconds(model), ==, clocks[i].seconds);
  }
  const int seconds_requested[] = { 0, 30, -5, 100000 };
  const guint seconds_expected[] = { 0, 30, 0, 3600 };
  for (guint i = 0; i < G_N_ELEMENTS(seconds_requested); i++) {
    g_autofree char *contents = g_strdup_printf(
      "[home]\nanimation-seconds=%d\n", seconds_requested[i]);
    g_assert_true(g_file_set_contents(config, contents, -1, NULL));
    bsh_standby_reload(model);
    g_assert_cmpuint(bsh_standby_animation_seconds(model), ==, seconds_expected[i]);
  }
  const int requested[] = { 1000, -3, 0, 1 };
  const guint expected[] = { 34, 1000, 84, 1000 };
  for (guint i = 0; i < G_N_ELEMENTS(requested); i++) {
    g_autofree char *contents = g_strdup_printf(
      "[home]\nwallpaper-animation=orbit\nanimation-fps=%d\n", requested[i]);
    g_assert_true(g_file_set_contents(config, contents, -1, NULL));
    bsh_standby_reload(model);
    g_assert_cmpuint(bsh_standby_frame_interval(model), ==, expected[i]);
  }
  g_remove(config);
}

int main(int argc, char **argv)
{
  int result;
  g_test_init(&argc, &argv, NULL);
  fixture = g_dir_make_tmp("bananui-standby-test-XXXXXX", NULL);
  g_assert_nonnull(fixture);
  g_test_add_func("/standby/power", test_power);
  g_test_add_func("/standby/config-reload", test_configuration);
  g_test_add_func("/standby/render", test_render);
  g_test_add_func("/standby/wallpaper-alpha-cover-contain", test_wallpaper);
  g_test_add_func("/standby/animation-wall-clock", test_animation_time);
  g_test_add_func("/standby/animation-configuration", test_animation_configuration);
  result = g_test_run();
  const char *devices[] = { "usb", "battery" };
  const char *attributes[] = { "type", "present", "capacity", "status" };
  for (guint i = 0; i < G_N_ELEMENTS(devices); i++) {
    for (guint j = 0; j < G_N_ELEMENTS(attributes); j++) {
      g_autofree char *path = g_build_filename(fixture, devices[i], attributes[j], NULL);
      g_remove(path);
    }
    g_autofree char *path = g_build_filename(fixture, devices[i], NULL);
    g_rmdir(path);
  }
  g_rmdir(fixture); g_free(fixture);
  return result;
}
