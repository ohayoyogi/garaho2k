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
#define G_LOG_DOMAIN "layer-window"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <glib.h>
#include <bananui/window.h>
#include "util.h"
#include "layerwindow.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"

struct registry_interfaces {
	struct zwp_text_input_manager_v3 *text_input;
	struct zwlr_layer_shell_v1 *layer_shell;
	struct wl_compositor *comp;
	struct wl_seat *seat;
	struct wl_shm *shm;
	struct wp_fractional_scale_manager_v1 *fractional_scale;
	struct wp_viewporter *viewporter;
	enum wl_seat_capability capabilities;
};

struct bsLayerWindow;
typedef struct {
	struct bsLayerWindow *window;
	struct wl_buffer *buffer;
	unsigned char *pixels;
	int busy;
	/* Device pixels changed on the canvas since this buffer was last filled. */
	cairo_rectangle_int_t stale;
} bLayerBuffer;

typedef struct bsLayerWindow {
	bWindow *window;
	struct wl_display *disp;
	struct wl_surface *wlsurf;
	bLayerBuffer buffers[2];
	size_t buffer_size;
	int pending_present;
	struct wl_shm_pool *pool;
	cairo_surface_t *surf;
	unsigned char *pixels;
	int shmfd;
	struct zwlr_layer_surface_v1 *layersurf;
	struct wl_keyboard *keyboard;
	bInputMethod *prepared_input_method;
	struct xkb_keymap *keymap;
	struct xkb_context *xkbctx;
	struct wl_callback *frame_callback;
	int in_frame_callback;
	struct registry_interfaces reg;
	int configured;
	/* Buffers are in device pixels: the surface size times the compositor's
	 * preferred scale (in 120ths), shown through a viewport. */
	struct wp_fractional_scale_v1 *fractional_scale;
	struct wp_viewport *viewport;
	uint32_t scale120;
	/* Covers its whole surface: XRGB buffers (pixman copies instead of
	 * blending) and an opaque region. */
	int opaque;
	/* Opt-in partial presentation (bLayerSetKeepCanvas): the redraw handler clears
	 * the canvas itself and may report a smaller damage with bLayerSetDamage. */
	int keep_canvas;
	/* Damage of the canvas not yet presented, in device pixels; full by default. */
	cairo_rectangle_int_t damage;
	int damage_set;
} bLayerWindow;

static void rect_union(cairo_rectangle_int_t *a, const cairo_rectangle_int_t *b)
{
	if (b->width <= 0 || b->height <= 0) return;
	if (a->width <= 0 || a->height <= 0) { *a = *b; return; }
	int x0 = MIN(a->x, b->x), y0 = MIN(a->y, b->y);
	int x1 = MAX(a->x + a->width, b->x + b->width), y1 = MAX(a->y + a->height, b->y + b->height);
	*a = (cairo_rectangle_int_t){ x0, y0, x1 - x0, y1 - y0 };
}

static bLayerFocusCallback layer_focus_callback;
static void *layer_focus_data;

void bLayerSetFocusCallback(bLayerFocusCallback callback, void *data)
{
	layer_focus_callback = callback;
	layer_focus_data = data;
}

void bLayerSetLayer(bWindow *wnd, int layer)
{
	bLayerWindow *ww = wnd->private;
	zwlr_layer_surface_v1_set_layer(ww->layersurf, layer);
	wl_surface_commit(ww->wlsurf);
	wl_display_flush(ww->disp);
}

static void keyboard_handle_keymap(void *data, struct wl_keyboard *kb,
		uint32_t format, int32_t fd, uint32_t size)
{
	bWindow *wnd = data;
	bLayerWindow *ww = wnd->private;
	char *buf;
	if(format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1){
		g_critical("Incompatible keymap format");
		return;
	}
	buf = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	if(buf == MAP_FAILED){
		g_critical("Failed to map keymap: %s", strerror(errno));
		return;
	}
	xkb_keymap_unref(ww->keymap);
	ww->keymap = xkb_keymap_new_from_buffer(ww->xkbctx,
		buf, size-1, XKB_KEYMAP_FORMAT_TEXT_V1, 0);
	if(!ww->keymap){
		munmap(buf, size);
		g_critical("Failed to load keymap");
		return;
	}
	munmap(buf, size);
	wnd->xkbstate = xkb_state_new(ww->keymap);
	if(!wnd->xkbstate){
		xkb_keymap_unref(ww->keymap);
		g_critical("Failed to create keyboard state");
		return;
	}
	g_debug("Loaded keymap");
}
static void keyboard_handle_enter(void *data, struct wl_keyboard *kb,
		uint32_t serial, struct wl_surface *surface,
		struct wl_array *keys)
{
	bWindow *wnd = data;
	bLayerWindow *ww = wnd->private;
	if(ww->wlsurf != surface) return;
	g_debug("Keyboard entered %p", wnd);
	wnd->focused = 1;
	if (layer_focus_callback) layer_focus_callback(wnd, 1, layer_focus_data);
	bTriggerEventSafe(wnd->focusin, &wnd->destroy_guard, wnd);
}
static void keyboard_handle_leave(void *data, struct wl_keyboard *kb,
		uint32_t serial, struct wl_surface *surface)
{
	bWindow *wnd = data;
	bLayerWindow *ww = wnd->private;
	if(ww->wlsurf != surface) return;
	g_debug("Keyboard left %p", wnd);
	wnd->focused = 0;
	if (layer_focus_callback) layer_focus_callback(wnd, 0, layer_focus_data);
	bStopKeyRepeat(wnd);
	bTriggerEventSafe(wnd->focusout, &wnd->destroy_guard, wnd);
}
static void keyboard_handle_key(void *data, struct wl_keyboard *kb,
		uint32_t serial, uint32_t time, uint32_t key, uint32_t state)
{
	bWindow *wnd = data;
	if(!wnd->focused || !wnd->xkbstate) return;
	g_debug("Key %s on %p", state == WL_KEYBOARD_KEY_STATE_PRESSED
			? "down" : "up", wnd);
	bWindowKey(wnd, key + 8, state == WL_KEYBOARD_KEY_STATE_PRESSED
			? XKB_KEY_DOWN : XKB_KEY_UP);
}
static void keyboard_handle_modifiers(void *data, struct wl_keyboard *kb,
		uint32_t serial, uint32_t depressed,
		uint32_t latched, uint32_t locked, uint32_t group)
{
	bWindow *wnd = data;
	/* A newly focused surface can receive modifiers before a keymap,
	 * especially when a temporary virtual keyboard has just disappeared. */
	if (!wnd->xkbstate)
		return;
	xkb_state_update_mask(wnd->xkbstate, depressed, latched, locked,
		group, 0, 0);
}
static void keyboard_handle_repeat_info(void *data, struct wl_keyboard *kb,
		int32_t rate, int32_t delay)
{
	bWindow *wnd = data;
	wnd->key_repeat_rate = rate;
	wnd->key_repeat_delay = delay;
}

static const struct wl_keyboard_listener keyboard_listener = {
	.keymap = keyboard_handle_keymap,
	.enter = keyboard_handle_enter,
	.leave = keyboard_handle_leave,
	.key = keyboard_handle_key,
	.modifiers = keyboard_handle_modifiers,
	.repeat_info = keyboard_handle_repeat_info,
};

static void layer_surface_handle_configure(void *data,
		struct zwlr_layer_surface_v1 *layer_surface,
		uint32_t serial, uint32_t width, uint32_t height)
{
	bWindow *wnd = data;
	bLayerWindow *ww = wnd->private;
	if(ww->configured) return;
	if(!height) height = 290;
	if(!width) width = 240;
	wnd->height = height;
	wnd->width = width;
	ww->configured = 1;
	zwlr_layer_surface_v1_ack_configure(layer_surface, serial);
}
static void layer_surface_handle_closed(void *data,
		struct zwlr_layer_surface_v1 *layer_surface)
{
	bWindow *wnd = data;
	wnd->closing = 1;
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
	.configure = layer_surface_handle_configure,
	.closed = layer_surface_handle_closed,
};

static void seat_handle_capabilities(void *data, struct wl_seat *seat, unsigned int capabilities)
{
	struct registry_interfaces *interfaces = data;
	interfaces->capabilities = capabilities;
}

static void seat_handle_name(void *data, struct wl_seat *seat, const char *name)
{
}

static const struct wl_seat_listener seat_listener = {
	.capabilities = seat_handle_capabilities,
	.name = seat_handle_name,
};

static void registry_handle_global(void *data, struct wl_registry *reg,
	uint32_t name, const char *interface, uint32_t version)
{
	struct registry_interfaces *interfaces = data;
	if(strcmp(interface, "wl_compositor") == 0){
		interfaces->comp = wl_registry_bind(reg, name,
			&wl_compositor_interface, version > 4 ? 4 : version);
	}
	else if(strcmp(interface, "wl_seat") == 0){
		interfaces->seat = wl_registry_bind(reg, name,
			&wl_seat_interface, version);
		wl_seat_add_listener(interfaces->seat, &seat_listener, interfaces);
	}
	else if(strcmp(interface, "zwlr_layer_shell_v1") == 0){
		interfaces->layer_shell = wl_registry_bind(reg, name,
			&zwlr_layer_shell_v1_interface, version);
	}
	else if(strcmp(interface, "wl_shm") == 0){
		interfaces->shm = wl_registry_bind(reg, name,
			&wl_shm_interface, 1);
	}
	else if(strcmp(interface, "zwp_text_input_manager_v3") == 0){
		interfaces->text_input = wl_registry_bind(reg, name,
			&zwp_text_input_manager_v3_interface, version);
	}
	else if(strcmp(interface, "wp_fractional_scale_manager_v1") == 0){
		interfaces->fractional_scale = wl_registry_bind(reg, name,
			&wp_fractional_scale_manager_v1_interface, 1);
	}
	else if(strcmp(interface, "wp_viewporter") == 0){
		interfaces->viewporter = wl_registry_bind(reg, name,
			&wp_viewporter_interface, 1);
	}
}
static void registry_handle_global_remove(void *data, struct wl_registry *reg,
	uint32_t name)
{
}

static const struct wl_registry_listener listeners = {
	.global = registry_handle_global,
	.global_remove = registry_handle_global_remove,
};

static void present_layer(bLayerWindow *ww)
{
	bWindow *wnd = ww->window;
	for (unsigned i = 0; i < G_N_ELEMENTS(ww->buffers); i++) {
		bLayerBuffer *buffer = &ww->buffers[i];
		if (buffer->busy) continue;
		/* The compositor owns a committed buffer until wl_buffer.release.
		 * Render on a private canvas and copy only into a released buffer:
		 * what changed since this buffer was last filled, plus this frame. */
		int bw = cairo_image_surface_get_width(ww->surf);
		int bh = cairo_image_surface_get_height(ww->surf);
		cairo_rectangle_int_t full = { 0, 0, bw, bh };
		cairo_rectangle_int_t damage = ww->damage_set ? ww->damage : full;
		cairo_rectangle_int_t copy = buffer->stale;
		rect_union(&copy, &damage);
		cairo_surface_flush(ww->surf);
		int stride = cairo_image_surface_get_stride(ww->surf);
		const unsigned char *canvas = cairo_image_surface_get_data(ww->surf);
		if (copy.width == bw && copy.height == bh) {
			memcpy(buffer->pixels, canvas, ww->buffer_size);
		} else if (copy.width > 0 && copy.height > 0) {
			for (int y = copy.y; y < copy.y + copy.height; y++)
				memcpy(buffer->pixels + (size_t)y * stride + copy.x * 4,
				       canvas + (size_t)y * stride + copy.x * 4, (size_t)copy.width * 4);
		}
		buffer->stale = (cairo_rectangle_int_t){ 0 };
		for (unsigned j = 0; j < G_N_ELEMENTS(ww->buffers); j++)
			if (j != i) rect_union(&ww->buffers[j].stale, &damage);
		buffer->busy = 1;
		ww->pending_present = 0;
		ww->damage_set = 0;
		wl_surface_attach(ww->wlsurf, buffer->buffer, 0, 0);
		if (damage.width <= 0 || damage.height <= 0) {
			/* Nothing changed, but damage a pixel so the compositor repaints and
			 * frame callbacks (which pace animations) keep coming. */
			wl_surface_damage(ww->wlsurf, 0, 0, 1, 1);
		} else if (damage.width == bw && damage.height == bh) {
			wl_surface_damage(ww->wlsurf, 0, 0, wnd->width, wnd->height);
		} else {
			/* Surface units, rounded outward. */
			int x0 = damage.x * wnd->width / bw, y0 = damage.y * wnd->height / bh;
			int x1 = ((damage.x + damage.width) * wnd->width + bw - 1) / bw;
			int y1 = ((damage.y + damage.height) * wnd->height + bh - 1) / bh;
			wl_surface_damage(ww->wlsurf, x0, y0, x1 - x0, y1 - y0);
		}
		wl_surface_commit(ww->wlsurf);
		wl_display_flush(ww->disp);
		return;
	}
	/* Keep the latest completed canvas; never write a buffer still in use. */
	ww->pending_present = 1;
}

static void buffer_released(void *data, struct wl_buffer *proxy)
{
	bLayerBuffer *buffer = data;
	buffer->busy = 0;
	if (buffer->window->pending_present && !buffer->window->in_frame_callback)
		present_layer(buffer->window);
}

static const struct wl_buffer_listener buffer_listener = {
	.release = buffer_released,
};

static void handle_surface_frame(void *data, struct wl_callback *cb,
		uint32_t callback_data)
{
	bWindow *wnd = data;
	bLayerWindow *ww = wnd->private;
	wl_callback_destroy(cb);
	ww->frame_callback = NULL;
	ww->in_frame_callback = 1;

	/* Clear window to make it transparent */
	if (!ww->keep_canvas) {
		cairo_save(wnd->renderer);
		cairo_set_operator(wnd->renderer, CAIRO_OPERATOR_CLEAR);
		cairo_set_source_rgba(wnd->renderer, 0, 0, 0, 0);
		cairo_paint(wnd->renderer);
		cairo_restore(wnd->renderer);
	}

	/* Request re-render */
	if(bTriggerEventSafe(wnd->redraw, &wnd->destroy_guard, wnd) < 0)
		return;

	present_layer(ww);

	ww->in_frame_callback = 0;
}

void bLayerSetKeepCanvas(bWindow *wnd, int keep)
{
	bLayerWindow *ww = wnd->private;
	ww->keep_canvas = keep;
}

/* Called from the redraw handler of a keep-canvas window: only this rectangle (surface
 * units) changed. Several calls in one frame add up; without any, the whole window
 * is presented. An empty rectangle means nothing changed. */
void bLayerSetDamage(bWindow *wnd, double x, double y, double w, double h)
{
	bLayerWindow *ww = wnd->private;
	if (!ww->surf || wnd->width <= 0 || wnd->height <= 0) return;
	int bw = cairo_image_surface_get_width(ww->surf);
	int bh = cairo_image_surface_get_height(ww->surf);
	double sx = (double)bw / wnd->width, sy = (double)bh / wnd->height;
	cairo_rectangle_int_t r = { 0 };
	if (w > 0 && h > 0) {
		int x0 = MAX(0, (int)floor(x * sx)), y0 = MAX(0, (int)floor(y * sy));
		int x1 = MIN(bw, (int)ceil((x + w) * sx)), y1 = MIN(bh, (int)ceil((y + h) * sy));
		if (x1 > x0 && y1 > y0) r = (cairo_rectangle_int_t){ x0, y0, x1 - x0, y1 - y0 };
	}
	if (!ww->damage_set) {
		ww->damage = r;
		ww->damage_set = 1;
	} else {
		rect_union(&ww->damage, &r);
	}
}

static const struct wl_callback_listener frame_listener = {
	.done = handle_surface_frame,
};

static void layer_wnd_free_buffers(bLayerWindow *ww)
{
	bWindow *wnd = ww->window;
	g_clear_pointer(&wnd->renderer, cairo_destroy);
	g_clear_pointer(&ww->surf, cairo_surface_destroy);
	for (unsigned i = 0; i < G_N_ELEMENTS(ww->buffers); i++) {
		g_clear_pointer(&ww->buffers[i].buffer, wl_buffer_destroy);
		ww->buffers[i].busy = 0;
	}
	g_clear_pointer(&ww->pool, wl_shm_pool_destroy);
	if(ww->pixels) munmap(ww->pixels, ww->buffer_size * G_N_ELEMENTS(ww->buffers));
	ww->pixels = NULL;
	if(ww->shmfd >= 0) close(ww->shmfd);
	ww->shmfd = -1;
}

/* Buffers and a canvas of the window's size in device pixels; the renderer
 * keeps drawing in surface units (cairo's device scale does the rest). */
static int layer_wnd_alloc_buffers(bLayerWindow *ww)
{
	bWindow *wnd = ww->window;
	int bw = MAX(1, (wnd->width * (int)ww->scale120 + 60) / 120);
	int bh = MAX(1, (wnd->height * (int)ww->scale120 + 60) / 120);
	cairo_format_t format = ww->opaque ? CAIRO_FORMAT_RGB24 : CAIRO_FORMAT_ARGB32;
	int stride = cairo_format_stride_for_width(format, bw);

	ww->buffer_size = (size_t)stride * bh;
	size_t pool_size = ww->buffer_size * G_N_ELEMENTS(ww->buffers);
	ww->shmfd = bsh_create_shm_file(pool_size);
	if(ww->shmfd < 0) return -1;
	ww->pixels = mmap(NULL, pool_size,
		PROT_READ | PROT_WRITE,
		MAP_SHARED, ww->shmfd, 0);
	if(ww->pixels == MAP_FAILED){
		g_critical("mmap: %s", strerror(errno));
		ww->pixels = NULL;
		return -1;
	}
	ww->pool = wl_shm_create_pool(ww->reg.shm, ww->shmfd, pool_size);
	if(!ww->pool) return -1;
	for (unsigned i = 0; i < G_N_ELEMENTS(ww->buffers); i++) {
		bLayerBuffer *buffer = &ww->buffers[i];
		buffer->window = ww;
		buffer->busy = 0;
		buffer->stale = (cairo_rectangle_int_t){ 0, 0, bw, bh };
		buffer->pixels = ww->pixels + i * ww->buffer_size;
		buffer->buffer = wl_shm_pool_create_buffer(ww->pool, i * ww->buffer_size,
				bw, bh, stride, ww->opaque ? WL_SHM_FORMAT_XRGB8888 :
				WL_SHM_FORMAT_ARGB8888);
		if (!buffer->buffer) return -1;
		wl_buffer_add_listener(buffer->buffer, &buffer_listener, buffer);
	}
	ww->surf = cairo_image_surface_create(format, bw, bh);
	if(cairo_surface_status(ww->surf) != CAIRO_STATUS_SUCCESS) return -1;
	cairo_surface_set_device_scale(ww->surf,
			(double)bw / wnd->width, (double)bh / wnd->height);
	wnd->renderer = cairo_create(ww->surf);
	if(cairo_status(wnd->renderer) != CAIRO_STATUS_SUCCESS) return -1;
	if(ww->viewport)
		wp_viewport_set_destination(ww->viewport, wnd->width, wnd->height);
	if(ww->opaque){
		struct wl_region *region = wl_compositor_create_region(ww->reg.comp);
		if(region){
			wl_region_add(region, 0, 0, wnd->width, wnd->height);
			wl_surface_set_opaque_region(ww->wlsurf, region);
			wl_region_destroy(region);
		}
	}
	return 0;
}

static void fractional_scale_handle_preferred_scale(void *data,
		struct wp_fractional_scale_v1 *fractional_scale, uint32_t scale)
{
	bWindow *wnd = data;
	bLayerWindow *ww = wnd->private;
	if(!scale || scale == ww->scale120) return;
	g_debug("Preferred scale of %p: %u/120", wnd, scale);
	ww->scale120 = scale;
	if(!ww->pool) return; /* allocated at the new scale later */
	layer_wnd_free_buffers(ww);
	if(layer_wnd_alloc_buffers(ww) < 0){
		g_warning("No buffers at scale %u/120; rendering unscaled", scale);
		layer_wnd_free_buffers(ww);
		ww->scale120 = 120;
		if(layer_wnd_alloc_buffers(ww) < 0)
			g_error("Failed to reallocate the layer buffers");
	}
	bRequestFrame(wnd);
}

static const struct wp_fractional_scale_v1_listener fractional_scale_listener = {
	.preferred_scale = fractional_scale_handle_preferred_scale,
};

static void layer_wnd_destroy(bWindow *wnd)
{
	bLayerWindow *ww = wnd->private;
	if (wnd->focused && layer_focus_callback)
		layer_focus_callback(wnd, 0, layer_focus_data);
	if(ww->frame_callback) wl_callback_destroy(ww->frame_callback);
	if(ww->keyboard) wl_keyboard_destroy(ww->keyboard);
	if(ww->prepared_input_method) bDestroyInputMethod(ww->prepared_input_method);
	if(wnd->xkbstate) xkb_state_unref(wnd->xkbstate);
	if(ww->keymap) xkb_keymap_unref(ww->keymap);
	if(ww->xkbctx) xkb_context_unref(ww->xkbctx);
	layer_wnd_free_buffers(ww);
	if(ww->fractional_scale) wp_fractional_scale_v1_destroy(ww->fractional_scale);
	if(ww->viewport) wp_viewport_destroy(ww->viewport);
	if(ww->reg.fractional_scale)
		wp_fractional_scale_manager_v1_destroy(ww->reg.fractional_scale);
	if(ww->reg.viewporter) wp_viewporter_destroy(ww->reg.viewporter);
	if(ww->layersurf) zwlr_layer_surface_v1_destroy(ww->layersurf);
	if(ww->wlsurf) wl_surface_destroy(ww->wlsurf);
	if(ww->reg.text_input)
		zwp_text_input_manager_v3_destroy(ww->reg.text_input);
	if(ww->reg.seat) wl_seat_destroy(ww->reg.seat);
	if(ww->reg.shm) wl_shm_destroy(ww->reg.shm);
	if(ww->reg.comp) wl_compositor_destroy(ww->reg.comp);
	if(ww->reg.layer_shell){
		if(wl_proxy_get_version((struct wl_proxy *)ww->reg.layer_shell) >= 3)
			zwlr_layer_shell_v1_destroy(ww->reg.layer_shell);
		else
			wl_proxy_destroy((struct wl_proxy *)ww->reg.layer_shell);
	}
	if(ww->disp) wl_display_flush(ww->disp);
	g_free(ww);
	wnd->private = NULL;
}

static int layer_wnd_init(bWindow *wnd, const char *title,
		const char *app_id, int fullscreen, int w, int h)
{
	/* we need more parameters, initialize later in bCreateLayerWindow */
	return 0;
}

static void layer_wnd_request_frame(bWindow *wnd)
{
	bLayerWindow *ww = wnd->private;
	if(ww->frame_callback) return;
	ww->frame_callback = wl_surface_frame(ww->wlsurf);
	wl_callback_add_listener(ww->frame_callback, &frame_listener, wnd);
	if(!ww->in_frame_callback){
		wl_surface_commit(ww->wlsurf);
		wl_display_flush(ww->disp);
	}
}

extern bInputMethod *bsh_create_dialog_input_method(struct wl_display *, struct zwp_text_input_v3 *, uint32_t, uint32_t);

static bInputMethod *layer_wnd_get_input_method(bWindow *wnd)
{
	struct zwp_text_input_v3 *text_input;
	bLayerWindow *ww = wnd->private;
	if(!ww->reg.text_input) return NULL;
	if (ww->prepared_input_method) {
		bInputMethod *im = ww->prepared_input_method;
		ww->prepared_input_method = NULL;
		return im;
	}
	text_input = zwp_text_input_manager_v3_get_text_input(ww->reg.text_input,
				ww->reg.seat);
	return bCreateWaylandInputMethod(ww->disp, text_input);
}

static const bWindowOps layer_wnd_ops = {
	.init = layer_wnd_init,
	.destroy = layer_wnd_destroy,
	.request_frame = layer_wnd_request_frame,
	.get_input_method = layer_wnd_get_input_method
};

static void (*created_hook)(const char *namespace, int layer, int height);

void bLayerSetCreatedHook(void (*hook)(const char *namespace, int layer, int height))
{
	created_hook = hook;
}

static bWindow *create_layer_window(const char *namespace,
		struct wl_output *output,
		int w, int h, int layer,
		int margin_top, int margin_left,
		int margin_bottom, int margin_right,
		unsigned int anchor, int exclusive_zone,
		unsigned int keyboard_interactivity, int opaque, int prepare_text_input,
		uint32_t hint, uint32_t purpose)
{
	struct wl_registry *reg;
	bWindow *wnd = bCreateWindow2(namespace, NULL, 0, w, h, NULL,
			&layer_wnd_ops);
	bLayerWindow *ww = g_malloc0(sizeof(bLayerWindow));
	if(!ww){
		g_critical("Failed to allocate memory for window");
		goto destroy;
	}
	ww->shmfd = -1;
	ww->scale120 = 120;
	ww->opaque = opaque;
	ww->window = wnd;
	wnd->private = ww;

	ww->disp = bGetWaylandDisplay(wnd->disp);
	if(!ww->disp){
		g_critical("Display is not a Wayland display");
		goto destroy;
	}

	ww->xkbctx = xkb_context_new(0);
	if(!ww->xkbctx){
		g_critical("Failed to create XKB context");
		goto destroy;
	}

	reg = wl_display_get_registry(ww->disp);
	wl_registry_add_listener(reg, &listeners, &ww->reg);
	wl_display_roundtrip(ww->disp);
	wl_display_roundtrip(ww->disp);
	wl_registry_destroy(reg);
	if(!ww->reg.comp){
		g_critical("No wl_compositor interface found.");
		goto destroy;
	}
	if(!ww->reg.layer_shell){
		g_critical("No layer shell found.");
		goto destroy;
	}
	if(!ww->reg.seat){
		g_critical("No seat available.");
		goto destroy;
	}
	if(!ww->reg.shm){
		g_critical("No wl_shm found.");
		goto destroy;
	}
	if(!ww->reg.text_input){
		g_warning("No text input method.");
		if (prepare_text_input) goto destroy;
	}
	/* A compositor may associate text inputs when the surface gains focus. Create this
	 * object before mapping so that the focus event cannot overtake it. */
	if (prepare_text_input) {
		struct zwp_text_input_v3 *text_input =
			zwp_text_input_manager_v3_get_text_input(ww->reg.text_input, ww->reg.seat);
		if (!text_input) goto destroy;
		ww->prepared_input_method = bsh_create_dialog_input_method(ww->disp,
			text_input, hint, purpose);
		if (!ww->prepared_input_method) {
			zwp_text_input_v3_destroy(text_input);
			goto destroy;
		}
	}

	if(keyboard_interactivity && (ww->reg.capabilities & WL_SEAT_CAPABILITY_KEYBOARD)) {
		ww->keyboard = wl_seat_get_keyboard(ww->reg.seat);
		if(ww->keyboard){
			wl_keyboard_add_listener(ww->keyboard,
						 &keyboard_listener, wnd);
		}
	}

	ww->wlsurf = wl_compositor_create_surface(ww->reg.comp);
	if(!ww->wlsurf) goto destroy;
	/* Without a viewport the compositor scales the buffer up itself. */
	if(ww->reg.fractional_scale && ww->reg.viewporter){
		ww->viewport = wp_viewporter_get_viewport(ww->reg.viewporter,
				ww->wlsurf);
		ww->fractional_scale =
			wp_fractional_scale_manager_v1_get_fractional_scale(
				ww->reg.fractional_scale, ww->wlsurf);
		wp_fractional_scale_v1_add_listener(ww->fractional_scale,
				&fractional_scale_listener, wnd);
	}

	ww->layersurf = zwlr_layer_shell_v1_get_layer_surface(
			ww->reg.layer_shell, ww->wlsurf,
			output, layer, namespace);
	if(!ww->layersurf) goto destroy;
	/* A single-edge panel must request its non-stretched dimension. */
	zwlr_layer_surface_v1_set_size(ww->layersurf, MAX(w, 0), MAX(h, 0));
	zwlr_layer_surface_v1_set_layer(ww->layersurf, layer);
	zwlr_layer_surface_v1_set_margin(ww->layersurf,
			margin_top, margin_right,
			margin_bottom, margin_left);
	zwlr_layer_surface_v1_set_anchor(ww->layersurf, anchor);
	zwlr_layer_surface_v1_set_exclusive_zone(ww->layersurf,
			exclusive_zone);
	zwlr_layer_surface_v1_set_keyboard_interactivity(ww->layersurf,
			keyboard_interactivity);
	zwlr_layer_surface_v1_add_listener(ww->layersurf,
			&layer_surface_listener, wnd);
	wl_surface_commit(ww->wlsurf);

	while(!(ww->configured) && wl_display_dispatch(ww->disp) >= 0);

	if(w > 0) wnd->width = w;
	else wnd->width += w;
	if(h > 0) wnd->height = h;
	else wnd->height += h;

	if(layer_wnd_alloc_buffers(ww) < 0) goto destroy;
	ww->buffers[0].busy = 1;
	wl_surface_attach(ww->wlsurf, ww->buffers[0].buffer, 0, 0);
	wl_surface_damage(ww->wlsurf, 0, 0, wnd->width, wnd->height);
	wl_surface_commit(ww->wlsurf);
	if (created_hook)
		created_hook(namespace, layer, h);
	return wnd;
destroy:
	bDestroyWindow(wnd);
	return NULL;
}

bWindow *bCreateLayerWindow(const char *namespace,
		struct wl_output *output,
		int w, int h, int layer,
		int margin_top, int margin_left,
		int margin_bottom, int margin_right,
		unsigned int anchor, int exclusive_zone,
		unsigned int keyboard_interactivity)
{
	return create_layer_window(namespace, output, w, h, layer, margin_top,
			margin_left, margin_bottom, margin_right, anchor,
			exclusive_zone, keyboard_interactivity, 0, 0, 0, 0);
}

/* For a window that paints every pixel: nothing below it is blended in. */
bWindow *bCreateOpaqueLayerWindow(const char *namespace,
		struct wl_output *output,
		int w, int h, int layer,
		int margin_top, int margin_left,
		int margin_bottom, int margin_right,
		unsigned int anchor, int exclusive_zone,
		unsigned int keyboard_interactivity)
{
	return create_layer_window(namespace, output, w, h, layer, margin_top,
			margin_left, margin_bottom, margin_right, anchor,
			exclusive_zone, keyboard_interactivity, 1, 0, 0, 0);
}

/* Create text input before mapping the layer surface. */
bWindow *bCreateTextInputLayerWindow(const char *namespace, struct wl_output *output,
        int layer, int margin_top, unsigned int anchor, unsigned int keyboard_interactivity,
        uint32_t hint, uint32_t purpose)
{
    return create_layer_window(namespace, output, 0, 0, layer, margin_top, 0, 0, 0,
            anchor, -1, keyboard_interactivity, 0, 1, hint, purpose);
}
