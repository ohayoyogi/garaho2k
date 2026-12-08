#include "text_edit.h"
#include <string.h>

typedef struct { char *text; guint cursor; } Echo;

static void echo_free(gpointer data)
{
    Echo *echo = data;
    g_free(echo->text);
    g_free(echo);
}

static void remember(ImTextEdit *edit)
{
    Echo *echo = g_new0(Echo, 1);
    echo->text = g_strdup(edit->text->str);
    echo->cursor = edit->cursor;
    g_queue_push_tail(&edit->echoes, echo);
    /* Bound memory if a client stops acknowledging input. */
    if (edit->echoes.length > 64) echo_free(g_queue_pop_head(&edit->echoes));
}

void im_text_edit_init(ImTextEdit *edit)
{
    edit->text = g_string_new(NULL);
    edit->phrases = g_array_new(FALSE, FALSE, sizeof(ImPhrase));
    g_queue_init(&edit->echoes);
}

void im_text_edit_clear(ImTextEdit *edit)
{
    g_string_free(edit->text, TRUE);
    g_array_unref(edit->phrases);
    g_queue_clear_full(&edit->echoes, echo_free);
}

void im_text_edit_focus(ImTextEdit *edit)
{
    g_queue_clear_full(&edit->echoes, echo_free);
}

void im_text_edit_surrounding(ImTextEdit *edit, const char *text, guint cursor)
{
    if (!g_utf8_validate(text, -1, NULL) || cursor > strlen(text) ||
        (text[cursor] & 0xc0) == 0x80) return;
    /* Earlier acknowledgements must not roll back locally queued commits. */
    for (GList *l = edit->echoes.head; l; l = l->next) {
        Echo *echo = l->data;
        if (echo->cursor == cursor && g_str_equal(echo->text, text)) {
            while (edit->echoes.head != l) echo_free(g_queue_pop_head(&edit->echoes));
            return;
        }
    }
    if (cursor == edit->cursor && g_str_equal(text, edit->text->str)) {
        g_queue_clear_full(&edit->echoes, echo_free);
        return;
    }
    g_queue_clear_full(&edit->echoes, echo_free);
    /* Cursor motion preserves conversion boundaries. External text changes
     * invalidate them rather than guessing across a clipped surrounding text. */
    if (!g_str_equal(text, edit->text->str)) {
        g_array_set_size(edit->phrases, 0);
        g_string_assign(edit->text, text);
    }
    edit->cursor = cursor;
}

void im_text_edit_insert(ImTextEdit *edit, const char *text, gboolean phrase)
{
    guint length = strlen(text);
    if (!length) return;
    remember(edit);
    for (guint i = 0; i < edit->phrases->len;) {
        ImPhrase *p = &g_array_index(edit->phrases, ImPhrase, i);
        if (p->begin < edit->cursor && p->end > edit->cursor) {
            g_array_remove_index(edit->phrases, i);
            continue;
        }
        if (p->begin >= edit->cursor) { p->begin += length; p->end += length; }
        i++;
    }
    if (phrase) {
        ImPhrase p = { edit->cursor, edit->cursor + length };
        g_array_append_val(edit->phrases, p);
    }
    g_string_insert(edit->text, edit->cursor, text);
    edit->cursor += length;
}

static int char_class(gunichar ch)
{
    GUnicodeScript script = g_unichar_get_script(ch);
    if (script == G_UNICODE_SCRIPT_HAN) return 0;
    if (script == G_UNICODE_SCRIPT_HIRAGANA) return 1;
    if (script == G_UNICODE_SCRIPT_KATAKANA || ch == 0x30fc || ch == 0xff70 ||
        ch == 0xff9e || ch == 0xff9f) return 2;
    if (script == G_UNICODE_SCRIPT_LATIN || g_unichar_isdigit(ch)) return 3;
    return 4;
}

guint im_text_phrase_begin(const ImTextEdit *edit)
{
    const char *text = edit->text->str, *p;
    guint floor = 0;
    int cls;
    if (!edit->cursor) return 0;
    for (guint i = 0; i < edit->phrases->len; i++) {
        ImPhrase range = g_array_index(edit->phrases, ImPhrase, i);
        if (range.begin < edit->cursor && range.end >= edit->cursor) return range.begin;
        if (range.end < edit->cursor) floor = MAX(floor, range.end);
    }
    p = g_utf8_prev_char(text + edit->cursor);
    cls = char_class(g_utf8_get_char(p));
    while (p > text + floor) {
        const char *prev = g_utf8_prev_char(p);
        if (char_class(g_utf8_get_char(prev)) != cls) break;
        p = prev;
    }
    return p - text;
}

guint im_text_edit_delete(ImTextEdit *edit, gboolean phrase)
{
    guint end = edit->cursor, begin, length;
    if (!end) return 0;
    begin = phrase ? im_text_phrase_begin(edit) :
        (guint)(g_utf8_prev_char(edit->text->str + end) - edit->text->str);
    length = end - begin;
    remember(edit);
    for (guint i = 0; i < edit->phrases->len;) {
        ImPhrase *p = &g_array_index(edit->phrases, ImPhrase, i);
        if (p->begin < end && p->end > begin) {
            /* Keep the remaining prefix/suffix of a partly deleted phrase. */
            p->begin = MIN(p->begin, begin);
            p->end = p->end > end ? p->end - length : begin;
            if (p->begin == p->end) { g_array_remove_index(edit->phrases, i); continue; }
        } else if (p->begin >= end) { p->begin -= length; p->end -= length; }
        i++;
    }
    g_string_erase(edit->text, begin, length);
    edit->cursor = begin;
    return length;
}

guint im_text_edit_delete_forward(ImTextEdit *edit, gboolean *after)
{
    *after = edit->cursor < edit->text->len;
    if (!*after) return im_text_edit_delete(edit, FALSE);
    guint begin = edit->cursor;
    guint end = g_utf8_next_char(edit->text->str + begin) - edit->text->str;
    guint length = end - begin;
    remember(edit);
    for (guint i = 0; i < edit->phrases->len;) {
        ImPhrase *p = &g_array_index(edit->phrases, ImPhrase, i);
        if (p->begin < end && p->end > begin) {
            p->begin = MIN(p->begin, begin);
            p->end = p->end > end ? p->end - length : begin;
            if (p->begin == p->end) { g_array_remove_index(edit->phrases, i); continue; }
        } else if (p->begin >= end) { p->begin -= length; p->end -= length; }
        i++;
    }
    g_string_erase(edit->text, begin, length);
    return length;
}

gboolean im_clear_press(ImClearHold *hold, guint32 now)
{
    if (hold->down) return FALSE;
    *hold = (ImClearHold) { .down = TRUE, .started = now, .next = IM_CLEAR_HOLD_MS };
    return TRUE;
}

gboolean im_clear_tick(ImClearHold *hold, guint32 now)
{
    if (!hold->down || (guint32)(now - hold->started) < hold->next) return FALSE;
    hold->repeated = TRUE;
    /* Do not burst after an event-loop stall. */
    hold->next = (guint32)(now - hold->started) + IM_CLEAR_REPEAT_MS;
    return TRUE;
}

int im_clear_release(ImClearHold *hold, guint32 now)
{
    int action;
    if (!hold->down) return 0;
    action = hold->repeated ? 0 : (guint32)(now - hold->started) >= IM_CLEAR_HOLD_MS ? 2 : 1;
    *hold = (ImClearHold) { 0 };
    return action;
}
