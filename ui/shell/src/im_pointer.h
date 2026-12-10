/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef BSH_IM_POINTER_H
#define BSH_IM_POINTER_H

#include <stdint.h>

struct im_pointer;

/* The virtual pointer moved with the arrow keys. */
struct im_pointer *im_pointer_new(void);
void vp_move_x(struct im_pointer *pointer, uint32_t time, int d);
void vp_move_y(struct im_pointer *pointer, uint32_t time, int d);
void vp_button(struct im_pointer *pointer, uint32_t time, uint32_t code, int pressed);
void vp_enable(struct im_pointer *pointer);
void vp_disable(struct im_pointer *pointer);

#endif
