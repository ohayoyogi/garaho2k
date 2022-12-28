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
#include <stdlib.h>
#include <bananui/widget.h>
#include <bananui/button.h>

static int focus_handler(void *param, void *data)
{
	bButtonWidget *btn = data;
	bBindStyle(btn->box, btn->focused_style_name);
	btn->focused = 1;
	return 1;
}

static int unfocus_handler(void *param, void *data)
{
	bButtonWidget *btn = data;
	bBindStyle(btn->box, btn->style_name);
	btn->focused = 0;
	return 1;
}

static int btn_destroy_handler(void *param, void *data)
{
	bButtonWidget *btn = data;
	g_free(btn);
	return 1;
}

bButtonWidget *bCreateButtonWidget(const char *text,
		const char *style_name, const char *focused_style_name,
		bButtonFunc func)
{
	bButtonWidget *btn;
	btn = g_malloc0(sizeof(bButtonWidget));
	if(!btn) return NULL;
	btn->style_name = style_name;
	btn->focused_style_name = focused_style_name;
	btn->func = func;
	btn->box = bCreateBox(style_name);
	if(!btn->box){
		g_free(btn);
		return NULL;
	}
	btn->box->focusable = 1;
	bAddBox(btn->box,
		btn->iconbox = bCreateBox("button:icon"));
	bAddContent(btn->iconbox,
		btn->icon = bCreateEmpty());
	bAddBox(btn->box,
		btn->subbox = bCreateBox("button:sub"));
	bAddContent(btn->subbox,
		btn->cont = bCreateText(text));
	bAddBox(btn->subbox,
		btn->subbox2 = bCreateBox("button:sub:sub"));
	bAddContent(btn->subbox2,
		btn->subtitle = bCreateEmpty());
	if(func == B_BUTTON_FUNC_RADIO){
		bSetIcon(btn->icon, "radio-symbolic", 24);
	}
	else if(func == B_BUTTON_FUNC_CHECKBOX){
		bSetIcon(btn->icon, "checkbox-symbolic", 24);
	}
	bRegisterEventHandler(&btn->box->focusin, focus_handler, btn);
	bRegisterEventHandler(&btn->box->focusout, unfocus_handler, btn);
	bRegisterEventHandler(&btn->box->destroy, btn_destroy_handler, btn);
	return btn;
}

void bSetButtonState(bButtonWidget *btn, int state)
{
	if(btn->state == state) return;
	btn->state = state;
	if(btn->func == B_BUTTON_FUNC_RADIO && state == 0){
		bSetIcon(btn->icon, "radio-symbolic", 24);
	}
	else if(btn->func == B_BUTTON_FUNC_RADIO && state == 1){
		bSetIcon(btn->icon, "radio-checked-symbolic", 24);
	}
	else if(btn->func == B_BUTTON_FUNC_CHECKBOX && state == 0){
		bSetIcon(btn->icon, "checkbox-symbolic", 24);
	}
	else if(btn->func == B_BUTTON_FUNC_CHECKBOX && state == 1){
		bSetIcon(btn->icon, "checkbox-checked-symbolic", 24);
	}
}
