#include <bananui/bananui.h>
#include <string.h>

static gboolean password_state_reported;
static void report(bInputMethod *im, bInputMode mode, bInputFlags flags,
                   const char *text, int cursor, int anchor)
{
    if (mode == B_INPUT_MODE_PASSWORD) {
        g_assert_cmpstr(text, ==, "");
        g_assert_cmpint(cursor, ==, 0);
        g_assert_cmpint(anchor, ==, 0);
        password_state_reported = TRUE;
    }
}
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

static int password_changed(void *param, void *data)
{
    g_assert_cmpstr(param, ==, data);
    return 1;
}

static void password(void)
{
    bWindow wnd = { .ops = &wnd_ops };
    bCard *card = bCreateCard("password test");
    bInputWidget *inp = bCreateInputWidget("input", B_INPUT_MODE_PASSWORD, B_INPUT_FLAG_NONE);
    g_assert_nonnull(inp);
    bAddBox(card->box, inp->box);
    bFocusCard(&wnd, card);
    bFocusBox(&wnd, card, inp->box);
    g_assert_true(password_state_reported);

    char committed[] = "例x";
    bRegisterEventHandler(&inp->change, password_changed, committed);
    bInputMethodEvent event = { .commit_string = "例x", .preedit = "a", .preedit_cursor_end = 1 };
    bTriggerEvent(inp->im->update, &event);
    g_assert_cmpstr(inp->cont->text, ==, "●●a");
    g_assert_cmpuint(inp->cont->cursor, ==, 6);
    g_autofree char *value = bGetInputText(inp);
    g_assert_cmpstr(value, ==, "例x");
    bUnregisterEventHandler(&inp->change, password_changed, committed);

    event = (bInputMethodEvent) { .preedit = "pending", .preedit_cursor_end = 7 };
    bTriggerEvent(inp->im->update, &event);
    g_assert_cmpstr(inp->cont->text, ==, "●●");
    event = (bInputMethodEvent) {0};
    bTriggerEvent(inp->im->update, &event);
    key(&wnd, XKB_KEY_Left);
    g_assert_cmpuint(inp->cont->cursor, ==, 3);
    key(&wnd, XKB_KEY_BackSpace);
    g_assert_cmpstr(inp->cont->text, ==, "●");
    bSetInputText(inp, "");
    for (int i = 0; i < inp->bufsize; i++) g_assert_cmpint(inp->text[i], ==, 0);
    bUnfocusCard(&wnd, card);
    bDestroyCard(card);
    g_free(card);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/input/feature-phone", input);
    g_test_add_func("/input/password", password);
    return g_test_run();
}
