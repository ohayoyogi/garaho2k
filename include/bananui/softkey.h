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
#ifndef _BANANUI_SOFTKEY_H_
#define _BANANUI_SOFTKEY_H_
#include <bananui/widget.h>
#include <bananui/card.h>

typedef struct bsSoftkeyPanel {
	bCard *card;
	bBox *box, *lbox, *cbox, *rbox;
	bContent *lcont, *ccont, *rcont;
} bSoftkeyPanel;

bSoftkeyPanel *bCreateSoftkeyPanel(void);
void bDestroySoftkeyPanel(bSoftkeyPanel *sk);
void bSetSoftkeyText(bSoftkeyPanel *sk,
	const char *l, const char *c, const char *r);

#endif
