/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_DRAW_H
#define BSH_IM_DRAW_H

#include <bananui/bananui.h>


/* One line of text in a candidate or menu window; extra is appended if it fits. */
void im_candidate_draw_text(bWindow *wnd, const char *text, int y, int size,
		const char *extra);

#endif
