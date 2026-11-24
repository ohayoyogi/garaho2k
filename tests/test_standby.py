import os, struct, tempfile, unittest
import hoshino, make_standby
from tools.swfdump import parse, parse_sprite
from swfgen import draw
from swfgen.avm1 import disassemble

class StandbyTest(unittest.TestCase):
    def test_movies(self):
        with tempfile.TemporaryDirectory() as d:
            make_standby.main(d)
            self.assertEqual(sorted(os.listdir(d)), sorted(n + '.swf' for n in make_standby.WORKS))
            for name in os.listdir(d):
                if name == 'hoshino.swf': continue
                with open(os.path.join(d, name), 'rb') as f: data = f.read()
                version, length, fps, frames, tags = parse(data)
                self.assertEqual((version, length, frames), (4, len(data), 2))
                # Flash Lite 1.1 standby: small and slow.
                self.assertLess(len(data), 16384)
                self.assertLessEqual(fps, 4)

    def test_hoshino(self):
        # Live2D-style girl: Flash 4 at 24 fps, one root frame, all motion in sprite
        # timelines; no masks (clip depth) or scripts, which would cost full redraws.
        data = make_standby.hoshino()
        version, length, fps, frames, tags = parse(data)
        self.assertEqual((version, length, fps, frames), (4, len(data), 24, 1))
        self.assertLess(len(data), 96 * 1024)
        sprites = {}
        def walk(tags):
            for code, payload in tags:
                self.assertNotIn(code, (12, 7, 34))  # DoAction, buttons
                if code == 26: self.assertFalse(payload[0] & 0x40, 'clip depth')
                if code == 39:
                    sid, n = struct.unpack_from('<HH', payload)
                    children = parse_sprite(payload); sprites[sid] = (n, children); walk(children)
        walk(tags)
        lengths = sorted(n for n, _ in sprites.values())
        for n in (hoshino.SWAY, hoshino.BREATH, hoshino.BLINK): self.assertIn(n, lengths)
        # The blink sprite swaps eyelid shapes in and out.
        blink = [c for n, c in sprites.values() if n == hoshino.BLINK]
        self.assertEqual(len(blink), 1)
        self.assertGreaterEqual(sum(code == 28 for code, _ in blink[0]), 6)
        # Moving parts skip frames where nothing moved by a device pixel.
        for n, children in sprites.values():
            if n in (hoshino.SWAY, hoshino.BREATH):
                moves = sum(code == 26 and payload[0] & 1 for code, payload in children)
                self.assertLess(moves, n * 0.7)

    def test_hoshino_motion(self):
        # Hair trails the head: its angle relative to the head is not in phase with it.
        f = range(hoshino.SWAY)
        head = [hoshino.head_angle(x) for x in f]
        hair = [hoshino.follow(x, 10, 2.0) for x in f]
        corr = sum(a * b for a, b in zip(head, hair))
        self.assertLess(abs(corr) / (sum(a * a for a in head) * sum(b * b for b in hair)) ** 0.5, 0.5)
        # The breathing phase stays in 0..1 (the torso scales by 1.4% at most).
        self.assertLessEqual(max(hoshino.breath(x) for x in range(hoshino.BREATH)), 1)
        self.assertGreaterEqual(min(hoshino.breath(x) for x in range(hoshino.BREATH)), 0)

    def test_smooth_paths(self):
        start, segs = hoshino.smooth([(0, 0, True), (10, 0), (10, 10), (0, 10)])
        self.assertEqual(start, (0, 0))
        self.assertEqual(segs[-1][-2:], (0, 0))
        self.assertTrue(any(s[0] == 'Q' for s in segs))
        start, segs = hoshino.strand([(0, 0), (0, 10), (0, 20)], [4, 3, 0])
        self.assertIn((0, 20), [s[-2:] for s in segs])

    def test_update_script_turns_hands(self):
        tag = make_standby.update_script()
        text = '\n'.join(str(x) for x in disassemble(tag[6:] if tag[0] & 0x3f == 0x3f else tag[2:]))
        for target in ('hh', 'mh', 'sh', 'batt', 'sig1', 'sig4'):
            self.assertIn(target, text)
        self.assertIn('set_property', text)
        self.assertIn('GetSignalLevel', text)

    def test_shape_paths(self):
        # Circle, polygon and box make a DefineShape3 whose bounds hold the path.
        t = draw.shape(5, [draw.solid((1, 2, 3, 255))], [(1, (0, 0, 0, 255))],
                       [(1, 1, draw.circle(50, 60, 20)), (1, 0, draw.box(0, 0, 10, 10))])
        self.assertEqual((t[0] | t[1] << 8) >> 6, 32)

if __name__ == '__main__':
    unittest.main()
