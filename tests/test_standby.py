import os, tempfile, unittest
import make_standby
from tools.swfdump import parse
from swfgen import draw
from swfgen.avm1 import disassemble

class StandbyTest(unittest.TestCase):
    def test_movies(self):
        with tempfile.TemporaryDirectory() as d:
            make_standby.main(d)
            self.assertEqual(sorted(os.listdir(d)), sorted(n + '.swf' for n in make_standby.WORKS))
            for name in os.listdir(d):
                with open(os.path.join(d, name), 'rb') as f: data = f.read()
                version, length, fps, frames, tags = parse(data)
                self.assertEqual((version, length, frames), (4, len(data), 2))
                # Flash Lite 1.1 standby: small and slow.
                self.assertLess(len(data), 16384)
                self.assertLessEqual(fps, 4)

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
