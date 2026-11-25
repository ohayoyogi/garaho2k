// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <glib-unix.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>
#include <string.h>
#include "virtual-keyboard-client.h"

static struct { const char *name; unsigned code; } names[] = {
#include "key-names.h"
};
typedef struct { const char *role, *label; unsigned code; } Key;
static Key keys[] = {
 {"soft-left","機能",KEY_F1}, {"soft-right","メニュー",KEY_F2},
 {"mail","✉",KEY_F3}, {"browser","🌐",KEY_F4},
 {"up","▲",KEY_UP}, {"left","◀",KEY_LEFT}, {"ok","OK",KEY_ENTER}, {"right","▶",KEY_RIGHT}, {"down","▼",KEY_DOWN},
 {"call","通話",KEY_F9}, {"clear","クリア",KEY_BACKSPACE}, {"end","終話\n電源",KEY_F10},
 {"1","1  あ",KEY_1}, {"2","2  か\nABC",KEY_2}, {"3","3  さ\nDEF",KEY_3},
 {"4","4  た\nGHI",KEY_4}, {"5","5  な\nJKL",KEY_5}, {"6","6  は\nMNO",KEY_6},
 {"7","7  ま\nPQRS",KEY_7}, {"8","8  や\nTUV",KEY_8}, {"9","9  ら\nWXYZ",KEY_9},
 {"star","＊  ゛゜",KEY_KPASTERISK}, {"0","0  わ",KEY_0}, {"pound","＃  文字",KEY_KPSLASH},
 {"user1","F1",KEY_F5}, {"user2","F2",KEY_F6}, {"user3","F3",KEY_F7}, {"side","側面",KEY_F8}
};
static struct wl_display *display;
static struct wl_seat *seat;
static struct zwp_virtual_keyboard_manager_v1 *manager;
static struct zwp_virtual_keyboard_v1 *keyboard;
static GtkWidget *status;
static guint watch_id;
static gboolean held[KEY_MAX+1];
static gboolean script_started;

static void send_key(unsigned code, gboolean down) {
 if (!keyboard || code > KEY_MAX || held[code] == down) return;
 held[code] = down;
 zwp_virtual_keyboard_v1_key(keyboard, (uint32_t)(g_get_monotonic_time()/1000), code, down);
 wl_display_flush(display);
}
static void disconnect_target(void) {
 if (watch_id) { g_source_remove(watch_id); watch_id=0; }
 if (keyboard) zwp_virtual_keyboard_v1_destroy(keyboard);
 if (manager) zwp_virtual_keyboard_manager_v1_destroy(manager);
 if (seat) wl_seat_destroy(seat);
 if (display) wl_display_disconnect(display);
 keyboard=NULL; manager=NULL; seat=NULL; display=NULL;
 memset(held,0,sizeof held);
 gtk_label_set_text(GTK_LABEL(status), "エミュレータに接続できません");
}
static void global(void *data, struct wl_registry *reg, uint32_t id, const char *iface, uint32_t version) {
 (void)data; (void)version;
 if (!strcmp(iface, wl_seat_interface.name) && !seat) seat=wl_registry_bind(reg,id,&wl_seat_interface,1);
 if (!strcmp(iface, zwp_virtual_keyboard_manager_v1_interface.name) && !manager) manager=wl_registry_bind(reg,id,&zwp_virtual_keyboard_manager_v1_interface,1);
}
static void global_remove(void *data, struct wl_registry *reg, uint32_t id) { (void)data; (void)reg; (void)id; }
static const struct wl_registry_listener registry_listener={global,global_remove};
static gboolean display_ready(gint fd, GIOCondition condition, gpointer data) {
 (void)fd; (void)data;
 if ((condition & (G_IO_HUP|G_IO_ERR|G_IO_NVAL)) || wl_display_dispatch(display)<0) { watch_id=0; disconnect_target(); return G_SOURCE_REMOVE; }
 return G_SOURCE_CONTINUE;
}
typedef struct { char **parts; unsigned index; unsigned code; gboolean release; } Script;
static gboolean script_step(gpointer data) {
 Script *s=data;
 if (s->release) { send_key(s->code,FALSE); s->release=FALSE; s->index++; }
 if (!s->parts[s->index]) { g_strfreev(s->parts); g_free(s); return G_SOURCE_REMOVE; }
 char **item=g_strsplit(s->parts[s->index],":",2); double delay=item[1]?g_ascii_strtod(item[1],NULL):0.1;
 if (!strcmp(item[0],"wait")) { s->index++; g_strfreev(item); g_timeout_add((guint)(CLAMP(delay,0.01,60)*1000),script_step,s); return G_SOURCE_REMOVE; }
 for (guint i=0;i<G_N_ELEMENTS(keys);i++) if (!strcmp(keys[i].role,item[0])) { s->code=keys[i].code; s->release=TRUE; g_printerr("keypad-test: %s\n", item[0]); send_key(s->code,TRUE); break; }
 g_strfreev(item);
 if (!s->release) { s->index++; g_timeout_add(1,script_step,s); }
 else g_timeout_add((guint)(CLAMP(delay,0.01,60)*1000),script_step,s);
 return G_SOURCE_REMOVE;
}
static gboolean connect_target(gpointer unused) {
 (void)unused;
 if (display) return G_SOURCE_CONTINUE;
 const char *target=g_getenv("BANANUI_EMU_TARGET");
 if (!target || target[0]!='/') return G_SOURCE_CONTINUE;
 display=wl_display_connect(target);
 if (!display) return G_SOURCE_CONTINUE;
 struct wl_registry *reg=wl_display_get_registry(display);
 wl_registry_add_listener(reg,&registry_listener,NULL);
 if (wl_display_roundtrip(display)<0 || !seat || !manager) { wl_registry_destroy(reg); disconnect_target(); return G_SOURCE_CONTINUE; }
 wl_registry_destroy(reg);
 struct xkb_context *ctx=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
 struct xkb_rule_names rules={.rules="evdev",.layout="bananui-emu"};
 struct xkb_keymap *map=ctx?xkb_keymap_new_from_names(ctx,&rules,XKB_KEYMAP_COMPILE_NO_FLAGS):NULL;
 char *text=map?xkb_keymap_get_as_string(map,XKB_KEYMAP_FORMAT_TEXT_V1):NULL;
 int fd=memfd_create("bananui-keymap",MFD_CLOEXEC);
 size_t len=text?strlen(text)+1:0;
 if (!text || fd<0 || write(fd,text,len)!=(ssize_t)len) {
  if (fd>=0) close(fd);
  free(text);
  if (map) xkb_keymap_unref(map);
  if (ctx) xkb_context_unref(ctx);
  disconnect_target(); return G_SOURCE_CONTINUE;
 }
 keyboard=zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(manager,seat);
 zwp_virtual_keyboard_v1_keymap(keyboard,WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,fd,len);
 close(fd); free(text); xkb_keymap_unref(map); xkb_context_unref(ctx);
 if (wl_display_flush(display)<0) { disconnect_target(); return G_SOURCE_CONTINUE; }
 gtk_label_set_text(GTK_LABEL(status), "接続済み");
 watch_id=g_unix_fd_add(wl_display_get_fd(display),G_IO_IN|G_IO_HUP|G_IO_ERR,display_ready,NULL);
 const char *script=g_getenv("BANANUI_EMU_KEYPAD_SCRIPT");
 if (script && !script_started) { Script *s=g_new0(Script,1); s->parts=g_strsplit(script,",",-1); script_started=TRUE; g_timeout_add(1000,script_step,s); }
 return G_SOURCE_CONTINUE;
}
static void pressed(GtkGestureClick *gesture, int n, double x, double y, gpointer data) { (void)gesture;(void)n;(void)x;(void)y; send_key(((Key*)data)->code,TRUE); }
static void released(GtkGestureClick *gesture, int n, double x, double y, gpointer data) { (void)gesture;(void)n;(void)x;(void)y; send_key(((Key*)data)->code,FALSE); }
static void cancelled(GtkGesture *gesture, GdkEventSequence *seq, gpointer data) { (void)gesture;(void)seq; send_key(((Key*)data)->code,FALSE); }
static gboolean pc_press(GtkEventControllerKey *c,guint val,guint code,GdkModifierType state,gpointer data) { (void)c;(void)val;(void)state;(void)data; if(code>=8) send_key(code-8,TRUE); return TRUE; }
static void pc_release(GtkEventControllerKey *c,guint val,guint code,GdkModifierType state,gpointer data) { (void)c;(void)val;(void)state;(void)data; if(code>=8) send_key(code-8,FALSE); }
static void focus_leave(GtkEventControllerFocus *c,gpointer data) { (void)c;(void)data; for(unsigned i=0;i<=KEY_MAX;i++) if(held[i]) send_key(i,FALSE); }
static void load_profile(void) {
 GKeyFile *file=g_key_file_new(); const char *path=g_getenv("BANANUI_DEVICE_PROFILE");
 if (path && g_key_file_load_from_file(file,path,G_KEY_FILE_NONE,NULL)) for(guint i=0;i<G_N_ELEMENTS(keys);i++) {
  char *value=g_key_file_get_string(file,"keys",keys[i].role,NULL); if (!value) continue;
  char **v=g_strsplit(value,",",2); char *name=g_strstrip(v[0]);
  for(guint j=0;j<G_N_ELEMENTS(names);j++) if(!strcmp(name,names[j].name)) { keys[i].code=names[j].code; break; }
  g_strfreev(v); g_free(value);
 }
 g_key_file_unref(file);
}
static void activate(GtkApplication *app, gpointer data) {
 (void)data; load_profile(); GtkWidget *window=gtk_application_window_new(app);
 gtk_window_set_title(GTK_WINDOW(window),"電話キー"); gtk_window_set_default_size(GTK_WINDOW(window),480,720);
 GtkCssProvider *css=gtk_css_provider_new();
 gtk_css_provider_load_from_string(css,"window {background: #292d36;} .body {background: linear-gradient(to bottom,#6b707b,#343840); border: 3px solid #9ca0aa; border-radius: 32px; padding: 18px;} button {background: linear-gradient(to bottom,#f6f7f8,#c5c8d0); color:#20242b; border-radius: 12px; font-weight:bold; min-height: 0; padding: 2px; font-size: 14px;} button:active {background: #929bac;} .call {color:#167638;} .end {color:#b1232d;} .nav {border-radius: 30px;} label.status {color: white;}");
 gtk_style_context_add_provider_for_display(gdk_display_get_default(),GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION); g_object_unref(css);
 GtkWidget *outer=gtk_box_new(GTK_ORIENTATION_VERTICAL,6); gtk_widget_set_margin_start(outer,12); gtk_widget_set_margin_end(outer,12); gtk_widget_set_margin_top(outer,12); gtk_widget_set_margin_bottom(outer,12); gtk_window_set_child(GTK_WINDOW(window),outer);
 status=gtk_label_new("エミュレータに接続できません"); gtk_widget_add_css_class(status,"status"); gtk_box_append(GTK_BOX(outer),status);
 GtkWidget *grid=gtk_grid_new(); gtk_widget_add_css_class(grid,"body"); gtk_grid_set_row_spacing(GTK_GRID(grid),5); gtk_grid_set_column_spacing(GTK_GRID(grid),5); gtk_grid_set_row_homogeneous(GTK_GRID(grid),TRUE); gtk_grid_set_column_homogeneous(GTK_GRID(grid),TRUE); gtk_widget_set_vexpand(grid,TRUE); gtk_box_append(GTK_BOX(outer),grid);
 // Six columns allow the navigation cluster and the numeric keys to align.
 int pos[][4]={{0,0,3,1},{3,0,3,1},{0,1,3,1},{3,1,3,1},{2,2,2,1},{0,3,2,1},{2,3,2,1},{4,3,2,1},{2,4,2,1},{0,5,2,1},{2,5,2,1},{4,5,2,1},{0,6,2,1},{2,6,2,1},{4,6,2,1},{0,7,2,1},{2,7,2,1},{4,7,2,1},{0,8,2,1},{2,8,2,1},{4,8,2,1},{0,9,2,1},{2,9,2,1},{4,9,2,1},{0,10,2,1},{2,10,2,1},{4,10,2,1},{5,2,1,1}};
 for(guint i=0;i<G_N_ELEMENTS(keys);i++) {
  GtkWidget *b=gtk_button_new_with_label(keys[i].label);
  if (i==3) gtk_button_set_icon_name(GTK_BUTTON(b), "web-browser-symbolic");
  gtk_widget_set_focusable(b,FALSE);
  if(i>=4&&i<=8) gtk_widget_add_css_class(b,"nav");
  if(i==9) gtk_widget_add_css_class(b,"call");
  if(i==11) gtk_widget_add_css_class(b,"end");
  gtk_grid_attach(GTK_GRID(grid),b,pos[i][0],pos[i][1],pos[i][2],pos[i][3]);
  GtkGesture *g=gtk_gesture_click_new(); gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(g),GTK_PHASE_CAPTURE); gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(g),0); g_signal_connect(g,"pressed",G_CALLBACK(pressed),&keys[i]); g_signal_connect(g,"released",G_CALLBACK(released),&keys[i]); g_signal_connect(g,"cancel",G_CALLBACK(cancelled),&keys[i]); gtk_widget_add_controller(b,GTK_EVENT_CONTROLLER(g));
 }
 GtkEventController *key=gtk_event_controller_key_new(); g_signal_connect(key,"key-pressed",G_CALLBACK(pc_press),NULL); g_signal_connect(key,"key-released",G_CALLBACK(pc_release),NULL); gtk_widget_add_controller(window,key);
 GtkEventController *focus=gtk_event_controller_focus_new(); g_signal_connect(focus,"leave",G_CALLBACK(focus_leave),NULL); gtk_widget_add_controller(window,focus);
 gtk_window_present(GTK_WINDOW(window)); connect_target(NULL); g_timeout_add_seconds(1,connect_target,NULL);
}
int main(int argc,char **argv) { GtkApplication *app=gtk_application_new("org.bananui.Emulator.Keypad",G_APPLICATION_NON_UNIQUE); g_signal_connect(app,"activate",G_CALLBACK(activate),NULL); int result=g_application_run(G_APPLICATION(app),argc,argv); g_object_unref(app); return result; }
