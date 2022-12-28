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
#include <bananui/softkey.h>

bSoftkeyPanel *bCreateSoftkeyPanel(void)
{
	bSoftkeyPanel *panel;
	panel = g_malloc(sizeof(bSoftkeyPanel));
	panel->card = bCreateCard("fill");
	bAddBox(panel->card->box, bCreateBox("fill"));
	bAddBox(panel->card->box,
		panel->box = bCreateBox("softkeys"));
	bAddBox(panel->box,
		panel->lbox = bCreateBox("softkeys:left"));
	bAddBox(panel->box,
		panel->cbox = bCreateBox("softkeys:center"));
	bAddBox(panel->box,
		panel->rbox = bCreateBox("softkeys:right"));
	bAddContent(panel->lbox,
		panel->lcont = bCreateEmpty());
	bAddContent(panel->cbox,
		panel->ccont = bCreateEmpty());
	bAddContent(panel->rbox,
		panel->rcont = bCreateEmpty());
	return panel;
}

void bSetSoftkeyText(bSoftkeyPanel *sk,
	const char *l, const char *c, const char *r)
{
	if(l) bSetText(sk->lcont, l);
	if(c) bSetText(sk->ccont, c);
	if(r) bSetText(sk->rcont, r);
}

void bDestroySoftkeyPanel(bSoftkeyPanel *sk)
{
	if(!sk) return;
	bDestroyCard(sk->card);
	g_free(sk);
}
