#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The checks of scripts/first-install.py that need no phone."""
import hashlib
import importlib.util
import tarfile
import tempfile
import unittest
from io import BytesIO
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve()
spec = importlib.util.spec_from_file_location("fi", HERE.parents[2] / "scripts/first-install.py")
fi = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fi)


class FirstInstall(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.d = Path(t.name)

    def test_only_the_boot_log_may_differ(self):
        ok = "9    boot 151552 32768 00000000  OK"
        self.assertEqual(fi.judge_verify([ok, "38   bootwork 1 1 0  NG(dev=1)"]), [])
        self.assertEqual(fi.judge_verify([ok, "14   system 1 1 0  NG(dev=1)"]), ["system"])
        self.assertEqual(fi.judge_verify(["14   system 1 1 0  GPT-MISMATCH"]), ["system"])
        self.assertEqual(fi.judge_verify(["14   system 1 1 0  -"]), ["system"])

    def test_model(self):
        (self.d / "parts").mkdir()
        for at in (100, (1 << 22) - 20, (1 << 22) - 2, 1 << 22):
            body = bytearray(5 << 20)
            text = b"\nro.product.model=KYF31\n"
            body[at:at + len(text)] = text
            (self.d / "parts/system.img").write_bytes(body)
            self.assertEqual(fi.model_of(self.d), "kyf31", at)
        (self.d / "parts/system.img").write_bytes(b"none")
        self.assertIsNone(fi.model_of(self.d))

    def test_backup_has_to_be_checked_and_this_model(self):
        (self.d / "parts").mkdir()
        boot = self.d / "parts/boot.img"
        boot.write_bytes(b"ANDROID!stock")
        with self.assertRaises(SystemExit):
            fi.check_backup(self.d, "kyf31")
        (self.d / "OK").write_text(f"kyf31 {hashlib.sha256(boot.read_bytes()).hexdigest()}\n")
        fi.check_backup(self.d, "kyf31")
        with self.assertRaises(SystemExit):
            fi.check_backup(self.d, "kyf39")
        (self.d / "OK").write_text((self.d / "OK").read_text().strip() + " installed\n")
        with self.assertRaises(SystemExit):
            fi.check_backup(self.d, "kyf31")
        (self.d / "OK").write_text(f"kyf31 {hashlib.sha256(boot.read_bytes()).hexdigest()}\n")
        boot.write_bytes(b"ANDROID!other")
        with self.assertRaises(SystemExit):
            fi.check_backup(self.d, "kyf31")

    def test_lk2nd_model(self):
        f = self.d / "lk2nd.img"
        k31, k39 = b"ANDROID!lk2nd kyocera,kyf31\0", b"ANDROID!lk2nd kyocera,kyf31\0kyocera,kyf39\0"
        for data, device, good in ((k31, "kyf31", True), (k39, "kyf39", True), (k39, "kyf31", False),
                                   (k31, "kyf39", False), (k31[8:], "kyf31", False),
                                   (b"ANDROID!stock", "kyf31", False)):
            f.write_bytes(data)
            if good:
                fi.check_lk2nd(f, device)
            else:
                self.assertRaises(SystemExit, fi.check_lk2nd, f, device)

    def test_only_the_model_name_confirms(self):
        for answer, good in ((b"KYF31\n", True), (b"y\n", False), (b"\n", False), (b"", False), (b"KYF39\n", False)):
            tty = mock.MagicMock()
            tty.__enter__.return_value.readline.return_value = answer
            with mock.patch("builtins.open", return_value=tty), mock.patch("builtins.print"):
                if good:
                    fi.confirm("kyf31", [])
                else:
                    self.assertRaises(SystemExit, fi.confirm, "kyf31", [])
        with mock.patch("builtins.open", side_effect=OSError), mock.patch("builtins.print"):
            self.assertRaises(SystemExit, fi.confirm, "kyf31", [])

    def test_a_refusal_writes_nothing(self):
        calls = []
        with mock.patch.multiple(fi, check_backup=mock.DEFAULT, check_lk2nd=mock.DEFAULT, wait_kedl=mock.DEFAULT,
                                 kedl=lambda *a: calls.append(a), confirm=mock.Mock(side_effect=SystemExit)):
            for step in (fi.write_boot, fi.restore_boot):
                self.assertRaises(SystemExit, step, mock.Mock(dir=str(self.d), lk2nd="x", device="kyf31"))
        self.assertEqual(calls, [])

    def test_archive(self):
        p = self.d / "r.tar"
        with tarfile.open(p, "w") as t:
            for name, data in (("./etc/passwd", b"root:x:0:0\nphone:x:1100:1100\n"), ("./big", b"x" * 5000)):
                m = tarfile.TarInfo(name)
                m.size = len(data)
                t.addfile(m, BytesIO(data))
        missing, private, kib, inodes = fi.archive_needs(p)
        self.assertEqual((missing, private, kib, inodes), (fi.NEEDED, [], 12, 2))

    def test_private_files(self):
        for name, bad in (("etc/dropbear", False), ("etc/dropbear/key", True), ("root/.ssh", False),
                          ("root/.ssh/authorized_keys", True), ("home", False), ("home/phone", False),
                          ("home/phone/x", False), ("home/phoney", True), ("home/someone", True),
                          ("root/.config/bananui", True), ("root/.config", False)):
            self.assertEqual(bool(fi.PRIVATE.match(name)), bad, name)


if __name__ == "__main__":
    unittest.main()
