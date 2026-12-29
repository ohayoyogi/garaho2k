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
#include <math.h>
#include "virtual-keyboard-client.h"
#include "screencopy-client.h"
#include <fcntl.h>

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
static GtkWidget *canvas;
static struct zwlr_screencopy_manager_v1 *capture_manager;
static struct zwlr_screencopy_frame_v1 *capture_frame;
static struct wl_output *output;
static uint32_t output_id;
static gboolean output_gone;
static struct wl_shm *shm;
static gboolean one_window;
static cairo_surface_t *screen;
static void *pending_pixels;
static size_t pending_size;
static int pending_width, pending_height, pending_stride;
static uint32_t frame_flags;
static guint capture_timer;
static gboolean capture_next(gpointer unused);
static void clear_pending(void) {
 if (pending_pixels) munmap(pending_pixels,pending_size);
 pending_pixels=NULL; pending_size=0;
}
static void frame_buffer(void *data, struct zwlr_screencopy_frame_v1 *frame, uint32_t format, uint32_t width, uint32_t height, uint32_t stride) {
 (void)data;
 if ((format!=WL_SHM_FORMAT_XRGB8888 && format!=WL_SHM_FORMAT_ARGB8888) || !width || !height || stride<width*4 || height>SIZE_MAX/stride) { zwlr_screencopy_frame_v1_destroy(frame); capture_frame=NULL; capture_timer=g_timeout_add(1000,capture_next,NULL); return; }
 size_t size=(size_t)stride*height;
 int fd=memfd_create("bananui-screen",MFD_CLOEXEC);
 if (fd<0 || ftruncate(fd,size)<0) { if(fd>=0) close(fd); zwlr_screencopy_frame_v1_destroy(frame); capture_frame=NULL; capture_timer=g_timeout_add(1000,capture_next,NULL); return; }
 void *pixels=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
 if (pixels==MAP_FAILED) { close(fd); zwlr_screencopy_frame_v1_destroy(frame); capture_frame=NULL; capture_timer=g_timeout_add(1000,capture_next,NULL); return; }
 struct wl_shm_pool *pool=wl_shm_create_pool(shm,fd,size);
 struct wl_buffer *buffer=wl_shm_pool_create_buffer(pool,0,width,height,stride,format);
 wl_shm_pool_destroy(pool); close(fd);
 pending_pixels=pixels; pending_size=size; pending_width=width; pending_height=height; pending_stride=stride;
 if (screen) zwlr_screencopy_frame_v1_copy_with_damage(frame,buffer);
 else zwlr_screencopy_frame_v1_copy(frame,buffer);
 wl_buffer_destroy(buffer);
 wl_display_flush(display);
}
static void frame_flags_cb(void *data, struct zwlr_screencopy_frame_v1 *frame, uint32_t flags) { (void)data; (void)frame; frame_flags=flags; }
static void frame_ready(void *data, struct zwlr_screencopy_frame_v1 *frame, uint32_t hi, uint32_t lo, uint32_t ns) {
 (void)data; (void)hi; (void)lo; (void)ns;
 cairo_surface_t *next=cairo_image_surface_create(CAIRO_FORMAT_RGB24,pending_width,pending_height);
 cairo_surface_flush(next);
 unsigned char *dst=cairo_image_surface_get_data(next);
 int stride=cairo_image_surface_get_stride(next);
 for(int y=0;y<pending_height;y++) memcpy(dst+y*stride,(char *)pending_pixels+((frame_flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT)?pending_height-1-y:y)*pending_stride,pending_width*4);
 cairo_surface_mark_dirty(next); if(screen) cairo_surface_destroy(screen); screen=next; clear_pending();
 zwlr_screencopy_frame_v1_destroy(frame); capture_frame=NULL; gtk_widget_queue_draw(canvas);
 capture_timer=g_timeout_add(34,capture_next,NULL);
}
static void frame_failed(void *data, struct zwlr_screencopy_frame_v1 *frame) { (void)data; clear_pending(); zwlr_screencopy_frame_v1_destroy(frame); capture_frame=NULL; capture_timer=g_timeout_add(1000,capture_next,NULL); }
static void frame_damage(void *data, struct zwlr_screencopy_frame_v1 *frame, uint32_t x, uint32_t y, uint32_t w, uint32_t h) { (void)data;(void)frame;(void)x;(void)y;(void)w;(void)h; }
static const struct zwlr_screencopy_frame_v1_listener frame_listener={.buffer=frame_buffer,.flags=frame_flags_cb,.ready=frame_ready,.failed=frame_failed,.damage=frame_damage};
static gboolean capture_next(gpointer unused) {
 (void)unused; capture_timer=0;
 if (!display || !capture_manager || !output || !shm) return G_SOURCE_REMOVE;
 frame_flags=0; capture_frame=zwlr_screencopy_manager_v1_capture_output(capture_manager,0,output);
 zwlr_screencopy_frame_v1_add_listener(capture_frame,&frame_listener,NULL); wl_display_flush(display); return G_SOURCE_REMOVE;
}
static int mouse_key=-1, hover_key=-1;

static void send_key(unsigned code, gboolean down) {
 if (!keyboard || code > KEY_MAX || held[code] == down) return;
 held[code] = down;
 if (canvas) gtk_widget_queue_draw(canvas);
 zwp_virtual_keyboard_v1_key(keyboard, (uint32_t)(g_get_monotonic_time()/1000), code, down);
 wl_display_flush(display);
}
static void disconnect_target(void) {
 if (watch_id) { g_source_remove(watch_id); watch_id=0; }
 if (capture_timer) { g_source_remove(capture_timer); capture_timer=0; }
 if (capture_frame) { zwlr_screencopy_frame_v1_destroy(capture_frame); capture_frame=NULL; }
 clear_pending();
 if (screen) { cairo_surface_destroy(screen); screen=NULL; }
 if (capture_manager) zwlr_screencopy_manager_v1_destroy(capture_manager);
 if (output) wl_output_destroy(output);
 if (shm) wl_shm_destroy(shm);
 capture_manager=NULL; output=NULL; shm=NULL;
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
 if (!strcmp(iface, zwlr_screencopy_manager_v1_interface.name) && version>=2 && !capture_manager) capture_manager=wl_registry_bind(reg,id,&zwlr_screencopy_manager_v1_interface,2);
 if (!strcmp(iface, wl_output_interface.name) && !output) { output=wl_registry_bind(reg,id,&wl_output_interface,1); output_id=id; }
 if (!strcmp(iface, wl_shm_interface.name) && !shm) shm=wl_registry_bind(reg,id,&wl_shm_interface,1);
 if (!strcmp(iface, wl_seat_interface.name) && !seat) seat=wl_registry_bind(reg,id,&wl_seat_interface,1);
 if (!strcmp(iface, zwp_virtual_keyboard_manager_v1_interface.name) && !manager) manager=wl_registry_bind(reg,id,&zwp_virtual_keyboard_manager_v1_interface,1);
}
static void global_remove(void *data, struct wl_registry *reg, uint32_t id) { (void)data; (void)reg; if (output && id==output_id) output_gone=TRUE; }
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
 if (one_window && capture_manager && output && shm) capture_next(NULL);
 const char *script=g_getenv("BANANUI_EMU_KEYPAD_SCRIPT");
 if (script && !script_started) { Script *s=g_new0(Script,1); s->parts=g_strsplit(script,",",-1); script_started=TRUE; g_timeout_add(1000,script_step,s); }
 return G_SOURCE_CONTINUE;
}
/* All geometry uses the same logical coordinate system for painting and hit tests. */
static void coords(GtkWidget *w, double *x, double *y) {
 double total=one_window?1100:570;
 double scale=MIN(gtk_widget_get_width(w)/360.0,gtk_widget_get_height(w)/total);
 *x=(*x-(gtk_widget_get_width(w)-360*scale)/2)/scale;
 *y=(*y-(gtk_widget_get_height(w)-total*scale)/2)/scale-(one_window?530:0);
}
static gboolean inside(double x,double y,double bx,double by,double w,double h,double r) {
 if (x<bx || x>bx+w || y<by || y>by+h) return FALSE;
 double cx=CLAMP(x,bx+r,bx+w-r), cy=CLAMP(y,by+r,by+h-r);
 return (x-cx)*(x-cx)+(y-cy)*(y-cy)<=r*r;
}
/* Layout: the four upper keys sit on the corners of a rectangle around the D-pad (soft keys
 * above, mail and browser below); call, clear and end form a row over 1, 2 and 3. */
#define PAD_X 180
#define PAD_Y 116
#define CORNER_W 76
#define CORNER_H 34
#define ROW_Y 182
static int hit(double x,double y) {
 if (inside(x,y,48,57,CORNER_W,CORNER_H,12)) return 0;
 if (inside(x,y,312-CORNER_W,57,CORNER_W,CORNER_H,12)) return 1;
 if (inside(x,y,48,141,CORNER_W,CORNER_H,12)) return 2;
 if (inside(x,y,312-CORNER_W,141,CORNER_W,CORNER_H,12)) return 3;
 double dx=x-PAD_X,dy=y-PAD_Y, d=dx*dx+dy*dy;
 if (d<=22*22) return 6;
 if (d<=55*55 && d>=25*25) return fabs(dx)>fabs(dy)?(dx<0?5:7):(dy<0?4:8);
 if (inside(x,y,48,ROW_Y,84,36,10)) return 9;
 if (inside(x,y,136,ROW_Y,84,36,10)) return 10;
 if (inside(x,y,224,ROW_Y,84,36,10)) return 11;
 for (int j=0;j<12;j++) { int col=j%3,row=j/3; double by=226+56*row+(row==3?(col==1?4:2):0); if(inside(x,y,48+88*col,by,84,52,9)) return 12+j; }
 for (int j=0;j<3;j++) if(inside(x,y,96+j*56,466,50,24,9)) return 24+j;
 if (inside(x,y,326,120,12,66,5)) return 27;
 return -1;
}
static void rounded(cairo_t *cr,double x,double y,double w,double h,double r) {
 cairo_new_sub_path(cr); cairo_arc(cr,x+w-r,y+r,r,-G_PI/2,0); cairo_arc(cr,x+w-r,y+h-r,r,0,G_PI/2); cairo_arc(cr,x+r,y+h-r,r,G_PI/2,G_PI); cairo_arc(cr,x+r,y+r,r,G_PI,3*G_PI/2); cairo_close_path(cr);
}
static void color(cairo_t *cr,double r,double g,double b) { cairo_set_source_rgb(cr,r,g,b); }
static void label(cairo_t *cr,const char *text,double x,double y,int size,gboolean bold,double r,double g,double b) {
 PangoLayout *layout=pango_cairo_create_layout(cr); PangoFontDescription *font=pango_font_description_new();
 pango_font_description_set_family(font,"Sans"); pango_font_description_set_absolute_size(font,size*PANGO_SCALE); if(bold) pango_font_description_set_weight(font,PANGO_WEIGHT_BOLD);
 pango_layout_set_font_description(layout,font); pango_layout_set_text(layout,text,-1); int w,h; pango_layout_get_pixel_size(layout,&w,&h); color(cr,r,g,b); cairo_move_to(cr,x-w/2.0,y-h/2.0); pango_cairo_show_layout(cr,layout); pango_font_description_free(font); g_object_unref(layout);
}
static void cap(cairo_t *cr,int i,double x,double y,double w,double h,double radius) {
 gboolean down=held[keys[i].code]; y+=down?1:0;
 rounded(cr,x,y+2,w,h,radius); color(cr,.13,.15,.17); cairo_fill(cr);
 rounded(cr,x,y,w,h,radius); cairo_pattern_t *pat=cairo_pattern_create_linear(0,y,0,y+h);
 double a=down?.39:(hover_key==i?.88:.78), b=down?.32:(hover_key==i?.71:.62);
 cairo_pattern_add_color_stop_rgb(pat,0,a,a+.01,a+.02); cairo_pattern_add_color_stop_rgb(pat,1,b,b+.01,b+.02); cairo_set_source(cr,pat); cairo_fill_preserve(cr); cairo_pattern_destroy(pat); color(cr,.25,.27,.29); cairo_set_line_width(cr,1); cairo_stroke(cr);
}
static void draw(GtkDrawingArea *area,cairo_t *cr,int width,int height,gpointer data) {
 (void)area;(void)data; double total=one_window?1100:570; double scale=MIN(width/360.0,height/total); cairo_translate(cr,(width-360*scale)/2,(height-total*scale)/2); cairo_scale(cr,scale,scale);
 color(cr,.10,.11,.13); cairo_paint(cr);
 if (one_window) {
  rounded(cr,22,8,310,530,35); cairo_pattern_t *bezel=cairo_pattern_create_linear(0,8,0,538); cairo_pattern_add_color_stop_rgb(bezel,0,.48,.50,.52); cairo_pattern_add_color_stop_rgb(bezel,1,.19,.21,.23); cairo_set_source(cr,bezel); cairo_fill_preserve(cr); cairo_pattern_destroy(bezel); color(cr,.66,.68,.69); cairo_set_line_width(cr,1.5); cairo_stroke(cr);
  rounded(cr,39,30,276,483,12); color(cr,.04,.05,.06); cairo_fill(cr);
  if (screen) { double sw=cairo_image_surface_get_width(screen), sh=cairo_image_surface_get_height(screen); double factor=MIN(268/sw,475/sh); cairo_save(cr); cairo_translate(cr,177-sw*factor/2,271.5-sh*factor/2); cairo_scale(cr,factor,factor); cairo_set_source_surface(cr,screen,0,0); cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_BILINEAR); cairo_rectangle(cr,0,0,sw,sh); cairo_fill(cr); cairo_restore(cr); }
  cairo_translate(cr,0,530);
 }
 rounded(cr,26,20,310,526,35); color(cr,.04,.05,.06); cairo_fill(cr);
 rounded(cr,22,15,310,526,35); cairo_pattern_t *p=cairo_pattern_create_linear(0,15,0,541); cairo_pattern_add_color_stop_rgb(p,0,.48,.50,.52); cairo_pattern_add_color_stop_rgb(p,.45,.29,.31,.33); cairo_pattern_add_color_stop_rgb(p,1,.19,.21,.23); cairo_set_source(cr,p); cairo_fill_preserve(cr); cairo_pattern_destroy(p); color(cr,.66,.68,.69); cairo_set_line_width(cr,1.5); cairo_stroke(cr);
 rounded(cr,93,15,168,18,8); color(cr,.14,.15,.17); cairo_fill(cr); rounded(cr,108,18,138,6,3); color(cr,.52,.54,.56); cairo_fill(cr);
 cap(cr,27,326,120,12,66,5);
 /* Soft keys (upper corners) with a line mark, mail and browser (lower corners) with icons. */
 cap(cr,0,48,57,CORNER_W,CORNER_H,12); cap(cr,1,312-CORNER_W,57,CORNER_W,CORNER_H,12);
 color(cr,.22,.24,.25); cairo_set_line_width(cr,2); cairo_move_to(cr,75,74); cairo_line_to(cr,97,74); cairo_move_to(cr,263,74); cairo_line_to(cr,285,74); cairo_stroke(cr);
 cap(cr,2,48,141,CORNER_W,CORNER_H,12); cap(cr,3,312-CORNER_W,141,CORNER_W,CORNER_H,12);
 { double ex=76,ey=152, mail_shift=held[keys[2].code]?1:0, web_shift=held[keys[3].code]?1:0;
   color(cr,.18,.20,.22); cairo_set_line_width(cr,1.6); cairo_rectangle(cr,ex,ey+mail_shift,20,13); cairo_move_to(cr,ex,ey+mail_shift); cairo_line_to(cr,ex+10,ey+7+mail_shift); cairo_line_to(cr,ex+20,ey+mail_shift); cairo_stroke(cr);
   double gx=274,gy=158+web_shift;
   cairo_arc(cr,gx,gy,9,0,2*G_PI); cairo_move_to(cr,gx-9,gy); cairo_line_to(cr,gx+9,gy); cairo_move_to(cr,gx,gy-9); cairo_curve_to(cr,gx-6,gy-4,gx-6,gy+4,gx,gy+9); cairo_curve_to(cr,gx+6,gy+4,gx+6,gy-4,gx,gy-9); cairo_stroke(cr); }
 cairo_arc(cr,PAD_X,PAD_Y,55,0,2*G_PI); color(cr,.12,.14,.16); cairo_fill(cr);
 for(int i=4;i<=8;i++) if(i!=6) { double a=(i==4?-G_PI/2:i==5?G_PI:i==7?0:G_PI/2); cairo_arc(cr,PAD_X,PAD_Y,53,a-G_PI/4+.025,a+G_PI/4-.025); cairo_arc_negative(cr,PAD_X,PAD_Y,25,a+G_PI/4-.025,a-G_PI/4+.025); cairo_close_path(cr); gboolean down=held[keys[i].code]; double c=down?.35:(hover_key==i?.80:.66); color(cr,c,c+.01,c+.02); cairo_fill(cr); }
 cap(cr,6,PAD_X-22,PAD_Y-22,44,44,22); label(cr,"OK",PAD_X,PAD_Y+(held[keys[6].code]?1:0),13,TRUE,.12,.14,.16);
 label(cr,"▲",PAD_X,PAD_Y-39,11,TRUE,.16,.18,.20); label(cr,"◀",PAD_X-39,PAD_Y,11,TRUE,.16,.18,.20); label(cr,"▶",PAD_X+39,PAD_Y,11,TRUE,.16,.18,.20); label(cr,"▼",PAD_X,PAD_Y+39,11,TRUE,.16,.18,.20);
 /* Call, clear and end over 1, 2 and 3. */
 for(int j=0;j<3;j++) cap(cr,9+j,48+88*j,ROW_Y,84,36,10);
 { int c=held[keys[9].code]?1:0, l=held[keys[10].code]?1:0, e=held[keys[11].code]?1:0;
   label(cr,"☎",72,ROW_Y+18+c,17,TRUE,.08,.42,.20); label(cr,"通話",104,ROW_Y+18+c,11,TRUE,.12,.17,.14);
   label(cr,"クリア",178,ROW_Y+18+l,11,TRUE,.16,.18,.20);
   label(cr,"☎",242,ROW_Y+18+e,17,TRUE,.67,.10,.12); label(cr,"終話/電源",280,ROW_Y+18+e,9,TRUE,.24,.12,.13); }
 const char *digits[]={"1","2","3","4","5","6","7","8","9","＊","0","＃"}; const char *kana[]={"あ","か","さ","た","な","は","ま","や","ら","゛゜","わ","文字"}; const char *latin[]={"","ABC","DEF","GHI","JKL","MNO","PQRS","TUV","WXYZ","","","A/a"};
 for(int j=0;j<12;j++) { int col=j%3,row=j/3; double x=48+88*col,y=226+56*row+(row==3?(col==1?4:2):0); cap(cr,12+j,x,y,84,52,9); int shift=held[keys[12+j].code]?1:0; label(cr,digits[j],x+28,y+21+shift,23,TRUE,.12,.14,.16); label(cr,kana[j],x+59,y+18+shift,11,TRUE,.21,.23,.25); label(cr,latin[j],x+55,y+38+shift,9,TRUE,.24,.26,.28); }
 for(int j=0;j<3;j++) { cap(cr,24+j,96+j*56,466,50,24,9); char text[3]={'F','1'+j,0}; label(cr,text,121+j*56,478,10,TRUE,.20,.22,.24); }
}
static void pressed(GtkGestureClick *gesture,int n,double x,double y,gpointer data) { (void)gesture;(void)n; GtkWidget *w=data; coords(w,&x,&y); int i=hit(x,y); if(i>=0 && mouse_key<0) { mouse_key=i; send_key(keys[i].code,TRUE); gtk_widget_queue_draw(w); } }
static void released(GtkGestureClick *gesture,int n,double x,double y,gpointer data) { (void)gesture;(void)n;(void)x;(void)y; if(mouse_key>=0) { send_key(keys[mouse_key].code,FALSE); mouse_key=-1; gtk_widget_queue_draw(data); } }
static void cancelled(GtkGesture *gesture,GdkEventSequence *seq,gpointer data) { (void)gesture;(void)seq; released(NULL,0,0,0,data); }
static void motion(GtkEventControllerMotion *c,double x,double y,gpointer data) { (void)c; coords(data,&x,&y); int i=hit(x,y); if(i!=hover_key) { hover_key=i; gtk_widget_queue_draw(data); } }
static void leave(GtkEventControllerMotion *c,gpointer data) { (void)c; hover_key=-1; gtk_widget_queue_draw(data); }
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
 gtk_window_set_title(GTK_WINDOW(window),one_window?"bananui エミュレータ":"電話キー"); gtk_window_set_default_size(GTK_WINDOW(window),one_window?330:360,one_window?1010:600);
 GtkWidget *outer=gtk_box_new(GTK_ORIENTATION_VERTICAL,0); gtk_window_set_child(GTK_WINDOW(window),outer);
 canvas=gtk_drawing_area_new(); gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(canvas),draw,NULL,NULL); gtk_widget_set_hexpand(canvas,TRUE); gtk_widget_set_vexpand(canvas,TRUE); gtk_box_append(GTK_BOX(outer),canvas);
 status=gtk_label_new("エミュレータに接続できません"); gtk_widget_set_margin_top(status,3); gtk_widget_set_margin_bottom(status,3); gtk_box_append(GTK_BOX(outer),status);
 GtkGesture *g=gtk_gesture_click_new(); gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(g),0); g_signal_connect(g,"pressed",G_CALLBACK(pressed),canvas); g_signal_connect(g,"released",G_CALLBACK(released),canvas); g_signal_connect(g,"cancel",G_CALLBACK(cancelled),canvas); gtk_widget_add_controller(canvas,GTK_EVENT_CONTROLLER(g));
 GtkEventController *m=gtk_event_controller_motion_new(); g_signal_connect(m,"motion",G_CALLBACK(motion),canvas); g_signal_connect(m,"leave",G_CALLBACK(leave),canvas); gtk_widget_add_controller(canvas,m);
 GtkEventController *key=gtk_event_controller_key_new(); g_signal_connect(key,"key-pressed",G_CALLBACK(pc_press),NULL); g_signal_connect(key,"key-released",G_CALLBACK(pc_release),NULL); gtk_widget_add_controller(window,key);
 GtkEventController *focus=gtk_event_controller_focus_new(); g_signal_connect(focus,"leave",G_CALLBACK(focus_leave),NULL); gtk_widget_add_controller(window,focus);
 gtk_window_present(GTK_WINDOW(window)); connect_target(NULL); g_timeout_add_seconds(1,connect_target,NULL);
}
int main(int argc,char **argv) {
 /* Return when the phone's screen is gone: its window was closed, or the session ended. */
 if (argc==2 && !strcmp(argv[1],"--wait-closed")) {
  const char *target=g_getenv("BANANUI_EMU_TARGET"); display=target?wl_display_connect(target):NULL;
  if (!display) return 1;
  struct wl_registry *reg=wl_display_get_registry(display); wl_registry_add_listener(reg,&registry_listener,NULL);
  if (wl_display_roundtrip(display)<0 || !output) return 1;
  while (!output_gone && wl_display_dispatch(display)>=0) ;
  return 0;
 }
 if (argc==2 && !strcmp(argv[1],"--probe")) {
  const char *target=g_getenv("BANANUI_EMU_TARGET"); display=target?wl_display_connect(target):NULL;
  if (!display) return 1;
  struct wl_registry *reg=wl_display_get_registry(display); wl_registry_add_listener(reg,&registry_listener,NULL);
  int result=wl_display_roundtrip(display)<0 || !capture_manager || !output || !shm;
  wl_registry_destroy(reg); wl_display_disconnect(display); return result;
 }
 one_window=g_getenv("BANANUI_EMU_ONE_WINDOW")!=NULL;
 GtkApplication *app=gtk_application_new("org.bananui.Emulator.Keypad",G_APPLICATION_NON_UNIQUE); g_signal_connect(app,"activate",G_CALLBACK(activate),NULL); int result=g_application_run(G_APPLICATION(app),argc,argv); g_object_unref(app); return result; }
