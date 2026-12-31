# SPDX-License-Identifier: MIT
import os, struct, tempfile, unittest
import math
import haguruma, hoshino, make_standby
from tools.swfdump import parse, parse_sprite
from swfgen import draw
from swfgen.avm1 import disassemble

class StandbyTest(unittest.TestCase):
    def test_movies(self):
        with tempfile.TemporaryDirectory() as d:
            make_standby.main(d)
            self.assertEqual(sorted(os.listdir(d)), sorted(n + '.swf' for n in make_standby.WORKS))
            for name in os.listdir(d):
                if name in ('hoshino.swf', 'haguruma.swf'): continue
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

    def test_haguruma(self):
        # Clockwork: Flash 4 at 24 fps, two root frames that each run the clock script; no
        # masks (clip depth), whose changes would force full redraws.
        data = make_standby.haguruma()
        version, length, fps, frames, tags = parse(data)
        self.assertEqual((version, length, fps, frames), (4, len(data), 24, 2))
        self.assertLess(len(data), 96 * 1024)
        scripts = []
        def walk(tags):
            for code, payload in tags:
                if code == 26: self.assertFalse(payload[0] & 0x40, 'clip depth')
                if code == 12: scripts.append('\n'.join(disassemble(payload)))
                if code == 39: walk(parse_sprite(payload))
        walk(tags)
        self.assertEqual(len(scripts), 2)
        text = scripts[0]
        for cmd in ('GetTimeHours', 'GetTimeMinutes', 'GetTimeSeconds', 'GetDateYear', 'GetBatteryLevel'):
            self.assertIn(cmd, text)
        names = ['hh', 'mh', 'sh', 'bal', 'fork', 'day', 'moon', 'pwr'] + ['g%d' % i for i in range(len(haguruma.ARBORS))]
        for name in names:
            self.assertIn("'%s'" % name, text)
        self.assertGreaterEqual(text.count('set_property'), len(names))
        # The steady (measurement) variant counts frames instead of reading the seconds.
        steady = make_standby.movie(24, 2, haguruma.haguruma(steady=True))
        self.assertEqual(parse(steady)[3], 2)

    def test_haguruma_train(self):
        # Meshing wheels: one module, centres at the sum of the pitch radii, speeds in
        # inverse ratio to the teeth and opposite directions, and teeth in the gaps.
        self.assertEqual(len(haguruma.MESHES), len(haguruma.ARBORS) - 1)
        for a, b, phi in haguruma.MESHES:
            A, B = a.arbor, b.arbor
            self.assertAlmostEqual(a.m, b.m)
            self.assertAlmostEqual(math.hypot(B.x - A.x, B.y - A.y), a.r + b.r, places=6)
            self.assertAlmostEqual(A.omega * a.N, -B.omega * b.N, places=9)
            pitch = math.pi * a.m
            for t in (0.0, 1.7, 59.99, 3600.25, 43210.5):
                ta, tb = A.omega * t + A.c, B.omega * t + B.c
                # Arc from the line of centres to the nearest tooth of A, and from the
                # opposite direction to the middle of a gap of B: they cancel modulo the
                # pitch, so a tooth of A sits in a gap of B.
                ea = math.radians(ta - phi) * a.r
                eb = math.radians(tb - (phi + 180) + 180 / b.N) * b.r
                err = (ea + eb + pitch / 2) % pitch - pitch / 2
                self.assertLess(abs(err), 1e-6, (A.name, B.name, t))
        # The fourth wheel turns with the second hand, once a minute, clockwise.
        self.assertEqual(haguruma.ARBORS['F'].omega, 6.0)
        self.assertAlmostEqual(haguruma.escape_hz(), 1.25)

    def test_haguruma_updates(self):
        # A wheel's angle changes only when its rim has moved about a device pixel; every
        # interval is 1 or 3 * 2^k frames, so groups update on shared frames.
        for ar in haguruma.ARBORS.values():
            q = haguruma.arbor_frames(ar)
            self.assertTrue(q == 1 or (q % 3 == 0 and (q // 3) & (q // 3 - 1) == 0), q)
            if q > 1:
                self.assertLessEqual(haguruma.rim_speed(ar) * q / haguruma.FPS, haguruma.Q * 1.3)
        slow = [ar for ar in haguruma.ARBORS.values() if haguruma.arbor_frames(ar) >= 24]
        self.assertGreaterEqual(len(slow), 6)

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
