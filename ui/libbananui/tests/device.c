/* SPDX-License-Identifier: LGPL-3.0-or-later */
#include "../src/device.c"
#include <linux/input-event-codes.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <unistd.h>

static void profile(void)
{
 if (g_test_subprocess()) {
  g_assert_true(bDeviceRoleMatches(B_DEVICE_SOFT_LEFT, KEY_F12));
  g_assert_true(bDeviceRoleMatches(B_DEVICE_SOFT_LEFT, KEY_F11));
  g_assert_false(bDeviceRoleMatches(B_DEVICE_SOFT_LEFT, KEY_F1));
  g_assert_true(bDeviceRoleMatches(B_DEVICE_USER1, KEY_HANGEUL));
  g_assert_true(bDeviceRoleMatches(B_DEVICE_1, KEY_1));
  g_assert_true(bDeviceRoleMatches(B_DEVICE_1, KEY_NUMERIC_1));
  g_assert_cmpstr(bDeviceGetString("network", "wifi"), ==, "test0");
  g_assert_cmpstr(bDeviceGetString("network", "qmux"), ==, "/dev/wwan0qmi0");
  g_assert_cmpint(bDeviceKeyRole(KEY_F12), ==, B_DEVICE_SOFT_LEFT);
  return;
 }
 g_autofree char *path = NULL;
 int fd = g_file_open_tmp("bananui-profile-XXXXXX", &path, NULL);
 g_assert_cmpint(fd, >=, 0); close(fd);
 g_assert_true(g_file_set_contents(path, "[keys]\nsoft-left=KEY_F12, KEY_F11, KEY_NOT_REAL\nuser1=KEY_HANGUEL\n[network]\nwifi=test0\n", -1, NULL));
 g_setenv("BANANUI_DEVICE_PROFILE", path, TRUE);
 g_test_trap_subprocess(NULL, 0, 0);
 g_test_trap_assert_passed();
 g_unlink(path);
}
static void matching(void)
{
 g_autofree char *dir = g_dir_make_tmp("bananui-devices-XXXXXX", NULL);
 g_autofree char *devices = g_build_filename(dir, "bananui", "devices", NULL);
 g_autofree char *first = g_build_filename(devices, "vendor,first.ini", NULL);
 g_autofree char *second = g_build_filename(devices, "vendor,second.ini", NULL);
 g_autofree char *dt = g_build_filename(dir, "compatible", NULL);
 g_autofree char *override = g_build_filename(dir, "override.ini", NULL);
 const char *dirs[] = { dir, NULL };
 const char compatible[] = "vendor,first\0vendor,second\0";
 g_mkdir_with_parents(devices, 0700);
 g_file_set_contents(first, "[device]\nname=first\n[network]\nwifi=base0\n", -1, NULL);
 g_file_set_contents(second, "[device]\nname=second\n", -1, NULL);
 g_file_set_contents(dt, compatible, sizeof(compatible)-1, NULL);
 g_file_set_contents(override, "[network]\nwifi=overlay0\n[keys]\nside=INVALID\n", -1, NULL);
 bDevice *d = load_device(NULL, dt, override, dirs);
 g_autofree char *name = g_key_file_get_string(d->values, "device", "name", NULL);
 g_autofree char *wifi = g_key_file_get_string(d->values, "network", "wifi", NULL);
 g_assert_cmpstr(name, ==, "first");
 g_assert_cmpstr(wifi, ==, "overlay0");
 g_assert_cmpuint(d->keys[B_DEVICE_SIDE]->len, ==, 0);
 g_assert_cmpuint(d->keys[B_DEVICE_1]->len, ==, 2);
 for (guint i = 0; i < B_DEVICE_ROLE_COUNT; i++) g_array_unref(d->keys[i]);
 g_key_file_unref(d->values); g_free(d);
 g_unlink(first); g_unlink(second); g_unlink(dt); g_unlink(override);
 g_rmdir(devices);
 g_autofree char *parent = g_build_filename(dir, "bananui", NULL);
 g_rmdir(parent); g_rmdir(dir);
}
int main(int argc, char **argv)
{
 g_test_init(&argc, &argv, NULL);
 g_test_add_func("/device/explicit-profile", profile);
 g_test_add_func("/device/matching-overlay", matching);
 return g_test_run();
}
