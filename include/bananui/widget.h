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
#ifndef _BANANUI_WIDGET_H_
#define _BANANUI_WIDGET_H_

#include <pango/pangocairo.h>
#include <bananui/utils.h>
#include <bananui/script.h>

/*=================== Enums ===================*/
typedef enum beAlignment {
	B_ALIGN_START,
	B_ALIGN_CENTER,
	B_ALIGN_END
} bAlignment;

typedef enum beContentFlags {
	B_CONTENT_END_AT_LAST_BASELINE = 1 /* Ignored */
} bContentFlags;

typedef enum beWrapMode {
	B_WRAP_ELLIPSIZE,
	B_WRAP_BREAK,
	B_WRAP_WORD,
	B_WRAP_ELLIPSIZE_START,
} bWrapMode;

typedef enum beFlowDirection {
	B_DOWN,
	B_LTR,
	B_UP,
	B_RTL,
} bFlowDirection;

typedef enum beContentType {
	B_CONTENT_TYPE_EMPTY,
	B_CONTENT_TYPE_TEXT,
	B_CONTENT_TYPE_IMAGE,
	B_CONTENT_TYPE_IMAGE_SVG
} bContentType;

typedef enum beWidgetType {
	B_WIDGET_TYPE_BOX,
	B_WIDGET_TYPE_CONTENT
} bWidgetType;

typedef enum beFontStyle {
	B_FONT_NORMAL = PANGO_STYLE_NORMAL,
	B_FONT_OBLIQUE = PANGO_STYLE_OBLIQUE,
	B_FONT_ITALIC = PANGO_STYLE_ITALIC,
} bFontStyle;

/*==================== Structs ========================*\
| Fields not declared as public are considered private. |
\*=====================================================*/

typedef struct bsRsvgHandleWrapper bRsvgHandleWrapper;

typedef struct bsWidgetListItem {
	struct bsBox *owner;
	bWidgetType type;
	union {
		struct bsBox *box;
		struct bsContent *cont;
	};
	struct bsWidgetListItem *prev, *next;
} bWidgetListItem;

typedef struct bsWidgetList {
	bWidgetListItem *first, *last;
} bWidgetList;

typedef struct bsStyle {
	double background_color[4];
	double content_color[4];
	double warn_color[4];
	double error_color[4];
	double success_color[4];

	double mgn_t, mgn_l, mgn_b, mgn_r;
	double pad_t, pad_l, pad_b, pad_r;

	int clip;

	bAlignment alignment, content_alignment;
	bFlowDirection flow_direction;
	bFontStyle font_style;
	bWrapMode wrap_mode;
	int font_weight, font_size;

	const char *font_name;

	double min_width, min_height, max_width, max_height, rounding_radius;

	void (*render_func)(cairo_t *cr,
			    double x, double y,
			    double width, double height,
			    void *rclass,
			    void *userdata);
	void *render_class, *render_userdata;
} bStyle;

typedef struct bsComputedLayout {
	/* WARNING: Public values are undefined before render */
	double width, height;
	double top, left;

	/* private properties */
	double used_width, used_height;
	unsigned int width_stretches, height_stretches;
	int horizontal;
	bStyle style;
	unsigned int token;
} bComputedLayout;

typedef struct bsStyleSpec {
	unsigned int override_background_color : 1;
	unsigned int override_content_color : 1;
	unsigned int override_warn_color : 1;
	unsigned int override_error_color : 1;
	unsigned int override_success_color : 1;
	unsigned int override_mgn_l : 1;
	unsigned int override_mgn_r : 1;
	unsigned int override_mgn_t : 1;
	unsigned int override_mgn_b : 1;
	unsigned int override_pad_l : 1;
	unsigned int override_pad_r : 1;
	unsigned int override_pad_t : 1;
	unsigned int override_pad_b : 1;
	unsigned int override_rounding_radius : 1;
	unsigned int override_min_width : 1;
	unsigned int override_min_height : 1;
	unsigned int override_max_width : 1;
	unsigned int override_max_height : 1;
	unsigned int override_clip : 1;
	unsigned int override_alignment : 1;
	unsigned int override_content_alignment : 1;
	unsigned int override_flow_direction : 1;
	unsigned int override_font_style : 1;
	unsigned int override_wrap_mode : 1;
	unsigned int override_font_size : 1;
	unsigned int override_font_weight : 1;

	bStyle items;
} bStyleSpec;

typedef struct bsBox {
	bWidgetList children;
	bComputedLayout computed;

	bStyleSpec *style, *custom_style;

	unsigned int focusable : 1;

	bEventHandler *focusin, *focusout, *click, *skright,
		*skleft, *destroy;
	struct bsWidgetListItem *self;
} bBox;

void bGetBackgroundColor(bBox *box, double *r, double *g, double *b, double *a);
void bGetContentColor(bBox *box, double *r, double *g, double *b, double *a);
void bGetContentWarnColor(bBox *box, double *r, double *g, double *b, double *a);
void bGetContentErrorColor(bBox *box, double *r, double *g, double *b, double *a);
void bGetContentSuccessColor(bBox *box, double *r, double *g, double *b, double *a);

bAlignment bGetAlignment(bBox *box);
bAlignment bGetContentAlignment(bBox *box);
bFlowDirection bGetFlowDirection(bBox *box);
const char *bGetFontName(bBox *box);
double bGetFontSize(bBox *box);
bFontStyle bGetFontStyle(bBox *box);
double bGetFontWeight(bBox *box);

typedef struct bsContent {
	double imgscale, svgwidth, svgheight, xoffset, yoffset;
	size_t cursor;
	unsigned int cursor_hscroll : 1;
	unsigned int cursor_visible : 1;
	int svgrecolor;
	PangoFontDescription *font;
	PangoLayout *lt;
	bContentType type;
	union {
		char *text;
		cairo_surface_t *imgsurf;
		bRsvgHandleWrapper *rsvghandle;
		void *data;
	};
	double width, height;
	struct bsWidgetListItem *self;
} bContent;

/* Public API */

bScript *bDefaultTheme(bScript *theme);

void bComputeSizes(cairo_t *renderer, bBox *box);
void bRenderBox(cairo_t *renderer, bBox *box, double top, double left);

int bInsertBox(bBox *box, bBox *before);
int bAddBox(bBox *box, bBox *child);
int bAddContent(bBox *box, bContent *cont);
int bAddFill(bBox *box);

bBox *bCreateBox(const char *style_name);
void bBindStyle(bBox *box, const char *style_name);

void bInvalidate(bBox *box);
void bInvalidateWithChildren(bBox *box);

bContent *bCreateEmpty(void);
bContent *bCreateText(const char *txt);
bContent *bCreateImage(const char *filename);
bContent *bCreateIcon(const char *name, int size);
void bClearContent(bContent *cont);
int bGetLineXAtOffset(bContent *cont, int cursor, int *line, int *x);
int bGetOffsetAtLineX(bContent *cont, int line, int x);
int bGetLastLine(bContent *cont);
int bSetText(bContent *cont, const char *txt);
int bSetImagePath(bContent *cont, const char *filename);
int bSetIcon(bContent *cont, const char *name, int size);

void bDestroyBoxRecursive(bBox *box);
void bDestroyBoxChildren(bBox *box);

static inline int _bBoxRefNull(void *param, void *data)
{
	bBox **dest = data;
	*dest = NULL;
	return 1;
}

static inline void bBoxRef(bBox **dest, bBox *box)
{
	*dest = box;
	bRegisterEventHandler(&box->destroy, _bBoxRefNull, dest);
}

static inline void bBoxUnref(bBox **dest)
{
	if (*dest) {
		bUnregisterEventHandler(&(*dest)->destroy, _bBoxRefNull, dest);
		*dest = NULL;
	}
}

#endif
