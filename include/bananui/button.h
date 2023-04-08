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
#ifndef _BANANUI_BUTTON_H_
#define _BANANUI_BUTTON_H_

#include <bananui/widget.h>
#include <bananui/utils.h>

/*== BUTTONS ==*/
typedef enum beButtonFunc {
	B_BUTTON_FUNC_PUSHBUTTON,
	B_BUTTON_FUNC_CHECKBOX,
	B_BUTTON_FUNC_RADIO
} bButtonFunc;
typedef struct bsButtonWidget {
	bBox *box;
	bContent *icon;
	bContent *text;
	bContent *subtitle;

	bButtonFunc func;
	int state, focused;

	char *style_name;
	char *focused_style_name;

	bBox *subbox, *subbox2, *iconbox;
} bButtonWidget;

bButtonWidget *bCreateButtonWidget(const char *text,
				   const char *style_name,
				   bButtonFunc func);
void bSetButtonState(bButtonWidget *btn, int state);
void bSetButtonText(bButtonWidget *btn, const char *text);
void bSetButtonSubtitle(bButtonWidget *btn, const char *subtitle);
void bSetButtonIcon(bButtonWidget *btn, const char *icon, int size);

#endif
