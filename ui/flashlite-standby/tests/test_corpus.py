# SPDX-License-Identifier: MIT
import os, struct, tempfile, unittest, zlib
import make_corpus
from tools.swfdump import parse
from swfgen.avm1 import Assembler, disassemble, from_bytes

class CorpusTest(unittest.TestCase):
    def test_movies(self):
        with tempfile.TemporaryDirectory() as d:
            make_corpus.main(d)
            self.assertEqual(len(os.listdir(d)),7)
            for name in os.listdir(d):
                with open(os.path.join(d,name),'rb') as f: data=f.read()
                version,length,fps,frames,tags=parse(data)
                self.assertEqual(length,len(data)); self.assertEqual(fps,15)
                self.assertEqual(version,7 if name=='fl2_as2.swf' else 4)
                self.assertEqual(frames,1 if name in ('fl11_keys.swf','fl2_as2.swf','fl_focus.swf') else 2 if name == 'fl_device_sound.swf' else 60)
                self.assertEqual(parse(b'CWS'+data[3:8]+zlib.compress(data[8:])),(version,length,fps,frames,tags))
                with self.assertRaises(ValueError): parse(data[:-1])
    def test_button_key_press_condition(self):
        # DefineButton2 = header(6) + id(2) + flags(1) + offset(2) + record + end(1) + cond.
        from swfgen.core import button
        for key in (1, 13, 35, 42, 49, 57):
            tag = button(10, 1, key, b'\0')
            cond = struct.unpack('<H', tag[-3:-1])[0]
            self.assertEqual(cond >> 9, key)
            self.assertEqual(cond & 0x1ff, 0)
    def test_function2_length_excludes_body(self):
        body = b"\x96\x01\x00\x00\x00"
        data = make_corpus.function2(body)
        self.assertEqual(struct.unpack_from('<H', data, 1)[0], 8)
        self.assertEqual(struct.unpack_from('<H', data, 9)[0], len(body))
        self.assertEqual(data[11:], body)

    def test_device_sounds(self):
        data = make_corpus.device_sounds()
        self.assertIn(b'MThd', data)
        self.assertIn(b'MMMD', data)
        self.assertIn(b'Mtsq', data)

    def test_fscommand2_stack_order(self):
        a = Assembler()
        make_corpus.fs(a, 'result', 'SetSoftKeys', 'left', 'right')
        self.assertIn("push 'result', 'right', 'left', 'SetSoftKeys', 3", disassemble(a.assemble())[0])

    def test_assembler_branches_and_pool(self):
        a=Assembler().pool('hello').label('start').push(('constant',0),42,True,None).branch('if','end').branch('jump','start').label('end')
        data=a.assemble(); listing=disassemble(data)
        self.assertIn('constant_pool',listing[0]); self.assertIn('-> 000b',listing[-2]); self.assertEqual(listing[-1][-3:],'end')
        self.assertEqual(data, from_bytes(data).assemble())
        with self.assertRaises(ValueError): disassemble(b'\x96\x04\x00\x00')
if __name__=='__main__': unittest.main()
