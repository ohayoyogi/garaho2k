#pragma once
#include <glib.h>

#define IM_CLEAR_HOLD_MS 700
#define IM_CLEAR_REPEAT_MS 350

typedef struct { guint begin, end; } ImPhrase;
typedef struct {
    GString *text;
    guint cursor;
    GArray *phrases;
    GQueue echoes;
} ImTextEdit;
typedef struct { gboolean down, repeated; guint32 started, next; } ImClearHold;

void im_text_edit_init(ImTextEdit *edit);
void im_text_edit_clear(ImTextEdit *edit);
void im_text_edit_focus(ImTextEdit *edit);
void im_text_edit_surrounding(ImTextEdit *edit, const char *text, guint cursor);
void im_text_edit_insert(ImTextEdit *edit, const char *text, gboolean phrase);
guint im_text_edit_delete(ImTextEdit *edit, gboolean phrase);
guint im_text_edit_delete_forward(ImTextEdit *edit, gboolean *after);
guint im_text_phrase_begin(const ImTextEdit *edit);
gboolean im_clear_press(ImClearHold *hold, guint32 now);
gboolean im_clear_tick(ImClearHold *hold, guint32 now);
/* 0: cancelled/orphan, 1: character, 2: phrase. */
int im_clear_release(ImClearHold *hold, guint32 now);
