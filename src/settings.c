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
#include "cellular_manager.h"

struct bsh_settings {
	struct wl_output *output;
	bWindow *wnd;
	bCard *card;
	bBox *row1;
	bBox *airplane;           /* the airplane mode row */
	bBox *airplane_switch, *airplane_knob;
	bContent *arrow_left, *arrow_right;   /* beside the selected brightness slider */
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

/* The rows are plain boxes, not focusable ones, so that the card does not move between
 * them on its own (it wraps around, and Down from brightness must close the panel):
 * select them here and give the selected one the " :focus" style. The selected slider
 * shows arrows, for Left and Right. */
static void select_row(struct bsh_settings *s, bBox *row)
{
	bool brightness = row == s->brightness.box;
	bBindStyle(s->airplane, row == s->airplane ?
		"shell settings toggle :focus" : "shell settings toggle");
	bBindStyle(s->brightness.box, brightness ?
		"shell settings brightness :focus" : "shell settings brightness");
	if (brightness) {
		bSetIcon(s->arrow_left, "go-previous-symbolic", 16);
		bSetIcon(s->arrow_right, "go-next-symbolic", 16);
	} else {
		bClearContent(s->arrow_left);
		bClearContent(s->arrow_right);
	}
	bFocusBox(s->wnd, s->card, row);
	bInvalidateWithChildren(s->card->box);
	if(s->wnd) bRequestFrame(s->wnd);
}

static void set_airplane(struct bsh_settings *s, gboolean on)
{
	BshCellularManager *cm = bsh_cellular_manager_get_default();
	if (bsh_cellular_manager_get_airplane_mode(cm) != on)
		bsh_cellular_manager_set_airplane_mode(cm, on);
	airplane_update(s);
}

/* Up and Down move between the airplane row and brightness; Down from brightness
 * closes the panel, as before. Return 0 for a key handled here, so that the card does
 * not also act on it. */
static int settings_handle_key(void *param, void *data)
{
	struct bsh_settings *s = data;
	bKeyEvent *ev = param;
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
	else if(s->card->focus == s->airplane && ev->sym == XKB_KEY_Down){
		select_row(s, s->brightness.box);
		return 0;
	}
	else if(s->card->focus != s->airplane && ev->sym == XKB_KEY_Up){
		select_row(s, s->airplane);
		return 0;
	}
	else if(ev->sym == BANANUI_KEY_Back || ev->sym == BANANUI_KEY_EndCall ||
			ev->sym == XKB_KEY_Down){
		settings_hide(s);
	}
	else if(s->card->focus == s->brightness.box && ev->sym == XKB_KEY_Left){
		brightness_decrease(&s->brightness);
		bRequestFrame(s->wnd);
	}
	else if(s->card->focus == s->brightness.box && ev->sym == XKB_KEY_Right){
		brightness_increase(&s->brightness);
		bRequestFrame(s->wnd);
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
	select_row(s, s->brightness.box);
	airplane_update(s);
	s->open = true;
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

	bAddBox(s->card->box, close_box = bCreateBox("shell settings row"));
	bAddBox(close_box, close_icon_box = bCreateBox("shell settings close"));
	bAddContent(close_icon_box, bCreateIcon("go-down-symbolic", 32));
	return s;
}

void destroy_settings(struct bsh_settings *s)
{
	settings_hide_now(s);
	bDestroyCard(s->card);
	g_free(s);
}
