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

/*== INPUT BOXES ==*/
typedef struct bsInputWidget {
	bBox *box;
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

	const char *style_name, *focused_style_name;

	bBox *outerbox, *innerbox, *textbox;
	bContent *cont;
} bInputWidget;

bInputWidget *bCreateInputWidget(const char *style_name,
		const char *focused_style_name,
		bInputMode mode, bInputFlags flags);

char *bGetInputText(bInputWidget *inp);
int bSetInputText(bInputWidget *inp, const char *text);

#endif
