/* SPDX-License-Identifier: MIT */
#include "../src/store.h"
#include <errno.h>

/* Fail creation of the atomic replacement only in the test daemon. */
int __real_g_mkstemp_full(char *tmpl, int flags, int mode);
int __wrap_g_mkstemp_full(char *tmpl, int flags, int mode)
{
    g_autofree char *marker = g_build_filename(sms_dir(), "no-space", NULL);
    if (g_file_test(marker, G_FILE_TEST_EXISTS)) {
        errno = ENOSPC;
        return -1;
    }
    return __real_g_mkstemp_full(tmpl, flags, mode);
}
