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
#ifndef _BANANUI_CARD_H_
#define _BANANUI_CARD_H_

#include <time.h>
#include <bananui/widget.h>
#include <bananui/window.h>

/**
 * SECTION:card
 * @title: bCard
 * @short_description: Group of widgets with transformations and navigation
 *
 * A #bCard is a wrapper around a box which simplifies rendering and
 * navigation. It lets the user scroll and move between widgets and also
 * provides an API for animated transformations.
 */

typedef struct bsCardAnmationXY {
	/*< private >*/
	double from[2], to[2], duration;
	struct timespec time;
} bCardAnimationXY;

typedef struct bsCardAnmation {
	/*< private >*/
	double from, to, duration;
	struct timespec time;
} bCardAnimation;

typedef struct bsCard {
	bBox *box;
	bBox *focus;
	bStyleSpec style;
	bEventHandler *keydown;
	bEventHandler *keyup;
	bEventHandler *prerender;
	bEventHandler *postrender;
	/*< private >*/
	bBox *saved_focus;
	int has_focus, scrolled_to_focus;
	bCardAnimationXY scale, translate, scroll;
	bCardAnimation rotate, opacity;
	double maxsx, maxsy;
} bCard;

typedef struct bsRenderParams {
	bWindow *wnd;
	bCard *card;
	cairo_t *renderer;
} bRenderParams;

typedef struct bsFocusEvent {
	bWindow *wnd;
	bCard *card;
	bBox *box;
} bFocusEvent;

bCard *bCreateCard(const char *style_name);
bCard *bBuildCard(bScript *script,
		  const char *style_name,
		  uint16_t n_refs,
		  bBox **refs);
void bScaleCard(bCard *card, double x, double y, double time);
void bRotateCard(bCard *card, double angle, double time);
void bTranslateCard(bCard *card, double x, double y, double time);
void bScrollCard(bCard *card, double x, double y, double time);
void bFadeCard(bCard *card, double opacity, double time);
void bAnimateCardWith(bCard *card, bCard *master);
int bAnimationComplete(bCard *card);
void bFocusBox(bWindow *wnd, bCard *card, bBox *box);
void bFocusCard(bWindow *wnd, bCard *card);
void bUnfocusCard(bWindow *wnd, bCard *card);
void bRenderCard(bWindow *wnd, bCard *card);
void bDestroyCard(bCard *card);

#endif
