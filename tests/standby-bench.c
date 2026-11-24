/* SPDX-License-Identifier: GPL-3.0-or-later
 * Time the standby with a Flash wallpaper: the shared frame changes in a small square each
 * iteration, like a mostly still standby SWF. Usage: standby-bench CONFIG WxH@SCALE N [v1]
 * Without v1, frames are BFW2 with their damage and the canvas is reused; at the end it is
 * compared with a fresh full drawing.
 * The config's flash-command must keep running without drawing (e.g. a sleeping script);
 * this program writes the frames itself.
 */
#include "standby.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv)
{
  if (argc < 4) {
    g_printerr("Usage: standby-bench CONFIG WxH@SCALE N\n");
    return 2;
  }
  int w = 192, h = 311, n = atoi(argv[3]);
  double scale = 2.5;
  sscanf(argv[2], "%dx%d@%lf", &w, &h, &scale);
  g_autoptr(BshStandby) model = bsh_standby_new(argv[1], "/nonexistent/power_supply", FALSE);
  bsh_standby_set_animating(model, TRUE);
  g_autofree char *path = g_build_filename(g_get_user_runtime_dir(), "standby-flash.frame", NULL);
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                        (int)(w * scale + .5), (int)(h * scale + .5));
  cairo_surface_set_device_scale(surface, scale, scale);
  cairo_t *cr = cairo_create(surface);
  g_autoptr(GDateTime) now = g_date_time_new_now_local();
  /* The first draw starts the (dummy) player, which removes any old frame. */
  bsh_standby_draw(model, cr, w, h, now, 0, "");
  gboolean v1 = argc > 4 && !strcmp(argv[4], "v1");
  gsize hdr_len = v1 ? 24 : 48;
  /* The frame is at device pixels unless the config says flash-resolution=surface. */
  int fw = getenv("BENCH_SURFACE") ? w : (int)(w * scale + .5);
  int fh = getenv("BENCH_SURFACE") ? h : (int)(h * scale + .5);
  gsize len = hdr_len + (gsize)fw * fh * 4;
  int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
  if (fd < 0 || ftruncate(fd, len)) { perror(path); return 1; }
  guint8 *map = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  guint32 *hdr = (guint32 *)map;
  memcpy(map, v1 ? "BFW1" : "BFW2", 4);
  hdr[1] = fw; hdr[2] = fh; hdr[3] = fw * 4; hdr[4] = 1;
  memset(map + hdr_len, 0x40, len - hdr_len);
  gint64 total = 0;
  for (int i = 0; i < n; i++) {
    guint32 *px = (guint32 *)(map + hdr_len);
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++)
        px[(20 + y) * fw + 20 + x] = 0xff000000 | (i * 0x10101);
    if (!v1) {
      hdr[6] = i ? 2u * i : 0;
      hdr[7] = 20; hdr[8] = 20; hdr[9] = 28; hdr[10] = 28;
    }
    __atomic_store_n(hdr + 5, 2u * (i + 1), __ATOMIC_RELEASE);
    gint64 t0 = g_get_monotonic_time();
    cairo_rectangle_t damage;
    cairo_save(cr);
    bsh_standby_draw_update(model, cr, w, h, now, 0, "", !v1, &damage);
    cairo_restore(cr);
    cairo_surface_flush(surface);
    total += g_get_monotonic_time() - t0;
  }
  printf("%.2f ms per frame over %d frames\n", total / 1000.0 / MAX(n, 1), n);
  if (!v1) {
    cairo_surface_t *ref = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
      cairo_image_surface_get_width(surface), cairo_image_surface_get_height(surface));
    cairo_surface_set_device_scale(ref, scale, scale);
    cairo_t *rcr = cairo_create(ref);
    bsh_standby_draw(model, rcr, w, h, now, 0, "");
    cairo_surface_flush(ref);
    int stride = cairo_image_surface_get_stride(ref), bad = 0;
    for (int y = 0; y < cairo_image_surface_get_height(ref); y++)
      bad += memcmp(cairo_image_surface_get_data(ref) + y * stride,
                    cairo_image_surface_get_data(surface) + y * stride, stride) != 0;
    printf("rows differing from a full drawing: %d\n", bad);
    cairo_destroy(rcr); cairo_surface_destroy(ref);
  }
  cairo_destroy(cr); cairo_surface_destroy(surface);
  munmap(map, len);
  return 0;
}
