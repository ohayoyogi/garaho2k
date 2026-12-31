# SPDX-License-Identifier: MIT
import binascii
from pathlib import Path
import struct
import tempfile
import unittest

import make_sound_corpus
from swfgen.avm1 import disassemble
from tools.swfdump import parse, parse_sprite


class SoundCorpusTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as directory:
            make_sound_corpus.main(directory)
            cls.movies = {
                path.stem: parse(path.read_bytes())
                for path in Path(directory).glob('snd_*.swf')
            }

    def test_event_sound_and_digit_conditions(self):
        version, _, fps, frames, tags = self.movies['snd_event']
        self.assertEqual((version, fps, frames), (4, 15, 1))
        self.assertEqual([data for code, data in tags if code == 15], [b'\x01\x00\0'])
        sound = dict(tags)[14]
        self.assertEqual(struct.unpack_from('<HBI', sound), (1, 0x36, 5512))
        self.assertEqual(len(sound[7:]), 5512 * 2)
        child = parse_sprite(dict(tags)[39])
        self.assertEqual([code for code, _ in child], [12, 1, 15, 1, 0])
        self.assertEqual(dict(child)[15], b'\x01\x00\0')

        button = dict(tags)[34]
        offset = 3 + struct.unpack_from('<H', button, 3)[0]
        keys = []
        target = b'effect\0'.hex()
        while offset < len(button):
            size, condition = struct.unpack_from('<HH', button, offset)
            keys.append(condition >> 9)
            self.assertEqual(condition & 0x1ff, 0)
            end = offset + size if size else len(button)
            listing = disassemble(button[offset + 4:end])
            self.assertEqual([line.split(': ', 1)[1] for line in listing],
                             [f'set_target {target}', 'goto_frame 0000',
                              'goto_frame 0100', 'end'])
            offset = end
        self.assertEqual(keys, list(map(ord, '0123456789')))

    def test_pcm_stream_blocks(self):
        version, _, fps, frames, tags = self.movies['snd_stream']
        self.assertEqual((version, fps, frames), (4, 15, 46))
        self.assertEqual(struct.unpack('<BBH', dict(tags)[18]), (0x06, 0x36, 735))
        self.assertEqual([code for code, _ in tags[2:-3]], [19, 1] * 45)
        blocks = [data for code, data in tags if code == 19]
        self.assertTrue(all(len(block) == 1470 for block in blocks))
        self.assertEqual(b''.join(blocks), make_sound_corpus.pcm(880, 0, 33075))

    def test_sound_object(self):
        version, _, _, _, tags = self.movies['snd_object']
        self.assertEqual(version, 6)
        self.assertEqual(dict(tags)[56], b'\x01\x00\x01\x00tone\0')
        listing = '\n'.join(disassemble(dict(tags)[12]))
        for instruction in ("push 'probe', 0, 'Sound'", 'new_object',
                            "push 'attachSound'", "push 50, 1, 'probe'",
                            "push 'setVolume'", "push 'start'"):
            self.assertIn(instruction, listing)
        self.assertEqual(listing.count('call_method'), 3)

    def test_device_sound_payloads(self):
        _, _, _, frames, tags = self.movies['snd_device']
        self.assertEqual(frames, 31)
        midi, smaf = [data for code, data in tags if code == 14]
        self.assertEqual(struct.unpack_from('<HBI', midi), (1, 0xf2, 0))
        self.assertEqual(struct.unpack_from('<HBI', smaf), (2, 0xf2, 0))
        self.assertEqual(struct.unpack_from('>4sIHHH4sI', midi, 7),
                         (b'MThd', 6, 0, 1, 96, b'MTrk', len(midi) - 29))
        self.assertTrue(midi.endswith(b'\xff\x2f\0'))
        self.assertEqual(struct.unpack_from('>4sI', smaf, 7), (b'MMMD', len(smaf) - 15))
        self.assertIn(b'Mtsq', smaf)
        self.assertEqual(struct.unpack('>H', smaf[-2:])[0],
                         binascii.crc_hqx(smaf[7:-2], 0xffff) ^ 0xffff)
        self.assertEqual([data for code, data in tags if code == 15],
                         [b'\x01\x00\0', b'\x02\x00\0'])
