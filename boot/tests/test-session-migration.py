#!/usr/bin/env python3
import argparse
import contextlib
import importlib.machinery
import importlib.util
import io
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

SOURCE = Path(__file__).resolve().parents[2] / "devices/kyocera-kyf31/session/bananui-session-user"
LOADER = importlib.machinery.SourceFileLoader("migration", str(SOURCE))
SPEC = importlib.util.spec_from_loader(LOADER.name, LOADER)
MIGRATION = importlib.util.module_from_spec(SPEC)
LOADER.exec_module(MIGRATION)


def write(root, path, content):
    file = root / path.lstrip("/")
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text(content)
    return file


def fixture(root):
    for path in ("root", "home/bananui", "tmp", "var/lib/bananui"):
        (root / path).mkdir(parents=True)
    write(root, MIGRATION.SHELL, "[session]\nseat=noop\n[display]\nscale=2\n")
    write(root, "/root/.config/bananui/home.ini", "[home]\nwallpaper=/root/Pictures/old.jpg\n")
    write(root, "/root" + MIGRATION.RUNTIME,
          "[runtime]\ndata-dir=/tmp/mmdata\ncache-dir=/tmp/mmcache\n")
    write(root, "/root/.cache/flashlite-player/quality", "/root/Downloads/movie.swf high\n")
    write(root, "/root/.local/share/bananui-utils/files/note", "keep")
    write(root, "/root/.config/keypad-browser/cookies", "keep")
    write(root, "/root/Pictures/old.jpg", "image")
    write(root, "/tmp/mmdata/suite", "saved")
    write(root, "/tmp/mmcache/cache", "cache")
    write(root, "/root/.ssh/keys", "untouched")
    write(root, "/root/.bashrc", "untouched")
    write(root, "/var/lib/bananui/messages", "same path")


class Interrupted(Exception):
    pass


class MigrationTest(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory()
        self.addCleanup(self.scratch.cleanup)
        self.root = Path(self.scratch.name)
        fixture(self.root)

    def run_migration(self, action, root=None):
        out, err = io.StringIO(), io.StringIO()
        tree = MIGRATION.Tree(str(root or self.root), fake=True)
        try:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                MIGRATION.run(tree, argparse.Namespace(action=action))
        finally:
            os.close(tree.fd)
        return out.getvalue(), err.getvalue()

    def assert_user(self, root):
        self.assertIn("user=bananui\n", (root / MIGRATION.SHELL[1:]).read_text())
        self.assertTrue((root / "home/bananui/Pictures/old.jpg").is_file())
        self.assertFalse((root / "root/Pictures").exists())
        self.assertEqual((root / ("home/bananui" + MIGRATION.DATA + "/suite")).read_text(), "saved")
        self.assertIn("data-dir=/home/bananui" + MIGRATION.DATA,
                      (root / ("home/bananui" + MIGRATION.RUNTIME)).read_text())
        self.assertIn("wallpaper=/home/bananui/Pictures/old.jpg",
                      (root / "home/bananui/.config/bananui/home.ini").read_text())
        self.assertIn("/home/bananui/Downloads/",
                      (root / "home/bananui/.cache/flashlite-player/quality").read_text())
        self.assertTrue((root / "root/.ssh/keys").is_file())
        self.assertTrue((root / "root/.bashrc").is_file())

    def assert_root(self, root):
        self.assertIn("user=root\n", (root / MIGRATION.SHELL[1:]).read_text())
        self.assertNotIn("user=bananui", (root / MIGRATION.SHELL[1:]).read_text())
        self.assertIn("seat=noop\n", (root / MIGRATION.SHELL[1:]).read_text())
        self.assertTrue((root / "root/Pictures/old.jpg").is_file())
        self.assertFalse((root / "home/bananui/Pictures").exists())
        self.assertEqual((root / "tmp/mmdata/suite").read_text(), "saved")
        self.assertIn("data-dir=/tmp/mmdata", (root / ("root" + MIGRATION.RUNTIME)).read_text())
        self.assertIn("wallpaper=/root/Pictures/old.jpg",
                      (root / "root/.config/bananui/home.ini").read_text())
        self.assertTrue((root / "root/.config/keypad-browser/cookies").is_file())

    def test_round_trip_and_new_files(self):
        src = self.root / "root/Pictures/old.jpg"
        original = src.stat().st_ino
        status, _ = self.run_migration("status")
        self.assertIn("5 bytes  /root/Pictures -> /home/bananui/Pictures", status)
        self.assertFalse((self.root / MIGRATION.JOURNAL[1:]).exists())
        (self.root / "home/bananui/Pictures").mkdir()
        self.run_migration("bananui")
        self.assert_user(self.root)
        self.assertEqual((self.root / "home/bananui/Pictures/old.jpg").stat().st_ino, original)
        write(self.root, "/home/bananui/Pictures/new.jpg", "new")
        write(self.root, "/home/bananui/Downloads/download", "new")
        write(self.root, "/home/bananui/.ssh/keys", "stay")
        self.run_migration("root")
        self.assert_root(self.root)
        self.assertEqual(src.stat().st_ino, original)
        self.assertTrue((self.root / "root/Pictures/new.jpg").exists())
        self.assertTrue((self.root / "root/Downloads/download").exists())
        self.assertEqual((self.root / "home/bananui/.ssh/keys").read_text(), "stay")
        self.assertEqual((self.root / MIGRATION.JOURNAL[1:]).stat().st_mode & 0o777, 0o700)

    def test_conflicts_leave_data_untouched(self):
        for path in ("Pictures", ".config/bananui"):
            write(self.root, f"/home/bananui/{path}/existing", "keep")
        with self.assertRaisesRegex(MIGRATION.Refused, r"(?s)config/bananui.*Pictures"):
            self.run_migration("bananui")
        self.assertTrue((self.root / "root/Pictures/old.jpg").exists())
        self.assertTrue((self.root / "tmp/mmdata/suite").exists())
        self.assertFalse((self.root / MIGRATION.JOURNAL[1:]).exists())

    def test_two_j2me_stores_conflict(self):
        newer = write(self.root, "/root" + MIGRATION.DATA + "/suite", "also saved")
        with self.assertRaisesRegex(MIGRATION.Refused, r"/j2me: destination exists"):
            self.run_migration("bananui")
        self.assertEqual(newer.read_text(), "also saved")
        self.assertTrue((self.root / "tmp/mmdata/suite").exists())

    def test_explicit_source_and_absent_cache(self):
        (self.root / "tmp/mmdata/suite").unlink()
        (self.root / "tmp/mmdata").rmdir()
        (self.root / "tmp/mmcache/cache").unlink()
        (self.root / "tmp/mmcache").rmdir()
        write(self.root, "/root" + MIGRATION.RUNTIME,
              "[runtime]\ndata-dir=/root/.local/share/bananui-utils/custom\ncache-dir=/tmp/mmcache\n")
        origin = "/root/.local/share/bananui-utils/custom/suite"
        inode = write(self.root, origin, "saved").stat().st_ino
        self.run_migration("bananui")
        self.assert_user_data_for_configured_path()
        self.assertIn("cache-dir=/tmp/mmcache",
                      (self.root / ("home/bananui" + MIGRATION.RUNTIME)).read_text())
        write(self.root, "/tmp/mmcache/new", "new")
        self.run_migration("root")
        self.assertEqual((self.root / origin[1:]).stat().st_ino, inode)
        self.assertEqual((self.root / "tmp/mmcache/new").read_text(), "new")
        self.assertIn("data-dir=/root/.local/share/bananui-utils/custom",
                      (self.root / ("root" + MIGRATION.RUNTIME)).read_text())

    def test_configured_store_inside_downloads(self):
        (self.root / "tmp/mmdata/suite").unlink()
        (self.root / "tmp/mmdata").rmdir()
        (self.root / "tmp/mmcache/cache").unlink()
        (self.root / "tmp/mmcache").rmdir()
        origin = "/root/Downloads/custom"
        absent = "/root/Downloads/absent-cache"
        write(self.root, "/root" + MIGRATION.RUNTIME,
              f"[runtime]\ndata-dir={origin}\ncache-dir={absent}\n")
        source = write(self.root, origin + "/suite", "saved")
        inode = source.stat().st_ino
        self.run_migration("bananui")
        self.assert_user_data_for_configured_path()
        self.assertIn(f"cache-dir={absent}\n",
                      (self.root / ("home/bananui" + MIGRATION.RUNTIME)).read_text())
        self.assertFalse((self.root / "home/bananui/Downloads/custom").exists())
        self.run_migration("root")
        self.assertEqual(source.stat().st_ino, inode)
        self.assertIn(f"data-dir={origin}\n",
                      (self.root / ("root" + MIGRATION.RUNTIME)).read_text())

    def test_mount_points_leave_data_untouched(self):
        write(self.root, "/root/Videos/clips today/video", "keep")
        write(self.root, "/proc/self/mountinfo",
              "1 0 1:1 / / rw - ext4 /dev/test rw\n"
              "2 1 1:1 /bind /root/Pictures rw - ext4 /dev/test rw\n"
              "3 1 1:1 /bind /home/bananui/.cache rw - ext4 /dev/test rw\n"
              "4 1 1:1 /bind /root/Videos/clips\\040today rw - ext4 /dev/test rw\n"
              "5 1 1:1 /bind /root/.config/bananui-utils rw - ext4 /dev/test rw\n"
              "6 1 1:1 /bind /home/bananui/Videos rw - ext4 /dev/test rw\n")
        before = (self.root / MIGRATION.SHELL[1:]).read_bytes()
        with self.assertRaises(MIGRATION.Refused) as error:
            self.run_migration("bananui")
        for path in ("/root/Pictures", "/home/bananui/.cache", "/root/Videos/clips today",
                     "/root/.config/bananui-utils", "/home/bananui/Videos"):
            self.assertIn(f"mount point: {path}\n", str(error.exception) + "\n")
        self.assertEqual((self.root / MIGRATION.SHELL[1:]).read_bytes(), before)
        self.assertTrue((self.root / "root/.config/bananui/home.ini").is_file())
        self.assertTrue((self.root / "tmp/mmdata/suite").is_file())
        self.assertFalse((self.root / MIGRATION.JOURNAL[1:]).exists())
        self.assertEqual(list((self.root / "home/bananui").iterdir()), [])

    def assert_user_data_for_configured_path(self):
        self.assertEqual((self.root / ("home/bananui" + MIGRATION.DATA + "/suite")).read_text(),
                         "saved")
        self.assertIn("data-dir=/home/bananui" + MIGRATION.DATA,
                      (self.root / ("home/bananui" + MIGRATION.RUNTIME)).read_text())

    def test_symlink_parent_refused_and_targets_untouched(self):
        self.run_migration("bananui")
        hidden = self.root / "home/bananui/.config"
        hidden.rename(hidden.with_name("private"))
        hidden.symlink_to(self.root / "etc", target_is_directory=True)
        with self.assertRaises(OSError):
            self.run_migration("root")
        self.assertTrue((self.root / "home/bananui/Pictures/old.jpg").exists())
        self.assertTrue((self.root / "etc/bananui/shell.ini").is_file())

    def test_linked_configs_and_hard_links_skipped(self):
        target = write(self.root, "/etc/outside", "/home/bananui/SECRET")
        self.run_migration("bananui")
        home = self.root / "home/bananui/.config/bananui/home.ini"
        home.unlink()
        home.symlink_to(target)
        os.link(target, self.root / "home/bananui/Pictures/link")
        _, err = self.run_migration("root")
        self.assertIn("skipping linked or non-regular file /root/.config/bananui/home.ini", err)
        self.assertIn("skipping hard-linked file /root/Pictures/link", err)
        self.assertEqual(target.read_text(), "/home/bananui/SECRET")
        self.assertTrue((self.root / "root/.config/bananui/home.ini").is_symlink())

    def test_refuses_running_services(self):
        proc = self.root / "proc/42"
        proc.mkdir(parents=True)
        (proc / "cmdline").write_bytes(b"/usr/local/bin/bananui-calllogd\0")
        (proc / "comm").write_text("bananui-calllog\n")
        (proc / "status").write_text("Uid:\t1100\t1100\t1100\t1100\n")
        with self.assertRaisesRegex(MIGRATION.Refused, r"services first"):
            self.run_migration("bananui")

    def test_interrupt_after_every_write_both_directions(self):
        original = MIGRATION.Tree.replace
        for action, check in (("bananui", self.assert_user), ("root", self.assert_root)):
            for step in range(1, 64):
                with self.subTest(action=action, step=step), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    fixture(root)
                    if action == "root":
                        self.run_migration("bananui", root)
                    calls = 0

                    def stop_at(tree, path, *args):
                        nonlocal calls
                        original(tree, path, *args)
                        calls += 1
                        if calls == step:
                            raise Interrupted()

                    with patch.object(MIGRATION.Tree, "replace", stop_at):
                        try:
                            self.run_migration(action, root)
                        except Interrupted:
                            pass
                        else:
                            check(root)
                            break
                    self.run_migration(action, root)
                    check(root)
            else:
                self.fail("did not reach the last checkpoint")

    def test_interrupt_after_every_rename_before_journaling(self):
        original = MIGRATION.Tree.inspect
        for action, check in (("bananui", self.assert_user), ("root", self.assert_root)):
            for step in range(1, 64):
                with self.subTest(action=action, step=step), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    fixture(root)
                    if action == "root":
                        self.run_migration("bananui", root)
                    calls = 0

                    def stop_at(tree, path, info, owner=None):
                        nonlocal calls
                        if owner is not None:
                            calls += 1
                            if calls == step:
                                raise Interrupted()
                        return original(tree, path, info, owner)

                    with patch.object(MIGRATION.Tree, "inspect", stop_at):
                        try:
                            self.run_migration(action, root)
                        except Interrupted:
                            pass
                        else:
                            check(root)
                            break
                    self.run_migration(action, root)
                    check(root)
            else:
                self.fail("did not reach the last checkpoint")

    @unittest.skipUnless(os.environ.get("TEST_SESSION_MOUNTS"), "run under unshare -Urm")
    def test_different_filesystem(self):
        mount = self.root / "home/bananui"
        subprocess.run(["mount", "-n", "-t", "tmpfs", "tmpfs", str(mount)], check=True)
        self.addCleanup(subprocess.run, ["umount", "-n", str(mount)], check=True)
        with self.assertRaisesRegex(MIGRATION.Refused, r"different filesystems"):
            self.run_migration("bananui")
        self.assertTrue((self.root / "root/Pictures/old.jpg").exists())


if __name__ == "__main__":
    unittest.main()
