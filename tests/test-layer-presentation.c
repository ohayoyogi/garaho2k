/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Visual regression: a slow opaque layer must never reveal the red client below. */
#include <bananui/window.h>
#include <glib-unix.h>
#include <signal.h>
#include "layerwindow.h"

static GMainLoop *loop;
static gboolean overlay;
static int draw(void *event, void *data)
{
  bWindow *window = data;
  /* Deliberately expose the interval after the layer backend clears its canvas. */
  if (overlay) g_usleep(120000);
  cairo_set_source_rgb(window->renderer, overlay ? 0 : 1, overlay ? 1 : 0, 0);
  cairo_paint(window->renderer);
  bRequestFrame(window);
  return 1;
}
static gboolean stop(gpointer data) { g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
int main(int argc, char **argv)
{
  overlay = argc < 2 || g_strcmp0(argv[1], "--underlay") != 0;
  bWindow *window = overlay ? bCreateLayerWindow("layer-presentation-test", NULL,
      0, 0, ZWLR_LAYER_SHELL_V1_LAYER_TOP, 0, 0, 0, 0,
      ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
      ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 0, 0) :
      bCreateWindow("red underlay", "org.bananui.LayerPresentationUnderlay");
  if (!window) return 1;
  bRegisterEventHandler(&window->redraw, draw, window);
  bRequestFrame(window);
  loop = g_main_loop_new(NULL, FALSE);
  g_unix_signal_add(SIGTERM, stop, NULL);
  g_main_loop_run(loop);
  bDestroyWindow(window); g_main_loop_unref(loop);
  return 0;
}
