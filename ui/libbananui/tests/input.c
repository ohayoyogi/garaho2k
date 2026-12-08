#include <bananui/bananui.h>
#include <string.h>

static void report(bInputMethod *im, bInputMode mode, bInputFlags flags,
                   const char *text, int cursor, int anchor) { }
static void im_noop(bInputMethod *im) { }
static void im_destroy(bInputMethod *im) { }
static const bInputMethodOps im_ops = { report, im_noop, im_noop, im_destroy };
static bInputMethod *get_im(bWindow *wnd)
{
    bInputMethod *im = g_new0(bInputMethod, 1);
    im->ops = &im_ops;
    return im;
}
static void request_frame(bWindow *wnd) { }
static const bWindowOps wnd_ops = { .get_input_method = get_im, .request_frame = request_frame };

static int key(bWindow *wnd, xkb_keysym_t sym)
{
    bKeyEvent ev = { .wnd = wnd, .sym = sym };
    return bTriggerEvent(wnd->keydown, &ev);
}

static void input(void)
{
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 240, 400);
    bWindow wnd = { .ops = &wnd_ops, .width = 240, .height = 400,
                    .renderer = cairo_create(surface) };
    bCard *card = bCreateCard("input test");
    bInputWidget *inp = bCreateInputWidget("wrap-input", B_INPUT_MODE_NORMAL, B_INPUT_FLAG_MULTILINE_WRAP);
    g_assert_nonnull(inp);
    bAddBox(card->box, inp->box);
    bFocusCard(&wnd, card);
    bFocusBox(&wnd, card, inp->box);
    g_assert_cmpint(key(&wnd, XKB_KEY_BackSpace), ==, 0);
    g_assert_true(inp->active);
    g_assert_cmpint(key(&wnd, XKB_KEY_F3), ==, 0);
    g_assert_cmpstr(inp->text, ==, "\n");
    bInputMethodEvent ev = { .preedit = "東京です", .preedit_cursor_begin = 0,
                            .preedit_cursor_end = strlen("東京") };
    bTriggerEvent(inp->im->update, &ev);
    g_assert_cmpuint(inp->cont->cursor, ==, 1);
    PangoAttrList *attrs = inp->cont->text_attrs;
    g_assert_nonnull(attrs);
    PangoAttrIterator *iter = pango_attr_list_get_iterator(attrs);
    g_assert_true(pango_attr_iterator_next(iter));
    PangoAttribute *underline = pango_attr_iterator_get(iter, PANGO_ATTR_UNDERLINE);
    g_assert_nonnull(underline);
    g_assert_cmpint(((PangoAttrInt *)underline)->value, ==, PANGO_UNDERLINE_DOUBLE);
    /* The clause being converted is inverted; the rest of the preedit is on a pale band. */
    PangoAttrColor *bg = (PangoAttrColor *)pango_attr_iterator_get(iter, PANGO_ATTR_BACKGROUND);
    g_assert_nonnull(bg);
    g_assert_cmpuint(bg->color.red, ==, 0x1e1e);
    g_assert_true(pango_attr_iterator_next(iter));
    bg = (PangoAttrColor *)pango_attr_iterator_get(iter, PANGO_ATTR_BACKGROUND);
    g_assert_nonnull(bg);
    g_assert_cmpuint(bg->color.red, ==, 0xc0c0);
    underline = pango_attr_iterator_get(iter, PANGO_ATTR_UNDERLINE);
    g_assert_cmpint(((PangoAttrInt *)underline)->value, ==, PANGO_UNDERLINE_SINGLE);
    pango_attr_iterator_destroy(iter);
    bRenderCard(&wnd, card);
    g_assert_nonnull(pango_layout_get_attributes(inp->cont->lt));
    /* An unhandled Return must never add a newline or drop preedit. */
    key(&wnd, XKB_KEY_Return);
    g_assert_true(inp->active);
    ev = (bInputMethodEvent) { .commit_string = "東京です" };
    bTriggerEvent(inp->im->update, &ev);
    key(&wnd, XKB_KEY_Return);
    g_assert_false(inp->active);
    g_assert_true(card->focus == card->box);
    g_assert_cmpstr(inp->text, ==, "\n東京です");
    bRenderCard(&wnd, card);
    g_assert_false(inp->active);
    bFocusBox(&wnd, card, inp->box);
    inp->flags = B_INPUT_FLAG_NONE;
    key(&wnd, XKB_KEY_F3);
    g_assert_cmpstr(inp->text, ==, "\n東京です");
    /* UTF-8 deletion is measured in bytes by the protocol. */
    ev = (bInputMethodEvent) { .delete_before = strlen("です") };
    bTriggerEvent(inp->im->update, &ev);
    g_assert_cmpstr(inp->text, ==, "\n東京");
    bUnfocusCard(&wnd, card);
    bDestroyCard(card);
    g_free(card);
    cairo_destroy(wnd.renderer);
    cairo_surface_destroy(surface);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/input/feature-phone", input);
    return g_test_run();
}
