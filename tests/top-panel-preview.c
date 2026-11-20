/* Headless visual fixture using the panel's actual theme and icon mapping. */
#include <bananui/bananui.h>
#include <glib-unix.h>
#include <pango/pangocairo.h>
#include <signal.h>
#include "layerwindow.h"
#include "cellular_icon.h"
static bWindow *window;
static bCard *card;
static bContent *cell;
static bBox *boxes[8];
static GMainLoop *loop;
static int state;
static int draw(void *event, void *data)
{
 bRenderCard(window, card);
 for (int i = 0; i < 6; i++)
  g_print("box %d: x=%.1f width=%.1f\n", i, boxes[i]->computed.left, boxes[i]->computed.width);
 return 1;
}
static const char *longest_mode(void)
{
 static const char *const labels[] = { "--", "あ", "ア", "Ab", "AB", "12", "ab" };
 PangoContext *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
 PangoLayout *layout = pango_layout_new(context);
 PangoFontDescription *font = pango_font_description_from_string("Open Sans");
 pango_font_description_set_absolute_size(font, 14 * PANGO_SCALE);
 pango_font_description_set_weight(font, PANGO_WEIGHT_MEDIUM);
 pango_layout_set_font_description(layout, font);
 int max = -1; const char *longest = labels[0];
 for (guint i = 0; i < G_N_ELEMENTS(labels); i++) {
  int width;
  pango_layout_set_text(layout, labels[i], -1);
  pango_layout_get_pixel_size(layout, &width, NULL);
  g_print("mode %s: %d px\n", labels[i], width);
  if (width > max) { max = width; longest = labels[i]; }
 }
 pango_font_description_free(font); g_object_unref(layout); g_object_unref(context);
 return longest;
}
static gboolean advance(gpointer data)
{
 static const int signals[] = {0, 1, 25, 50, 75, 75, 75, -1, -1};
 const char *icon = bsh_cellular_icon(state == 8, signals[state], TRUE,
                                      state != 5, state == 6 ? "umts" : "lte");
 bSetIcon(cell, icon, 16);
 bInvalidateWithChildren(card->box);
 bRequestFrame(window);
 state = (state + 1) % G_N_ELEMENTS(signals);
 return G_SOURCE_CONTINUE;
}
static gboolean stop(gpointer data) { g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
int main(void)
{
 bDefaultTheme(bLoadScript("themes/shell.ipt"));
 window = bCreateLayerWindow("panel preview", NULL, 0, 24, ZWLR_LAYER_SHELL_V1_LAYER_TOP,
  0, 0, 0, 0, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
  ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT, 24, 0);
 if (!window) return 1;
 card = bBuildCard(bDefaultTheme(NULL), "shell top panel", 8, boxes);
 bAddContent(boxes[0], bCreateIcon("document-edit-symbolic", 16));
 bAddContent(boxes[1], bCreateText(longest_mode()));
 bAddContent(boxes[2], bCreateText("23:59"));
 bAddContent(boxes[3], bCreateIcon("battery-full-charging-symbolic", 16));
 bAddContent(boxes[3], bCreateText("100%"));
 bAddContent(boxes[4], cell = bCreateEmpty());
 bAddContent(boxes[5], bCreateIcon("network-wireless-signal-excellent-symbolic", 16));
 bRegisterEventHandler(&window->redraw, draw, NULL);
 advance(NULL);
 g_unix_signal_add(SIGUSR1, advance, NULL);
 loop = g_main_loop_new(NULL, FALSE);
 g_unix_signal_add(SIGTERM, stop, NULL);
 g_main_loop_run(loop);
 bDestroyWindow(window); bDestroyCard(card); g_main_loop_unref(loop);
 return 0;
}
