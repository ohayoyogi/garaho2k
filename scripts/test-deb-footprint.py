#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The rules of check-deb-footprint.py on small packages made here (make check runs it)."""
import contextlib
import importlib.util
import io
from pathlib import Path
import subprocess
import tempfile
import unittest

spec = importlib.util.spec_from_file_location(
    'footprint', Path(__file__).with_name('check-deb-footprint.py'))
footprint = importlib.util.module_from_spec(spec)
spec.loader.exec_module(footprint)


class Rules(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def deb(self, files, scripts=()):
        root = Path(self.tmp.name) / 'root'
        (root / 'DEBIAN').mkdir(parents=True)
        (root / 'DEBIAN/control').write_text(
            'Package: demo\nVersion: 1\nArchitecture: all\nMaintainer: x <x@localhost>\n'
            'Description: x\n')
        for name in scripts:
            (root / 'DEBIAN' / name).write_text('#!/bin/sh\n')
            (root / 'DEBIAN' / name).chmod(0o755)
        for path, (text, mode) in files.items():
            file = root / path.lstrip('/')
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(text)
            file.chmod(mode)
        deb = Path(self.tmp.name) / 'demo.deb'
        subprocess.run(['dpkg-deb', '--root-owner-group', '--build', root, deb],
                       check=True, stdout=subprocess.DEVNULL)
        return deb

    def own(self, *args):
        with contextlib.redirect_stdout(io.StringIO()):
            return [path for _, path in footprint.own_problems(self.deb(*args), 'demo')]

    def test_own_files(self):
        fine = {'/usr/lib/demo/bin/x': ('', 0o755), '/usr/bin/x': ('', 0o755),
                '/usr/share/doc/demo/copyright': ('', 0o644)}
        self.assertEqual(self.own(fine), [])

    def test_own_outside(self):
        path = '/usr/share/wayland-sessions/x.desktop'
        self.assertEqual(self.own({path: ('', 0o644)}), [path])

    def test_own_script(self):
        self.assertEqual(self.own({}, ['postinst']), ['postinst'])

    def test_dependencies(self):
        bad = ['/usr/share/wayland-sessions/x.desktop', '/usr/share/xsessions/x.desktop',
               '/etc/xdg/autostart/x.desktop', '/usr/lib/systemd/user/x.service',
               '/lib/systemd/system/x.service', '/usr/share/dbus-1/services/x.service',
               '/usr/lib/udev/rules.d/1.rules', '/etc/x.conf', '/etc/cron.d/x',
               '/usr/share/polkit-1/actions/x.policy',
               '/usr/share/glib-2.0/schemas/1.gschema.override']
        files = {path: ('', 0o644) for path in bad}
        files['/usr/share/applications/shown.desktop'] = ('[Desktop Entry]\nName=x\n', 0o644)
        files['/usr/bin/su'] = ('', 0o4755)
        fine = {'/usr/share/applications/hidden.desktop':
                ('[Desktop Entry]\nNoDisplay=true\n', 0o644),
                '/usr/lib/x86_64-linux-gnu/libx.so.1': ('', 0o644), '/usr/bin/x': ('', 0o755),
                '/usr/share/glib-2.0/schemas/x.gschema.xml': ('', 0o644)}
        found = [path for _, path in footprint.reaches(self.deb({**files, **fine}))]
        self.assertEqual(sorted(found), sorted(files))

    def test_allowances_have_reasons(self):
        self.assertTrue(all(reason for _, _, reason in footprint.allowances()))


if __name__ == '__main__':
    unittest.main()
