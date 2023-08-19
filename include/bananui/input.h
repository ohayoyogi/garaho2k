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
#ifndef _BANANUI_INPUT_H_
#define _BANANUI_INPUT_H_

#include <bananui/widget.h>
#include <bananui/window.h>

/**
 * SECTION:input
 * @title: Input
 * @short_description: Widget for entering text
 *
 * A #bInputWidget lets the user enter text using the system input method.
 * The input method is automatically obtained from the window when the
 * input widget is focused.
 *
 * The keyboard is currently only used for navigation and can't be used
 * to enter text directly. The bananui-shell implements an input method
 * usable on feature phones.
 *
 * Usage of #bInputWidget is designed to be similar to #bButtonWidget.
 */


typedef struct bsInputWidget {
	bBox *box;

	/*< private >*/
	char *text, *preedit;
	int bufsize;
	bEventHandler *change;

	bInputMode mode;
	bInputFlags flags;
	unsigned int focused : 1;
	unsigned int active : 1;
	int cursor, curx;
	bWindow *wnd;
	bInputMethod *im;

	char *style_name, *focused_style_name;

	bContent *cont;
} bInputWidget;

bInputWidget *bCreateInputWidget(const char *style_name,
				 bInputMode mode,
				 bInputFlags flags);

char *bGetInputText(bInputWidget *inp);
int bSetInputText(bInputWidget *inp, const char *text);

#endif
