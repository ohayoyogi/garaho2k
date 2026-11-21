/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <glib.h>
#include "softkey_layer_policy.h"

static void focus_transitions(void)
{
    void *current = NULL;
    int home, dialog;
    g_assert_true(softkey_layer_focus(&current, &home, 1));
    g_assert_true(softkey_layer_focus(&current, &dialog, 1));
    g_assert_true(softkey_layer_focus(&current, &home, 0));
    g_assert_false(softkey_layer_focus(&current, &dialog, 0));
    g_assert_false(softkey_layer_focus(&current, &home, 0));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/softkeys/layer-focus", focus_transitions);
    return g_test_run();
}
