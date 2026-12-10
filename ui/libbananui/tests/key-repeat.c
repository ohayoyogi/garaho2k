/* SPDX-License-Identifier: LGPL-3.0-or-later */
#include <bananui/window.h>
#include <xkbcommon/xkbcommon.h>

enum { KEY_A = 8, KEY_B, REPEAT_DELAY = 80, REPEAT_RATE = 30 };

enum action { RELEASE, STOP, NEXT_KEY, STOP_OTHER, DESTROY };

struct test_case {
	enum action action;
	unsigned int repeat;
};

struct fixture {
	bWindow *window;
	bWindow *other;
	const struct test_case *test;
	unsigned int repeats_a, repeats_b, releases;
	guint replacement_id;
	gint64 repeat_time;
};

static int init_window(bWindow *wnd, const char *title, const char *app_id,
		int fullscreen, int width, int height)
{
	const char keymap_text[] =
		"xkb_keymap {"
		"xkb_keycodes { minimum = 8; maximum = 9; <A> = 8; <B> = 9; };"
		"xkb_types { type \"ONE_LEVEL\" { modifiers = None; }; };"
		"xkb_compatibility {};"
		"xkb_symbols {"
		"key <A> { repeat = yes, [ a ] };"
		"key <B> { repeat = yes, [ b ] };"
		"};"
		"};";
	struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	g_assert_nonnull(ctx);
	struct xkb_keymap *keymap = xkb_keymap_new_from_string(ctx,
			keymap_text, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
	g_assert_nonnull(keymap);
	wnd->xkbstate = xkb_state_new(keymap);
	g_assert_nonnull(wnd->xkbstate);
	xkb_keymap_unref(keymap);
	xkb_context_unref(ctx);

	wnd->private = wnd;
	wnd->key_repeat_delay = REPEAT_DELAY;
	wnd->key_repeat_rate = REPEAT_RATE;
	return 0;
}

static void destroy_window(bWindow *wnd)
{
	xkb_state_unref(wnd->xkbstate);
}

static bWindow *create_window(void)
{
	static bDisplay display;
	static const bWindowOps ops = {
		.init = init_window,
		.destroy = destroy_window,
	};
	bWindow *wnd = bCreateWindow2("Key repeat", NULL, 0, 0, 0, &display, &ops);
	g_assert_nonnull(wnd);
	return wnd;
}

static int keyup(void *event, void *data)
{
	struct fixture *f = data;
	f->releases++;
	return 1;
}

static int keydown(void *event, void *data)
{
	bKeyEvent *ev = event;
	struct fixture *f = data;
	f->repeat_time = g_get_monotonic_time();
	if(ev->keycode == KEY_B){
		if(ev->is_repeat) f->repeats_b++;
		return 1;
	}
	g_assert_cmpuint(ev->keycode, ==, KEY_A);
	if(ev->is_repeat) f->repeats_a++;
	if(!f->test || f->test->repeat != f->repeats_a) return 1;

	switch(f->test->action){
	case RELEASE:
		bWindowKey(ev->wnd, KEY_A, XKB_KEY_UP);
		break;
	case STOP:
		bStopKeyRepeat(ev->wnd);
		break;
	case NEXT_KEY:
		bWindowKey(ev->wnd, KEY_B, XKB_KEY_DOWN);
		f->replacement_id = ev->wnd->timeout_id;
		break;
	case STOP_OTHER:
		bStopKeyRepeat(f->other);
		break;
	case DESTROY:
		f->window = NULL;
		bDestroyWindow(ev->wnd);
		break;
	}
	return 1;
}

static void setup(struct fixture *f)
{
	f->window = create_window();
	bRegisterEventHandler(&f->window->keydown, keydown, f);
	bRegisterEventHandler(&f->window->keyup, keyup, f);
}

static gboolean expire(gpointer data)
{
	gboolean *expired = data;
	*expired = TRUE;
	return G_SOURCE_REMOVE;
}

static void wait_for_repeats(const unsigned int *count, unsigned int target)
{
	gboolean expired = FALSE;
	guint watchdog = g_timeout_add_full(G_PRIORITY_LOW, 5000, expire, &expired, NULL);
	while(*count < target && !expired)
		g_main_context_iteration(NULL, TRUE);
	g_assert_false(expired);
	g_source_remove(watchdog);
}

static void assert_stopped(bWindow *wnd)
{
	g_assert_cmpuint(wnd->timeout_id, ==, 0);
}

static void normal(void)
{
	struct fixture f = {0};
	setup(&f);
	gint64 pressed = g_get_monotonic_time();
	bWindowKey(f.window, KEY_A, XKB_KEY_DOWN);
	wait_for_repeats(&f.repeats_a, 1);
	g_assert_cmpint(f.repeat_time - pressed, >=, REPEAT_DELAY * 1000);
	gint64 first = f.repeat_time;
	wait_for_repeats(&f.repeats_a, 2);
	g_assert_cmpint(f.repeat_time - first, >=, REPEAT_RATE * 1000);

	guint id = f.window->timeout_id;
	bWindowKey(f.window, KEY_A, XKB_KEY_UP);
	assert_stopped(f.window);
	g_assert_null(g_main_context_find_source_by_id(NULL, id));
	g_assert_cmpuint(f.releases, ==, 1);
	bDestroyWindow(f.window);
}

static void reentrant(gconstpointer data)
{
	const struct test_case *test = data;
	struct fixture f = { .test = test };
	setup(&f);
	if(test->action == STOP_OTHER){
		f.other = create_window();
		bWindowKey(f.other, KEY_A, XKB_KEY_DOWN);
	}

	bWindowKey(f.window, KEY_A, XKB_KEY_DOWN);
	if(test->repeat == 2)
		wait_for_repeats(&f.repeats_a, 1);
	if(test->repeat){
		guint old_id = f.window->timeout_id;
		g_assert_cmpuint(old_id, !=, 0);
		wait_for_repeats(&f.repeats_a, test->repeat);
		g_assert_null(g_main_context_find_source_by_id(NULL, old_id));
	}
	switch(test->action){
	case RELEASE:
		g_assert_cmpuint(f.releases, ==, 1);
		assert_stopped(f.window);
		break;
	case STOP:
		assert_stopped(f.window);
		break;
	case NEXT_KEY: {
		g_assert_cmpuint(f.replacement_id, !=, 0);
		g_assert_cmpuint(f.window->timeout_id, ==, f.replacement_id);
		wait_for_repeats(&f.repeats_b, 2);
		g_assert_cmpuint(f.repeats_a, ==, test->repeat);
		bWindowKey(f.window, KEY_B, XKB_KEY_UP);
		assert_stopped(f.window);
		gboolean expired = FALSE;
		g_timeout_add_full(G_PRIORITY_LOW, 2 * REPEAT_DELAY, expire, &expired, NULL);
		while(!expired)
			g_main_context_iteration(NULL, TRUE);
		g_assert_cmpuint(f.repeats_b, ==, 2);
		break;
	}
	case STOP_OTHER:
		assert_stopped(f.other);
		wait_for_repeats(&f.repeats_a, 2);
		bDestroyWindow(f.other);
		break;
	case DESTROY:
		g_assert_null(f.window);
		break;
	}

	if(f.window) bDestroyWindow(f.window);
}

int main(int argc, char **argv)
{
	static const struct {
		const char *path;
		struct test_case test;
	} cases[] = {
		{ "/key-repeat/press/release", { RELEASE, 0 } },
		{ "/key-repeat/press/stop", { STOP, 0 } },
		{ "/key-repeat/press/next-key", { NEXT_KEY, 0 } },
		{ "/key-repeat/press/stop-other", { STOP_OTHER, 0 } },
		{ "/key-repeat/press/destroy", { DESTROY, 0 } },
		{ "/key-repeat/first/stop", { STOP, 1 } },
		{ "/key-repeat/first/next-key", { NEXT_KEY, 1 } },
		{ "/key-repeat/first/destroy", { DESTROY, 1 } },
		{ "/key-repeat/interval/stop", { STOP, 2 } },
		{ "/key-repeat/interval/next-key", { NEXT_KEY, 2 } },
		{ "/key-repeat/interval/destroy", { DESTROY, 2 } },
	};

	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/key-repeat/normal", normal);
	for(unsigned int i = 0; i < G_N_ELEMENTS(cases); i++)
		g_test_add_data_func(cases[i].path, &cases[i].test, reentrant);
	return g_test_run();
}
