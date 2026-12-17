#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the recorder's own MP4 layout without Wayland or audio hardware."""
import fcntl
import os
from pathlib import Path
import runpy
import shutil
import subprocess as sp
import tempfile
import unittest

helper = Path(__file__).resolve().parents[1] / 'data/bananui-screen-record'
fragments = runpy.run_path(str(helper))['fragments']


class Recovery(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.part = self.root / 'rec-test.part'
        self.part.mkdir()
        self.video = self.part / 'video.mp4'
        self.output = self.root / 'rec-test.mp4'

    def recover(self, success, expected):
        result = sp.run([helper, '--recover', self.root], capture_output=True, text=True)
        self.assertEqual(result.returncode == 0, success, result.stderr)
        self.assertEqual(result.stdout.strip(), expected)

    def test_boundary(self):
        def box(tag):
            return bytes([0, 0, 0, 8]) + tag

        head = box(b'ftyp') + box(b'moov')
        pair = box(b'moof') + box(b'mdat')
        for tail in (b'', pair[:7], pair[:8], pair[:15], box(b'mdat'), bytes(8)):
            self.video.write_bytes(head + pair + tail)
            self.assertEqual(fragments(self.video), (32, not tail))
        self.video.write_bytes(head)
        self.recover(False, f'kept {self.part} broken')
        self.assertEqual(self.video.read_bytes(), head)

    def test_busy_and_collision(self):
        legacy = self.root / 'rec-old.audio.wav'
        legacy.touch()
        self.video.write_bytes(b'original')
        (self.root / 'rec-link.part').symlink_to(self.part)
        fd = os.open(self.part, os.O_DIRECTORY)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX)
            self.recover(True, '')
        finally:
            os.close(fd)
        self.output.write_bytes(b'previous')
        self.recover(False, f'kept {self.part} exists')
        self.assertEqual(self.video.read_bytes(), b'original')
        self.assertEqual(self.output.read_bytes(), b'previous')
        self.assertTrue(legacy.exists())

    @unittest.skipUnless(shutil.which('ffmpeg') and shutil.which('ffprobe'), 'needs FFmpeg')
    def test_truncated(self):
        sp.run(['ffmpeg', '-nostdin', '-v', 'error', '-f', 'lavfi', '-i',
                'testsrc=size=96x64:rate=10', '-t', '3', '-threads', '1',
                '-c:v', 'libx264', '-preset', 'ultrafast', '-g', '10',
                '-movflags', '+frag_keyframe+empty_moov+default_base_moof', self.video],
               check=True)
        end, clean = fragments(self.video)
        self.assertTrue(clean)
        original = self.video.read_bytes()
        (self.part / 'info').write_bytes(b'{')
        self.video.write_bytes(original[:end - 1])
        prefix, clean = fragments(self.video)
        self.assertFalse(clean)
        self.recover(True, f'video-only {self.output}')
        self.assertEqual(self.output.read_bytes(), original[:prefix])
        self.assertFalse(self.part.exists())
        self.recover(True, '')


if __name__ == '__main__':
    unittest.main()
