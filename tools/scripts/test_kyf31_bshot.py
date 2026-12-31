#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline command construction and fallback tests; never contact the phone."""
import subprocess
import unittest
import kyf31_bshot as bshot


class CaptureTests(unittest.TestCase):
    def run_capture(self, status):
        calls = []
        def fake_run(args, **kwargs):
            calls.append(args)
            return subprocess.CompletedProcess(args, 0, 'KYF31_BSHOT_STATUS=' + status + '\n')
        bshot.capture('a space.png', fake_run)
        return calls

    def test_wayland(self):
        calls = self.run_capture('0')
        self.assertIn('XDG_RUNTIME_DIR=/run/bananui', calls[0][-1])
        self.assertIn('[ -S "$socket" ]', calls[0][-1])
        self.assertEqual(calls[1][-3], '--pull')
        self.assertTrue(calls[1][-2].startswith('/data/local/trixie/tmp/kyf31-bshot-'))
        self.assertEqual(calls[1][-1], 'a space.png')
        self.assertTrue(calls[2][-1].startswith('rm -f /data/local/trixie/tmp/'))

    def test_fallback_only_without_session(self):
        calls = self.run_capture('42')
        self.assertTrue(calls[1][1].endswith('/kyf31_mlshot.py'))

    def test_failure_does_not_fallback(self):
        with self.assertRaisesRegex(RuntimeError, 'Wayland capture failed'):
            self.run_capture('1')

    def test_cleanup_preserves_capture_and_pull_errors(self):
        for status in ('0', '1'):
            def fake_run(args, **kwargs):
                if '--pull' in args:
                    raise ValueError('original pull error')
                if args[-1].startswith('rm -f '):
                    raise OSError('cleanup error')
                return subprocess.CompletedProcess(args, 0, 'KYF31_BSHOT_STATUS=' + status)
            expected = ValueError if status == '0' else RuntimeError
            with self.assertRaises(expected) as caught:
                bshot.capture('unused.png', fake_run)
            self.assertIn('cleanup error', caught.exception.__notes__[0])

    def test_cleanup_failure_after_success_is_reported(self):
        def fake_run(args, **kwargs):
            if args[-1].startswith('rm -f '):
                raise OSError('cleanup error')
            return subprocess.CompletedProcess(args, 0, 'KYF31_BSHOT_STATUS=0')
        with self.assertRaisesRegex(OSError, 'cleanup error'):
            bshot.capture('unused.png', fake_run)

    def test_quote(self):
        self.assertIn("'/tmp/a'\"'\"'b.png'", bshot.capture_command("/tmp/a'b.png"))

    def test_missing_status(self):
        with self.assertRaisesRegex(RuntimeError, 'missing remote'):
            bshot.capture('unused.png', lambda *a, **k: subprocess.CompletedProcess([], 0, ''))


if __name__ == '__main__':
    unittest.main()
