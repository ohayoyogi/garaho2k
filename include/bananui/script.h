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
#ifndef _BANANUI_SCRIPT_H_
#define _BANANUI_SCRIPT_H_

#include <stdint.h>

typedef struct bsStyleSpec bStyleSpec;
typedef struct bsBox bBox;
typedef struct bsScript bScript;

bScript *bLoadScript(const char *name);
int bExecuteScript(bScript *script, const char *entrypoint);
int bBuildStyle(bScript *script, bStyleSpec *style, const char *style_name);
bBox *bBuildBox(bScript *script, const char *style_name,
		uint16_t n_refs, bBox **refs);

#endif
