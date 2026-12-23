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

#include <string.h>
#include <stdlib.h>
#include <glib.h>
#include <bananui/widget.h>
#include <bananui/input.h>
#include <bananui/card.h>
#include "text-input-client-protocol.h"

static int inp_handle_update(void *param, void *data);

static gboolean inp_password(const bInputWidget *inp)
{
	return inp->mode == B_INPUT_MODE_PASSWORD;
}

static void inp_clear_preedit(bInputWidget *inp)
{
	if (inp_password(inp) && inp->preedit)
		explicit_bzero(inp->preedit, strlen(inp->preedit));
	g_clear_pointer(&inp->preedit, g_free);
}

static int inp_display_offset(const bInputWidget *inp, int offset)
{
	return inp_password(inp) ? 3 * g_utf8_strlen(inp->text, offset) : offset;
}

static void inp_report_state(bInputWidget *inp)
{
	if(!inp->im) return;
	bReportInputMethodState(inp->im, inp->mode, inp->flags,
			inp_password(inp) ? "" : inp->text,
			inp_password(inp) ? 0 : inp->cursor, inp_password(inp) ? 0 : inp->cursor);
}

static void inp_delete_text(bInputWidget *inp, int new_cursor, unsigned int after)
{
	int textlen = strlen(inp->text);
	int cursor = CLAMP(inp->cursor, 0, textlen);
	int end = cursor + MIN(after, (unsigned int)(textlen - cursor));
	new_cursor = CLAMP(new_cursor, 0, cursor);
	while (new_cursor > 0 && (inp->text[new_cursor] & 0xc0) == 0x80) new_cursor--;
	while (end < textlen && (inp->text[end] & 0xc0) == 0x80) end++;
	/* Move only the remaining suffix, including its terminator. */
	memmove(inp->text + new_cursor, inp->text + end, textlen - end + 1);
	if (inp_password(inp))
		explicit_bzero(inp->text + textlen - (end - new_cursor) + 1, end - new_cursor);
	inp->cursor = new_cursor;
	inp->curx = -1; /* invalidate horizontal offset */
}

static void inp_update(bInputWidget *inp)
{
	int cursor = inp_display_offset(inp, inp->cursor);
	int text_size = inp_display_offset(inp, strlen(inp->text));
	const char *preedit = inp->preedit;
	/* Only the current multi-tap character may be visible. */
	if (inp_password(inp) && preedit && g_utf8_strlen(preedit, -1) > 1)
		preedit = NULL;
	int preedit_size = preedit ? strlen(preedit) : 0;
	char *displayed_text = g_try_malloc(preedit_size + text_size + 1);
	if (displayed_text) {
		if (inp_password(inp)) {
			for (int i = 0; i < text_size; i += 3)
				memcpy(displayed_text + i + (i >= cursor ? preedit_size : 0), "●", 3);
			displayed_text[text_size + preedit_size] = '\0';
		} else {
			memcpy(displayed_text, inp->text, cursor);
			memcpy(displayed_text + cursor + preedit_size, inp->text + cursor,
			       text_size - cursor + 1);
		}
		if (preedit_size) memcpy(displayed_text + cursor, preedit, preedit_size);
		bSetText(inp->cont, displayed_text);
		PangoAttrList *attrs = pango_attr_list_new();
		int begin = CLAMP(inp->preedit_cursor_begin, 0, preedit_size);
		int end = CLAMP(inp->preedit_cursor_end, 0, preedit_size);
		/* Protocol offsets are bytes; never put a Pango cursor inside UTF-8. */
		while (begin > 0 && inp->preedit && (inp->preedit[begin] & 0xc0) == 0x80) begin--;
		while (end > 0 && inp->preedit && (inp->preedit[end] & 0xc0) == 0x80) end--;
		if (preedit_size) {
			/* Unconfirmed text sits on a pale band, underlined; the clause being
			 * converted is inverted. Both set their own colours, so they read on
			 * light and dark fields alike. */
			guint start = cursor, stop = cursor + preedit_size;
			PangoAttribute *attr[] = {
				pango_attr_underline_new(PANGO_UNDERLINE_SINGLE),
				pango_attr_background_new(0xc0c0, 0xd8d8, 0xffff),
				pango_attr_foreground_new(0, 0, 0),
			};
			for (guint i = 0; i < G_N_ELEMENTS(attr); i++) {
				attr[i]->start_index = start;
				attr[i]->end_index = stop;
				pango_attr_list_insert(attrs, attr[i]);
			}
			if (begin != end) {
				PangoAttribute *active[] = {
					pango_attr_underline_new(PANGO_UNDERLINE_DOUBLE),
					pango_attr_background_new(0x1e1e, 0x5c5c, 0xd8d8),
					pango_attr_foreground_new(0xffff, 0xffff, 0xffff),
				};
				for (guint i = 0; i < G_N_ELEMENTS(active); i++) {
					active[i]->start_index = start + MIN(begin, end);
					active[i]->end_index = start + MAX(begin, end);
					pango_attr_list_change(attrs, active[i]);
				}
			}
		}
		inp->cont->text_attrs = attrs;
		inp->cont->cursor = cursor + begin;
		inp->cont->cursor_visible = inp->active &&
			(!preedit_size || inp->preedit_cursor_begin >= 0);
		/* The application may prevent the redraw to save resources. */
		if(bTriggerEvent(inp->change, inp_password(inp) ? inp->text : displayed_text)){
			if(inp->wnd) bRequestFrame(inp->wnd);
		}
		g_free(displayed_text);
	}
}

static void inp_update_cursor(bInputWidget *inp)
{
	inp_report_state(inp);
	if(inp->preedit){
		inp_update(inp);
	}
	else {
		inp->cont->cursor = inp_display_offset(inp, inp->cursor);
		bRequestFrame(inp->wnd);
	}
}

static void inp_ime_enable(bInputWidget *inp)
{
	if(inp->active) return;
	g_debug("Enable IME");
	inp->active = inp->cont->cursor_visible = 1;
	bRequestFrame(inp->wnd);
	bEnableInputMethod(inp->im);
}

static void inp_ime_disable(bInputWidget *inp)
{
	if(!inp->active) return;
	g_debug("Disable IME");
	bDisableInputMethod(inp->im);
	inp_clear_preedit(inp);
	inp->active = inp->cont->cursor_visible = 0;
	inp_update(inp);
}

static int inp_handle_leave(void *param, void *data)
{
	bInputWidget *inp = data;
	g_assert(inp->wnd);
	inp_ime_disable(inp);
	return 1;
}

static int inp_handle_enter(void *param, void *data)
{
	bInputWidget *inp = data;
	g_assert(inp->wnd);
	inp_ime_enable(inp);
	return 1;
}

static int inp_navigate_prev(char *text, int cursor)
{
	char *prev = g_utf8_find_prev_char(text, text + cursor);
	return prev ? (prev - text) : -1;
}

static int inp_navigate_next(char *text, int cursor)
{
	return text[cursor] ? g_utf8_find_next_char(text + cursor, NULL) - text : -1;
}


/*
 * XXX: navigation behaves incorrectly when a preedit string is set.
 * does this need to be fixed or will the preedit string always be unset
 * when navigating?
 */
static int inp_navigate_up(bInputWidget *inp)
{
	int line, x;
	if(inp->cursor == 0) return -1;
	if(bGetLineXAtOffset(inp->cont, inp_display_offset(inp, inp->cursor), &line, &x) < 0) return -1;
	if(line == 0) return 0;
	if(inp->curx < 0) inp->curx = x;
	int offset = bGetOffsetAtLineX(inp->cont, line-1, inp->curx);
	if (offset >= 0 && inp_password(inp))
		return g_utf8_offset_to_pointer(inp->text, MIN(offset / 3, g_utf8_strlen(inp->text, -1))) - inp->text;
	return offset;
}

static int inp_navigate_down(bInputWidget *inp)
{
	int line, x;
	if((unsigned int)inp->cursor >= strlen(inp->text)) return -1;
	if(bGetLineXAtOffset(inp->cont, inp_display_offset(inp, inp->cursor), &line, &x) < 0) return -1;
	if(line == bGetLastLine(inp->cont)) return strlen(inp->text);
	if(inp->curx < 0) inp->curx = x;
	int offset = bGetOffsetAtLineX(inp->cont, line+1, inp->curx);
	if (offset >= 0 && inp_password(inp))
		return g_utf8_offset_to_pointer(inp->text, MIN(offset / 3, g_utf8_strlen(inp->text, -1))) - inp->text;
	return offset;
}

static gboolean inp_reserve(bInputWidget *inp, int size)
{
	if (size < inp->bufsize) return TRUE;
	int capacity = inp->bufsize;
	while (size >= capacity) capacity *= 2;
	char *newtext;
	if (inp_password(inp)) {
		newtext = g_try_malloc(capacity);
		if (!newtext) return FALSE;
		strcpy(newtext, inp->text);
		explicit_bzero(inp->text, inp->bufsize);
		g_free(inp->text);
	} else {
		newtext = g_try_realloc(inp->text, capacity);
		if (!newtext) return FALSE;
	}
	inp->text = newtext;
	inp->bufsize = capacity;
	return TRUE;
}

static void inp_insert_text(bInputWidget *inp, const char *new_text)
{
	int textlen = strlen(inp->text), i = textlen + 1;
	int insertlen = strlen(new_text);
	if (!inp_password(inp)) g_debug("- insert: %s\n", new_text);
	if (!inp_reserve(inp, textlen + insertlen)) return;
	/* Insert insert string into text */
	while (i > inp->cursor) {
		i--;
		inp->text[i + insertlen] = inp->text[i];
	}
	memcpy(inp->text + inp->cursor, new_text, insertlen);
	inp->cursor += insertlen;
	inp->curx = -1; /* invalidate horizontal offset */
}

static int inp_handle_keydown(void *param, void *data)
{
	bInputWidget *inp = data;
	bKeyEvent *ev = param;
	int multiline = inp->flags &
		(B_INPUT_FLAG_MULTILINE | B_INPUT_FLAG_MULTILINE_WRAP);
	if (!inp->active) return 1;
	/* inp_navigate_* returns -1 when there is nowhere to navigate */
	if(ev->sym == XKB_KEY_BackSpace){
		int new_cursor = inp_navigate_prev(inp->text, inp->cursor);
		g_debug("Delete -> %d", new_cursor);
		if (new_cursor < 0)
			return 0;
		inp_delete_text(inp, new_cursor, 0);
		inp_report_state(inp);
		inp_update(inp);
		return 0;
	}
	else if(ev->sym == XKB_KEY_Left){
		int new_cursor = inp_navigate_prev(inp->text, inp->cursor);
		g_debug("Cursor left -> %d", new_cursor);
		if(new_cursor < 0){
			return 1;
		}
		inp->cursor = new_cursor;
		inp->curx = -1; /* invalidate horizontal offset */
		inp_update_cursor(inp);
		return 0;
	}
	else if(ev->sym == XKB_KEY_Right){
		int new_cursor = inp_navigate_next(inp->text, inp->cursor);
		g_debug("Cursor right -> %d", new_cursor);
		if(new_cursor < 0){
			return 1;
		}
		inp->cursor = new_cursor;
		inp->curx = -1; /* invalidate horizontal offset */
		inp_update_cursor(inp);
		return 0;
	}
	else if(multiline && ev->sym == XKB_KEY_Up){
		int new_cursor = inp_navigate_up(inp);
		g_debug("Cursor up -> %d", new_cursor);
		if(new_cursor < 0){
			return 1;
		}
		inp->cursor = new_cursor;
		inp_update_cursor(inp);
		return 0;
	}
	else if(multiline && ev->sym == XKB_KEY_Down){
		int new_cursor = inp_navigate_down(inp);
		g_debug("Cursor down -> %d", new_cursor);
		if(new_cursor < 0){
			return 1;
		}
		inp->cursor = new_cursor;
		inp_update_cursor(inp);
		return 0;
	}
	/* The lower-left soft key (mail on the KYF31, F3) inserts a newline. */
	else if(ev->sym == XKB_KEY_F3){
		if (multiline) {
			inp_insert_text(inp, "\n");
			inp_report_state(inp);
			inp_update(inp);
		}
		return 0;
	}
	else if(ev->sym == XKB_KEY_Return){
		/* The IME consumes Return when it commits a composition. Keep the
		 * card focused on its container so rendering cannot auto-focus us. */
		if (inp->preedit && *inp->preedit) return 0;
		bFocusBox(inp->wnd, inp->card, inp->card->box);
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
	bInputMethodEvent *ev = param;
	g_assert(inp->wnd);

	g_debug("IME update");
	if (!inp_password(inp) && (ev->delete_before || ev->delete_after)) {
		int new_cursor = inp->cursor - ev->delete_before;
		if (new_cursor < 0)
			new_cursor = 0;
		inp_delete_text(inp, new_cursor, ev->delete_after);
	}
	if (ev->commit_string)
		inp_insert_text(inp, ev->commit_string);
	/* text-input-v3: a done event without a preedit_string clears it */
	if (!inp_password(inp)) g_debug("- preedit: %s\n", ev->preedit ? ev->preedit : "(none)");
	inp_clear_preedit(inp);
	inp->preedit = g_strdup(ev->preedit);
	inp->preedit_cursor_begin = ev->preedit_cursor_begin;
	inp->preedit_cursor_end = ev->preedit_cursor_end;
	inp_report_state(inp);
	inp_update(inp);
	return 1;
}

static int inp_focus_handler(void *param, void *data)
{
	bFocusEvent *ev = param;
	bInputWidget *inp = data;
	if(inp->wnd) return 1;
	inp->wnd = ev->wnd;
	inp->card = ev->card;
	inp->im = bGetInputMethod(inp->wnd);
	inp_report_state(inp);
	inp_ime_enable(inp);
	bBindStyle(inp->box, inp->focused_style_name);
	bRegisterEventHandler(&inp->im->update, inp_handle_update, inp);
	bRegisterEventHandler(&inp->im->leave, inp_handle_leave, inp);
	bRegisterEventHandler(&inp->im->enter, inp_handle_enter, inp);
	bRegisterEventHandler(&inp->wnd->keydown, inp_handle_keydown, inp);
	bRegisterEventHandler(&inp->wnd->keyup, inp_handle_keyup, inp);
	return 1;
}

static int inp_unfocus_handler(void *param, void *data)
{
	bInputWidget *inp = data;
	if(!inp->wnd) return 1;
	bUnregisterEventHandler(&inp->im->update, inp_handle_update, inp);
	bUnregisterEventHandler(&inp->im->leave, inp_handle_leave, inp);
	bUnregisterEventHandler(&inp->im->enter, inp_handle_enter, inp);
	bUnregisterEventHandler(&inp->wnd->keydown, inp_handle_keydown, inp);
	bUnregisterEventHandler(&inp->wnd->keyup, inp_handle_keyup, inp);
	bBindStyle(inp->box, inp->style_name);
	inp_ime_disable(inp);
	g_clear_pointer(&inp->im, bDestroyInputMethod);
	inp->wnd = NULL;
	inp->card = NULL;
	return 1;
}

static int inp_destroy_handler(void *param, void *data)
{
	bInputWidget *inp = data;
	bClearEvent(&inp->change);
	g_free(inp->focused_style_name);
	g_free(inp->style_name);
	if (inp_password(inp)) explicit_bzero(inp->text, inp->bufsize);
	g_free(inp->text);
	inp_clear_preedit(inp);
	g_free(inp);
	return 1;
}

bInputWidget *bCreateInputWidget(const char *style_name,
				 bInputMode mode,
				 bInputFlags flags)
{
	bInputWidget *inp;
	bBox *content = NULL;

	inp = g_new0(bInputWidget, 1);
	inp->flags = flags;
	inp->mode = mode;
	inp->curx = -1;
	inp->bufsize = 512;
	inp->box = bBuildBox(bDefaultTheme(NULL), style_name, 1, &content);
	if (!inp->box) {
		g_free(inp);
		return NULL;
	}
	if (!content) {
		g_critical("%s content location not specified in theme",
			   style_name);
		bDestroyBoxRecursive(inp->box);
		g_free(inp);
		return NULL;
	}
	inp->box->focusable = 1;
	inp->style_name = g_strdup(style_name);
	inp->focused_style_name = g_strdup_printf("%s :focus", style_name);

	bAddContent(content, inp->cont = bCreateText(""));

	inp->cont->cursor_hscroll = (flags & B_INPUT_FLAG_MULTILINE_WRAP) ? 0 : 1;

	bRegisterEventHandler(&inp->box->focusin, inp_focus_handler, inp);
	bRegisterEventHandler(&inp->box->focusout, inp_unfocus_handler, inp);
	bRegisterEventHandler(&inp->box->destroy, inp_destroy_handler, inp);

	inp->text = g_malloc(inp->bufsize * sizeof(char));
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
	return g_strdup(inp_password(inp) ? inp->text : inp->cont->text);
}

int bSetInputText(bInputWidget *inp, const char *text)
{
	int newsize = strlen(text);
	if (!g_utf8_validate(text, -1, NULL)) {
		g_warning("Invalid UTF-8 string passed to text input");
		return -1;
	}
	if (!inp_reserve(inp, newsize)) return -1;
	if (inp_password(inp) && text != inp->text) {
		explicit_bzero(inp->text, inp->bufsize);
		inp_clear_preedit(inp);
	}
	strcpy(inp->text, text);
	if (inp->cursor > newsize) {
		inp->cursor = newsize;
		inp->curx = -1; /* invalidate horizontal offset */
	}
	/* A reused widget may retain a byte offset from a different document. */
	while (inp->cursor > 0 && (inp->text[inp->cursor] & 0xc0) == 0x80)
		inp->cursor--;
	inp_report_state(inp);
	inp_update(inp);
	return 0;
}
