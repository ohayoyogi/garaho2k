/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <fcntl.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include "record_session.h"
#include "sysd_client.h"

static gboolean privileged, wanted, acknowledged, visible;
static const char *title, *message;
static RecordState mark;
static guint notices;

static int fake_open(const char *path, int flags)
{
	g_assert_true(g_str_has_prefix(path, "/sys/power/wake_"));
	return open(path + strlen("/sys/power/"), flags | O_CREAT | O_TRUNC, 0600);
}

#define open fake_open
#define geteuid() (!privileged)
#undef BSH_LIBEXECDIR
#define BSH_LIBEXECDIR FAKE_DIR
#include "../src/record_session.c"

void bsh_sysd_hold(BshSysdLock lock, gboolean hold)
{
	g_assert_cmpint(lock, ==, BSH_SYSD_RECORD);
	wanted = hold;
}

gboolean bsh_sysd_held(BshSysdLock lock)
{
	return wanted && acknowledged;
}

void record_mark(RecordState next)
{
	mark = next;
}

void record_message(const char *summary, const char *text, gboolean popup)
{
	title = summary;
	message = text;
	visible = popup;
	notices++;
}

static void wait_for(RecordState next)
{
	while (state != next) g_main_context_iteration(NULL, TRUE);
}

static void check_file(const char *file, const char *value)
{
	g_autofree char *contents = NULL;
	g_assert_true(g_file_get_contents(file, &contents, NULL, NULL));
	g_assert_cmpstr(contents, ==, value);
}

int main(void)
{
	g_autofree char *dir = g_dir_make_tmp("record-test-XXXXXX", NULL);
	g_assert_cmpint(chdir(dir), ==, 0);
	g_setenv("XDG_DATA_HOME", dir, TRUE);
	privileged = TRUE;
	bsh_screen_record_toggle();
	g_assert_true(bsh_screen_record_keep_lit());
	check_file("wake_lock", "bananui-record 15000000000");
	wait_for(RECORDING);
	g_assert_cmpint(mark, ==, RECORDING);
	g_assert_true(check_lock(NULL));
	bsh_screen_record_toggle();
	g_assert_cmpint(mark, ==, SAVING);
	g_assert_cmpuint(renew, ==, 0);
	g_assert_true(bsh_screen_record_active());
	g_assert_false(bsh_screen_record_keep_lit());
	bsh_screen_record_toggle();
	g_assert_cmpstr(message, ==, "保存中です");
	wait_for(IDLE);
	g_assert_cmpstr(title, ==, "録画を停止");
	g_assert_cmpstr(message, ==, "録画を保存しました");
	check_file("wake_unlock", "bananui-record");

	privileged = FALSE;
	bsh_screen_record_lid_unavailable();
	bsh_screen_record_toggle();
	g_assert_false(wanted);
	g_assert_cmpstr(message, ==, "開閉を確認できません");
	bsh_screen_record_lid(FALSE);
	bsh_screen_record_toggle();
	g_assert_true(wanted);
	g_assert_cmpint(child, ==, 0);
	bsh_screen_record_lid(TRUE);
	g_assert_false(wanted);
	bsh_screen_record_toggle();
	g_assert_false(bsh_screen_record_active());
	bsh_screen_record_lid(FALSE);
	acknowledged = TRUE;
	bsh_screen_record_toggle();
	wait_for(RECORDING);
	bsh_screen_record_lid(TRUE);
	g_assert_true(wanted);
	wait_for(IDLE);
	g_assert_false(wanted);
	g_assert_false(visible);
	g_assert_cmpstr(title, ==, "閉じたため停止");
	bsh_screen_record_lid(FALSE);

	g_setenv("SCENARIO", "space", TRUE);
	bsh_screen_record_toggle();
	wait_for(SAVING);
	wait_for(IDLE);
	g_assert_cmpstr(title, ==, "空き不足で停止");
	g_assert_cmpstr(message, ==, "映像のみ保存しました");
	g_setenv("SCENARIO", "full", TRUE);
	bsh_screen_record_toggle();
	wait_for(IDLE);
	g_assert_cmpstr(message, ==, "空き容量が足りません");
	g_setenv("SCENARIO", "crash", TRUE);
	bsh_screen_record_toggle();
	wait_for(IDLE);
	g_assert_cmpstr(message, ==, "録画できませんでした");
	g_setenv("SCENARIO", "killed", TRUE);
	bsh_screen_record_toggle();
	wait_for(IDLE);
	g_assert_cmpstr(message, ==, "保存を保留しました");

	g_setenv("SCENARIO", "eof", TRUE);
	bsh_screen_record_toggle();
	wait_for(RECORDING);
	saving("録画を停止");
	g_assert_cmpuint(deadline, >, 0);
	g_clear_handle_id(&deadline, g_source_remove);
	expire(NULL);
	g_assert_false(wanted);
	g_assert_false(bsh_screen_record_active());
	wait_for(IDLE);
	g_assert_cmpstr(message, ==, "時間切れで保存を保留");

	g_idle_add(bsh_screen_record_recover, NULL);
	wait_for(RECOVERING);
	bsh_screen_record_toggle();
	g_assert_cmpstr(message, ==, "復旧中です");
	notices = 0;
	wait_for(IDLE);
	g_assert_cmpuint(notices, ==, 2);
	g_assert_cmpstr(message, ==, "保存を保留しました");
	g_assert_false(wanted);
	g_unlink("wake_lock");
	g_unlink("wake_unlock");
	g_rmdir("bananui-utils/files/Videos");
	g_rmdir("bananui-utils/files");
	g_rmdir("bananui-utils");
	g_assert_cmpint(chdir("/"), ==, 0);
	g_rmdir(dir);
	return 0;
}
