/* SPDX-License-Identifier: MIT */
/* Test-only fallback for a root-owned /dev/shm in the emulated rootfs.
 * Product binaries and phone sessions do not use this preload library. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <string.h>

static int local_path(char *path, size_t size, const char *name)
{
    const char *directory = getenv("BANANUI_TEST_SHM_DIR");
    if (!directory || !*directory) return 0;
    while (*name == '/') name++;
    if (!*name || strchr(name, '/')) { errno = EINVAL; return -1; }
    if (snprintf(path, size, "%s/%s", directory, name) >= (int)size) { errno = ENAMETOOLONG; return -1; }
    return 1;
}
int shm_open(const char *name, int flags, mode_t mode)
{
    char path[PATH_MAX];
    int result = local_path(path, sizeof path, name);
    if (result < 0) return -1;
    if (result) return open(path, flags | O_CLOEXEC, mode);
    int (*original)(const char *, int, mode_t) = dlsym(RTLD_NEXT, "shm_open");
    return original(name, flags, mode);
}
int shm_unlink(const char *name)
{
    char path[PATH_MAX];
    int result = local_path(path, sizeof path, name);
    if (result < 0) return -1;
    if (result) return unlink(path);
    int (*original)(const char *) = dlsym(RTLD_NEXT, "shm_unlink");
    return original(name);
}
