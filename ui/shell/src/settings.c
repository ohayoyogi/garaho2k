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
#define G_LOG_DOMAIN "bsh-settings"
#include <stdbool.h>
#include <bananui/bananui.h>
#include "shell.h"
#include "layerwindow.h"
#include "homescreen.h"
#include "settings.h"
#include "settings/brightness.h"
#include "settings/audio.h"
#include "settings/usb.h"
#include "cellular_manager.h"

struct bsh_settings {
	struct wl_output *output;
	bWindow *wnd;
	bCard *card;
	bBox *row1;
	bBox *airplane;           /* the airplane mode row */
	bBox *airplane_switch, *airplane_knob;
	bContent *arrow_left, *arrow_right;   /* beside the selected brightness slider */
	bBox *volume, *volume_fill, *mute, *mute_switch, *mute_knob;
	bContent *volume_icon, *volume_left, *volume_right;
	bStyleSpec volume_fill_style;
	int volume_level;
	gboolean muted;
	bBox *mtp, *mtp_switch, *mtp_knob;
	bContent *mtp_label;
	UsbMtpState mtp_state;
	guint mtp_timer;
	bool open;
	struct bsh_setting_brightness brightness;
};

static int settings_render(void *param, void *data)
{
	struct bsh_settings *s = data;
	bRenderCard(s->wnd, s->card);
	if(!s->open && bAnimationComplete(s->card)){
		settings_hide_now(s);
	}
	return 1;
}

static void airplane_update(struct bsh_settings *s)
{
	gboolean on = bsh_cellular_manager_get_airplane_mode(
		bsh_cellular_manager_get_default());
	bBindStyle(s->airplane_switch, on ? "shell settings switch on" : "shell settings switch");
	bBindStyle(s->airplane_knob, on ? "shell settings switch knob on" : "shell settings switch knob");
	bInvalidateWithChildren(s->airplane);
	if(s->wnd) bRequestFrame(s->wnd);
}

static void mtp_update(struct bsh_settings *s)
{
	gboolean on = s->mtp_state == USB_MTP_ON;
	bBindStyle(s->mtp_switch, on ? "shell settings switch on" : "shell settings switch");
	bBindStyle(s->mtp_knob, on ? "shell settings switch knob on" : "shell settings switch knob");
	bSetText(s->mtp_label, s->mtp_state == USB_MTP_ERROR ? "USB 転送\n使えません" :
		s->mtp_state == USB_MTP_UNAVAILABLE ? "USB 転送\n準備中" : "USB 転送");
	bInvalidateWithChildren(s->card->box);
	if(s->wnd) bRequestFrame(s->wnd);
}

/* kyf31-mtp takes a few seconds (it re-binds the USB gadget): poll the state a while. */
static gboolean mtp_poll(gpointer data)
{
	struct bsh_settings *s = data;
	UsbMtpState state = usb_mtp_read();
	if(state != s->mtp_state){
		s->mtp_state = state;
		mtp_update(s);
	}
	if(s->open) return G_SOURCE_CONTINUE;
	s->mtp_timer = 0;
	return G_SOURCE_REMOVE;
}

static void set_mtp(struct bsh_settings *s, gboolean on)
{
	if((s->mtp_state == USB_MTP_ON) == on) return;
	if(!usb_mtp_request(on)) g_warning("Cannot send the MTP request");
	if(!s->mtp_timer) s->mtp_timer = g_timeout_add(500, mtp_poll, s);
}

static void audio_update(struct bsh_settings *s)
{
	const char *icon = s->muted || s->volume_level == 0 ? "audio-volume-muted-symbolic" :
		s->volume_level <= 3 ? "audio-volume-low-symbolic" :
		s->volume_level <= 6 ? "audio-volume-medium-symbolic" : "audio-volume-high-symbolic";
	bSetIcon(s->volume_icon, icon, 24);
	s->volume_fill_style.items.min_width = s->volume_level * SLIDER_WIDTH / 10;
	bBindStyle(s->mute_switch, s->muted ? "shell settings switch on" : "shell settings switch");
	bBindStyle(s->mute_knob, s->muted ? "shell settings switch knob on" : "shell settings switch knob");
	bInvalidateWithChildren(s->card->box);
	if(s->wnd) bRequestFrame(s->wnd);
}

/* The rows are plain boxes, not focusable ones, so that the card does not move between
 * them on its own (it wraps around, and Down from the last row must close the panel):
 * select them here and give the selected one the " :focus" style. The selected slider
 * shows arrows, for Left and Right. */
static void select_row(struct bsh_settings *s, bBox *row)
{
	bool brightness = row == s->brightness.box;
	bBindStyle(s->airplane, row == s->airplane ?
		"shell settings toggle :focus" : "shell settings toggle");
	bBindStyle(s->brightness.box, brightness ?
		"shell settings brightness :focus" : "shell settings brightness");
	bBindStyle(s->volume, row == s->volume ?
		"shell settings brightness :focus" : "shell settings brightness");
	bBindStyle(s->mute, row == s->mute ?
		"shell settings toggle :focus" : "shell settings toggle");
	bBindStyle(s->mtp, row == s->mtp ?
		"shell settings toggle :focus" : "shell settings toggle");
	bContent *left[] = {s->arrow_left, s->volume_left};
	bContent *right[] = {s->arrow_right, s->volume_right};
	for(int i = 0; i < 2; i++){
		if(row == (i ? s->volume : s->brightness.box)){
			bSetIcon(left[i], "go-previous-symbolic", 16);
			bSetIcon(right[i], "go-next-symbolic", 16);
		} else {
			bClearContent(left[i]);
			bClearContent(right[i]);
		}
	}
	bFocusBox(s->wnd, s->card, row);
	bInvalidateWithChildren(s->card->box);
	if(s->wnd) bRequestFrame(s->wnd);
}

static void set_audio(struct bsh_settings *s, gboolean mute, int value)
{
	g_autoptr(GError) error = NULL;
	if(!audio_set(mute, value, &error)) g_warning("Cannot save audio: %s", error->message);
	audio_read(&s->volume_level, &s->muted);
	audio_update(s);
}

static void set_airplane(struct bsh_settings *s, gboolean on)
{
	BshCellularManager *cm = bsh_cellular_manager_get_default();
	if (bsh_cellular_manager_get_airplane_mode(cm) != on)
		bsh_cellular_manager_set_airplane_mode(cm, on);
	airplane_update(s);
}

/* Up and Down move between the rows; Down from the last row closes the panel.
 * Return 0 for a key handled here, so that the card does not also act on it. */
static int settings_handle_key(void *param, void *data)
{
	struct bsh_settings *s = data;
	bKeyEvent *ev = param;
	bBox *rows[] = {s->airplane, s->brightness.box, s->volume, s->mute, s->mtp};
	const int n = G_N_ELEMENTS(rows);
	int i = 0;
	while(i < n && s->card->focus != rows[i]) i++;
	if(s->card->focus == s->airplane && ev->sym == XKB_KEY_Return){
		set_airplane(s, !bsh_cellular_manager_get_airplane_mode(
			bsh_cellular_manager_get_default()));
		return 0;
	}
	/* Like the switch it shows: Left is off, Right is on. */
	else if(s->card->focus == s->airplane &&
			(ev->sym == XKB_KEY_Left || ev->sym == XKB_KEY_Right)){
		set_airplane(s, ev->sym == XKB_KEY_Right);
		return 0;
	}
	else if(ev->sym == XKB_KEY_Up && i > 0 && i < n){
		select_row(s, rows[i - 1]);
		return 0;
	}
	else if(ev->sym == XKB_KEY_Down){
		if(i < n - 1) select_row(s, rows[i + 1]);
		else settings_hide(s);
		return 0;
	}
	else if(ev->sym == BANANUI_KEY_Back || ev->sym == BANANUI_KEY_EndCall){
		settings_hide(s);
	}
	else if(s->card->focus == s->brightness.box && ev->sym == XKB_KEY_Left){
		brightness_decrease(&s->brightness);
		return 0;
	}
	else if(s->card->focus == s->brightness.box && ev->sym == XKB_KEY_Right){
		brightness_increase(&s->brightness);
		return 0;
	}
	else if(i == 3 && (ev->sym == XKB_KEY_Return ||
			 ev->sym == XKB_KEY_Left || ev->sym == XKB_KEY_Right)){
		set_audio(s, TRUE, ev->sym == XKB_KEY_Return ? !s->muted : ev->sym == XKB_KEY_Right);
		return 0;
	}
	else if(i == 4 && (ev->sym == XKB_KEY_Return ||
			 ev->sym == XKB_KEY_Left || ev->sym == XKB_KEY_Right)){
		set_mtp(s, ev->sym == XKB_KEY_Return ? s->mtp_state != USB_MTP_ON : ev->sym == XKB_KEY_Right);
		return 0;
	}
	else if(i == 2 && (ev->sym == XKB_KEY_Left || ev->sym == XKB_KEY_Right)){
		int delta = ev->sym == XKB_KEY_Right ? 1 : -1;
		int value = CLAMP(s->volume_level + delta, 0, 10);
		if(value != s->volume_level) set_audio(s, FALSE, value);
		return 0;
	}
	return 1;
}

void settings_show(struct bsh_settings *s)
{
	if(s->open) return;
	g_debug("Opening settings");
	if(!s->wnd){
		s->wnd = bCreateLayerWindow("bananui-shell settings",
				s->output, 0, 0, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
				30, 0, 0, 0,
				ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
				ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
				ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT |
				ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM,
				-1, 1);
		if(!s->wnd){
			g_critical("Failed to open settings window");
			return;
		}

		bRegisterEventHandler(&s->wnd->keydown, settings_handle_key, s);
		bRegisterEventHandler(&s->wnd->redraw, settings_render, s);

		bFocusCard(s->wnd, s->card);

		bRequestFrame(s->wnd);
	}
	bFadeCard(s->card, 0, 0);
	bFadeCard(s->card, 1, 0.2);
	bTranslateCard(s->card, 0, -s->wnd->height, 0);
	bTranslateCard(s->card, 0, 0, 0.2);
	brightness_refresh(&s->brightness);
	audio_read(&s->volume_level, &s->muted);
	audio_update(s);
	select_row(s, s->brightness.box);
	airplane_update(s);
	s->mtp_state = usb_mtp_read();
	mtp_update(s);
	s->open = true;
	if(!s->mtp_timer) s->mtp_timer = g_timeout_add(500, mtp_poll, s);
}

void settings_hide_now(struct bsh_settings *s)
{
	bWindow *wnd = s->wnd;
	if(!s->wnd) return;
	s->open = false;
	s->wnd = NULL;
	g_debug("Closed settings");
	bDestroyWindow(wnd); /* does not return if inside event handler */
}

void settings_hide(struct bsh_settings *s)
{
	if(!s->open) return;
	g_debug("Closing settings");
	s->open = false;
	bFadeCard(s->card, 0, 0.2);
	bTranslateCard(s->card, 0, -s->wnd->height, 0.2);
	bRequestFrame(s->wnd);
}

struct bsh_settings *create_settings(struct wl_output *output)
{
	bBox *close_box, *close_icon_box, *airplane_row, *airplane_icon, *airplane_text, *gap, *arrow;
	struct bsh_settings *s = g_malloc0(sizeof(struct bsh_settings));
	s->output = output;
	s->card = bCreateCard("shell settings");

	bAddBox(s->card->box, airplane_row = bCreateBox("shell settings wide row"));
	bAddBox(airplane_row, s->airplane = bCreateBox("shell settings toggle"));
	bAddBox(s->airplane, airplane_icon = bCreateBox("shell settings toggle icon"));
	bAddContent(airplane_icon, bCreateIcon("airplane-mode-symbolic", 24));
	bAddBox(s->airplane, airplane_text = bCreateBox("shell settings toggle label"));
	bAddContent(airplane_text, bCreateText("機内モード"));
	bAddBox(s->airplane, gap = bCreateBox("shell settings gap"));
	bAddBox(s->airplane, s->airplane_switch = bCreateBox("shell settings switch"));
	bAddBox(s->airplane_switch, s->airplane_knob = bCreateBox("shell settings switch knob"));

	bAddBox(s->card->box, s->row1 = bCreateBox("shell settings wide row"));

	brightness_add(&s->wnd, s->row1, &s->brightness);
	bInsertBox(arrow = bCreateBox("shell settings arrow"), s->brightness.iconbox);
	bAddContent(arrow, s->arrow_left = bCreateEmpty());
	bInsertBox(gap = bCreateBox("shell settings gap"), s->brightness.slider);
	bAddBox(s->brightness.box, arrow = bCreateBox("shell settings arrow right"));
	bAddContent(arrow, s->arrow_right = bCreateEmpty());

	bBox *row, *label, *icon, *slider, *handle;
	bAddBox(s->card->box, row = bCreateBox("shell settings wide row"));
	bAddBox(row, label = bCreateBox("shell settings volume label"));
	bAddContent(label, bCreateText("全体の音量"));
	bAddBox(row, s->volume = bCreateBox("shell settings brightness"));
	bAddBox(s->volume, arrow = bCreateBox("shell settings arrow"));
	bAddContent(arrow, s->volume_left = bCreateEmpty());
	bAddBox(s->volume, icon = bCreateBox("shell settings brightness icon"));
	bAddContent(icon, s->volume_icon = bCreateIcon("audio-volume-medium-symbolic", 24));
	bAddBox(s->volume, gap = bCreateBox("shell settings gap"));
	bAddBox(s->volume, slider = bCreateBox("shell settings slider"));
	bAddBox(slider, s->volume_fill = bCreateBox("shell settings slider fill"));
	bAddBox(slider, handle = bCreateBox("shell settings slider handle"));
	s->volume_fill_style.override_min_width = 1;
	s->volume_fill->custom_style = &s->volume_fill_style;
	bAddBox(s->volume, arrow = bCreateBox("shell settings arrow right"));
	bAddContent(arrow, s->volume_right = bCreateEmpty());

	bAddBox(s->card->box, row = bCreateBox("shell settings wide row"));
	bAddBox(row, s->mute = bCreateBox("shell settings toggle"));
	bAddBox(s->mute, icon = bCreateBox("shell settings toggle icon"));
	bAddContent(icon, bCreateIcon("audio-volume-muted-symbolic", 24));
	bAddBox(s->mute, label = bCreateBox("shell settings toggle label"));
	bAddContent(label, bCreateText("ミュート"));
	bAddBox(s->mute, gap = bCreateBox("shell settings gap"));
	bAddBox(s->mute, s->mute_switch = bCreateBox("shell settings switch"));
	bAddBox(s->mute_switch, s->mute_knob = bCreateBox("shell settings switch knob"));

	bAddBox(s->card->box, row = bCreateBox("shell settings wide row"));
	bAddBox(row, s->mtp = bCreateBox("shell settings toggle"));
	bAddBox(s->mtp, icon = bCreateBox("shell settings toggle icon"));
	bAddContent(icon, bCreateIcon("drive-removable-media-symbolic", 24));
	bAddBox(s->mtp, label = bCreateBox("shell settings toggle label"));
	bAddContent(label, s->mtp_label = bCreateText("USB 転送"));
	bAddBox(s->mtp, gap = bCreateBox("shell settings gap"));
	bAddBox(s->mtp, s->mtp_switch = bCreateBox("shell settings switch"));
	bAddBox(s->mtp_switch, s->mtp_knob = bCreateBox("shell settings switch knob"));

	bAddBox(s->card->box, close_box = bCreateBox("shell settings row"));
	bAddBox(close_box, close_icon_box = bCreateBox("shell settings close"));
	bAddContent(close_icon_box, bCreateIcon("go-down-symbolic", 32));
	return s;
}

void destroy_settings(struct bsh_settings *s)
{
	settings_hide_now(s);
	if(s->mtp_timer) g_source_remove(s->mtp_timer);
	bDestroyCard(s->card);
	g_free(s);
}
