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

/**
 * SECTION:button
 * @title: Button
 * @short_description: Focusable and clickable widget with text and icons
 *
 * The #bButtonWidget can be used to show simple pushbuttons, menu items,
 * checkboxes, radio buttons and other clickable button-like items. The
 * look of the button is determined by the style.
 */

/**
 * bButtonFunc:
 * @B_BUTTON_FUNC_PUSHBUTTON: normal button, state ignored
 * @B_BUTTON_FUNC_CHECKBOX: button state controls checkbox icon
 * @B_BUTTON_FUNC_RADIO: button state controls radio button icon
 *
 * Specifies the function of the button's state.
 */
typedef enum beButtonFunc {
	B_BUTTON_FUNC_PUSHBUTTON,
	B_BUTTON_FUNC_CHECKBOX,
	B_BUTTON_FUNC_RADIO
} bButtonFunc;


/**
 * bButtonWidget:
 * @box: the box widget containing this button. When destroyed, this structure is also destroyed.
 *
 * Contains the button's data and sub-widgets.
 */
typedef struct bsButtonWidget {
	bBox *box;

	/*< private >*/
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
