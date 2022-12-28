/*
 * This file is part of bananui.
 * Copyright (C) 2023 The OpenBananaProject contributors
 *
 * bananui is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * bananui is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with bananui.  If not, see <https://www.gnu.org/licenses/>.
 */
#define G_LOG_DOMAIN "bananui-input"

#include <assert.h>
#include <wchar.h>
#include <stdlib.h>
#include <glib.h>
#include <bananui/widget.h>
#include <bananui/input.h>
#include <bananui/card.h>
#include "text-input-client-protocol.h"

static int inp_handle_update(void *param, void *data);

static void inp_render(bInputWidget *inp, int changed)
{
	size_t tmp_mbs_size, text_size, preedit_size = 0;
	char *tmp_mbs;
	wchar_t *tmp_wcs;
	/* Insert preedit string into DISPLAYED input */

	text_size = wcslen(inp->text);
	if(inp->wnd && inp->wnd->tis.preedit){
		preedit_size = mbstowcs(NULL, inp->wnd->tis.preedit, 0);
		if(preedit_size == (size_t)-1) preedit_size = 0;
	}
	tmp_wcs = malloc((preedit_size + text_size + 1) * sizeof(wchar_t));
	if(tmp_wcs){
		wchar_t at_cursor;
		size_t i, cursor_bytes;
		if(preedit_size > 0){
			mbstowcs(tmp_wcs+inp->cursor, inp->wnd->tis.preedit, 
				preedit_size);
		}
		for(i = text_size + 1; i > 0;){
			i--;
			if(i >= inp->cursor){
				tmp_wcs[i + preedit_size] = inp->text[i];
			}
			else {
				tmp_wcs[i] = inp->text[i];
			}
		}
		at_cursor = tmp_wcs[inp->cursor + preedit_size];
		tmp_wcs[inp->cursor + preedit_size] = L'\0';
		cursor_bytes = wcstombs(NULL, tmp_wcs, 0);
		tmp_wcs[inp->cursor + preedit_size] = at_cursor;
		tmp_mbs_size = wcstombs(NULL, tmp_wcs, 0);
		tmp_mbs = malloc(tmp_mbs_size+1);
		if(tmp_mbs){
			wcstombs(tmp_mbs, tmp_wcs, tmp_mbs_size);
			tmp_mbs[tmp_mbs_size] = '\0';
			bSetText(inp->cont, tmp_mbs);
			inp->cont->cursor = cursor_bytes;
			inp->cont->cursor_visible = inp->active;
			/*
			 * If nothing changed, just re-render.
			 * If something did change, the application
			 * may prevent the redraw to save resources.
			 */
			if(!changed || bTriggerEvent(inp->change, tmp_mbs)){
				if(inp->wnd) bRequestFrame(inp->wnd);
			}
			g_free(tmp_mbs);
		}
		g_free(tmp_wcs);
	}
}

static void inp_ime_enable(bInputWidget *inp)
{
	g_debug("Enable IME");
	bTextInputEnable(inp->wnd, inp->mode);
	inp->active = 1;
	inp_render(inp, 0);
}

static void inp_ime_disable(bInputWidget *inp)
{
	g_debug("Disable IME");
	bTextInputDisable(inp->wnd);
	inp->active = 0;
	inp_render(inp, 0);
}

static int inp_handle_leave(void *param, void *data)
{
	bInputWidget *inp = data;
	assert(inp->wnd);
	inp_ime_disable(inp);
	return 1;
}
static int inp_handle_enter(void *param, void *data)
{
	bInputWidget *inp = data;
	assert(inp->wnd);
	inp_ime_enable(inp);
	return 1;
}

static int inp_handle_keydown(void *param, void *data)
{
	bInputWidget *inp = data;
	bKeyEvent *ev = param;
	if(ev->sym == XKB_KEY_BackSpace && inp->cursor > 0){
		int i, textlen = wcslen(inp->text);
		inp->cursor--;
		g_debug("Delete");
		for(i = inp->cursor; i < textlen; i++){
			inp->text[i] = inp->text[i+1];
		}
		inp_render(inp, 1);
		return 0;
	}
	else if(ev->sym == XKB_KEY_Left && inp->cursor > 0){
		inp->cursor--;
		g_debug("Cursor left");
		inp_render(inp, 0);
		return 0;
	}
	else if(ev->sym == XKB_KEY_Right && inp->text[inp->cursor]){
		inp->cursor++;
		g_debug("Cursor right");
		inp_render(inp, 0);
		return 0;
	}
	return 1;
}
static int inp_handle_keyup(void *param, void *data)
{
	return 1;
}


static int inp_handle_update(void *param, void *data)
{
	bInputWidget *inp = data;
	assert(inp->wnd);

	/* Insert commit string into text input */

	g_debug("IME update");
	if(inp->wnd->tis.commit_string){
		size_t wchars;
		g_debug("- commit: %s\n", inp->wnd->tis.commit_string);
		wchars = mbstowcs(NULL, inp->wnd->tis.commit_string, 0);
		if(wchars != 0 || wchars != (size_t)-1){
			size_t i, textlen = wcslen(inp->text);
			if(textlen + wchars >= inp->bufsize){
				while(textlen + wchars >= inp->bufsize){
					inp->bufsize = inp->bufsize*2;
				}
				inp->text = realloc(inp->text,
					inp->bufsize * sizeof(wchar_t));
			}
			for(i = textlen + 1; i > inp->cursor;){
				i--;
				inp->text[i + wchars] = inp->text[i];
			}
			mbstowcs(inp->text+inp->cursor,
				inp->wnd->tis.commit_string,
				wchars);
			inp->cursor += wchars;
		}
	}
	if(inp->wnd->tis.commit_string || inp->wnd->tis.preedit)
	{
		inp_render(inp, 1);
	}
	return 1;
}

static int inp_focus_handler(void *param, void *data)
{
	bFocusEvent *ev = param;
	bInputWidget *inp = data;
	if(inp->wnd) return 1;
	bBindStyle(inp->box, inp->focused_style_name);
	inp->wnd = ev->wnd;
	inp_ime_enable(inp);
	bRegisterEventHandler(&inp->wnd->text_input_update,
		inp_handle_update, inp);
	bRegisterEventHandler(&inp->wnd->text_input_leave,
		inp_handle_leave, inp);
	bRegisterEventHandler(&inp->wnd->text_input_enter,
		inp_handle_enter, inp);
	bRegisterEventHandler(&inp->wnd->keydown,
		inp_handle_keydown, inp);
	bRegisterEventHandler(&inp->wnd->keyup,
		inp_handle_keyup, inp);
	return 1;
}

static int inp_unfocus_handler(void *param, void *data)
{
	bInputWidget *inp = data;
	if(!inp->wnd) return 1;
	bBindStyle(inp->box, inp->style_name);
	bUnregisterEventHandler(&inp->wnd->text_input_update,
		inp_handle_update, inp);
	bUnregisterEventHandler(&inp->wnd->text_input_leave,
		inp_handle_leave, inp);
	bUnregisterEventHandler(&inp->wnd->text_input_enter,
		inp_handle_enter, inp);
	bUnregisterEventHandler(&inp->wnd->keydown,
		inp_handle_keydown, inp);
	bUnregisterEventHandler(&inp->wnd->keyup,
		inp_handle_keyup, inp);
	inp_ime_disable(inp);
	inp->wnd = NULL;
	return 1;
}

static int inp_destroy_handler(void *param, void *data)
{
	bInputWidget *inp = data;
	bClearEvent(&inp->change);
	g_free(inp->text);
	g_free(inp);
	return 1;
}

bInputWidget *bCreateInputWidget(const char *style_name,
		const char *focused_style_name,
		bInputMode mode)
{
	bInputWidget *inp;
	assert(mode != B_INPUT_MODE_PASSWORD || ("Not implemented" && 0));

	inp = g_malloc0(sizeof(bInputWidget));
	if(!inp) return NULL;

	inp->style_name = style_name;
	inp->focused_style_name = focused_style_name;
	inp->mode = mode;
	inp->bufsize = 512;
	inp->box = bCreateBox(style_name);
	inp->box->focusable = 1;

	bAddBox(inp->box,
		inp->outerbox = bCreateBox("input:outer"));
	bAddBox(inp->outerbox,
		inp->innerbox = bCreateBox("input:inner"));
	bAddBox(inp->innerbox,
		inp->textbox = bCreateBox("input:text"));
	bAddContent(inp->textbox,
		inp->cont = bCreateText(""));

	inp->cont->cursor_enabled = 1;

	bRegisterEventHandler(&inp->box->focusin, inp_focus_handler, inp);
	bRegisterEventHandler(&inp->box->focusout, inp_unfocus_handler, inp);
	bRegisterEventHandler(&inp->box->destroy, inp_destroy_handler, inp);

	inp->text = malloc(inp->bufsize * sizeof(wchar_t));
	if(!inp->text){
		bDestroyBoxRecursive(inp->box);
		g_free(inp);
		return NULL;
	}
	inp->text[0] = L'\0';

	return inp;
}

char *bGetInputText(bInputWidget *inp)
{
	return g_strdup(inp->cont->text);
}

int bSetInputText(bInputWidget *inp, const char *text)
{
	size_t maxcurs, newsize;
	maxcurs = strlen(text);
	newsize = mbstowcs(NULL, text, 0);
	if(newsize == (size_t)-1){
		return -1;
	}
	if(newsize >= inp->bufsize){
		wchar_t *newtext;
		while(newsize >= inp->bufsize){
			inp->bufsize *= 2;
		}
		newtext = realloc(inp->text, inp->bufsize * sizeof(wchar_t));
		if(!newtext){
			return -1;
		}
		inp->text = newtext;
	}
	mbstowcs(inp->text, text, newsize+1);
	if(inp->cursor > maxcurs){
		inp->cursor = maxcurs;
	}
	inp_render(inp, 1);
	return 0;
}
