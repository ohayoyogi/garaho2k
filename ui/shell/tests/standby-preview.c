/* SPDX-License-Identifier: GPL-3.0-or-later
 * Render the actual standby code without a compositor. Data here is UI test data.
 */
#include "standby.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
  if (argc < 3) {
    g_printerr("Usage: standby-preview CONFIG|- OUTPUT.png [notifications]\n");
    return 2;
  }
  g_autoptr(BshStandby) model = bsh_standby_new(g_str_equal(argv[1], "-") ? NULL : argv[1],
                                                "/nonexistent/power_supply", FALSE);
  /* STANDBY_PREVIEW_DATE=YYYY-MM-DD and STANDBY_PREVIEW_SIZE=WxH[@scale] */
  int year = 2026, month = 11, day = 9, w = 240, h = 427;
  double scale = 1;
  const char *date = g_getenv("STANDBY_PREVIEW_DATE"), *size = g_getenv("STANDBY_PREVIEW_SIZE");
  if (date) sscanf(date, "%d-%d-%d", &year, &month, &day);
  if (size) sscanf(size, "%dx%d@%lf", &w, &h, &scale);
  g_autoptr(GDateTime) now = g_date_time_new_local(year, month, day, 12, 34, 0);
  BshStandbyNotice notices[] = {
    { "カレンダー", "明日の予定", "10:00 打ち合わせ" },
    { "メッセージ", "新しいお知らせ", "確認したら消去できます" },
    { "アラーム", "タイマーが終了しました", "決定キーで開く" },
  };
  bsh_standby_set_cellular(model, "表示テスト", -1);
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                        (int)(w * scale + .5), (int)(h * scale + .5));
  cairo_surface_set_device_scale(surface, scale, scale);
  cairo_t *cr = cairo_create(surface);
  if (argc > 3)
    bsh_standby_draw_notices(model, cr, w, h, notices, G_N_ELEMENTS(notices), 0);
  else
    bsh_standby_draw(model, cr, w, h, now,
                     g_getenv("STANDBY_PREVIEW_NOTICES") ? atoi(g_getenv("STANDBY_PREVIEW_NOTICES")) :
                     G_N_ELEMENTS(notices), notices[0].summary);
  cairo_status_t status = cairo_surface_write_to_png(surface, argv[2]);
  cairo_destroy(cr); cairo_surface_destroy(surface);
  return status == CAIRO_STATUS_SUCCESS ? 0 : 1;
}
