# SPDX-License-Identifier: MIT
"""Small AVM1 assembler and disassembler. All strings are ASCII/UTF-8 bytes."""
import struct

OPS = {'end': 0x00, 'next_frame': 0x04, 'play': 0x06, 'stop': 0x07,
       'add': 0x0a, 'subtract': 0x0b, 'multiply': 0x0c, 'divide': 0x0d,
       'equals': 0x0e, 'less': 0x0f, 'pop': 0x17, 'get_variable': 0x1c,
       'set_variable': 0x1d, 'fscommand2': 0x2d, 'get_member': 0x4e,
       'set_member': 0x4f, 'call_function': 0x3d, 'new_object': 0x40, 'call_method': 0x52,
       'return': 0x3e, 'increment': 0x50, 'push': 0x96,
       'constant_pool': 0x88, 'jump': 0x99, 'if': 0x9d,
       'define_function2': 0x8e, 'string_extract': 0x15, 'to_integer': 0x18,
       'string_add': 0x21, 'get_property': 0x22, 'set_property': 0x23,
       'set_target': 0x8b, 'goto_frame': 0x81, 'goto_frame2': 0x9f, 'not': 0x12}
NAMES = {v: k for k, v in OPS.items()}

def record(op, payload=b''):
    return bytes([op]) + (struct.pack('<H', len(payload)) + payload if op >= 0x80 else b'')

def push_data(values, encoding='utf-8'):
    out = bytearray()
    for v in values:
        if isinstance(v, str): out += b'\x00' + v.encode(encoding) + b'\0'
        elif isinstance(v, bool): out += b'\x05' + bytes([v])
        elif isinstance(v, int): out += b'\x07' + struct.pack('<i', v)
        elif v is None: out += b'\x02'
        elif isinstance(v, tuple) and v[0] == 'constant':
            out += b'\x08' + bytes([v[1]])
        else: raise ValueError(v)
    return bytes(out)

class Assembler:
    def __init__(self, encoding='utf-8'):
        # SWF 5 and older strings are in the device code page (Shift_JIS in Japan).
        self.items = []; self.encoding = encoding
    def op(self, name, payload=b''):
        self.items.append(('raw', record(OPS[name], payload))); return self
    def push(self, *values): return self.op('push', push_data(values, self.encoding))
    def set_target(self, name):
        return self.op('set_target', name.encode(self.encoding) + b'\0')
    def pool(self, *values):
        return self.op('constant_pool', struct.pack('<H', len(values)) + b''.join(x.encode() + b'\0' for x in values))
    def label(self, name): self.items.append(('label', name)); return self
    def branch(self, name, target): self.items.append(('branch', (name, target))); return self
    def assemble(self, end=True):
        pos = 0; labels = {}
        for kind, value in self.items:
            if kind == 'label':
                if value in labels: raise ValueError('duplicate label')
                labels[value] = pos
            else: pos += len(value) if kind == 'raw' else 5
        out = bytearray()
        for kind, value in self.items:
            if kind == 'raw': out += value
            elif kind == 'branch':
                name, target = value
                out += record(OPS[name], struct.pack('<h', labels[target] - (len(out) + 5)))
        if end: out += b'\0'
        return bytes(out)

def disassemble(data):
    lines = []; p = 0
    while p < len(data):
        start = p; op = data[p]; p += 1; payload = b''
        if op >= 0x80:
            if p + 2 > len(data): raise ValueError('truncated action length')
            n = struct.unpack_from('<H', data, p)[0]; p += 2
            if p + n > len(data): raise ValueError('truncated action payload')
            payload = data[p:p+n]; p += n
        extra = ''
        if op == 0x96:
            vals = []; i = 0
            while i < len(payload):
                t = payload[i]; i += 1
                if t == 0:
                    j = payload.index(0, i); vals.append(repr(payload[i:j].decode('utf-8', 'replace'))); i = j + 1
                elif t == 7:
                    vals.append(str(struct.unpack_from('<i', payload, i)[0])); i += 4
                elif t in (5, 8, 4): vals.append(f'type{t}:{payload[i]}'); i += 1
                elif t in (2, 3): vals.append('null' if t == 2 else 'undefined')
                else: vals.append('type%d:%s' % (t, payload[i:].hex())); break
            extra = ' ' + ', '.join(vals)
        elif op in (0x99, 0x9d): extra = ' -> %04x' % (p + struct.unpack('<h', payload)[0])
        elif payload: extra = ' ' + payload.hex()
        lines.append('%04x: %s%s' % (start, NAMES.get(op, 'action_%02x' % op), extra))
        if op == 0: break
    return lines

def from_bytes(data):
    """Reconstruct an assembler from an action stream, including branch labels."""
    items=[]; targets=set(); p=0
    while p < len(data):
        start=p; op=data[p]; p+=1
        if op==0:
            if p != len(data): raise ValueError('trailing action bytes')
            break
        if op>=128:
            if p+2>len(data): raise ValueError('truncated action length')
            n=struct.unpack_from('<H',data,p)[0]; p+=2
            if p+n>len(data): raise ValueError('truncated action payload')
            payload=data[p:p+n]; p+=n
        else: payload=b''
        if op in (0x99,0x9d):
            if len(payload)!=2: raise ValueError('invalid branch')
            target=p+struct.unpack('<h',payload)[0]; targets.add(target)
            items.append((start,'branch',(NAMES[op],target)))
        else: items.append((start,'raw',data[start:p]))
    else: raise ValueError('missing action end')
    valid={offset for offset,_,_ in items}|{p-1}
    if not targets <= valid: raise ValueError('branch target is not an action boundary')
    a=Assembler()
    for offset,kind,value in items:
        if offset in targets: a.label('L%d'%offset)
        if kind=='branch': a.branch(value[0],'L%d'%value[1])
        else: a.items.append(('raw',value))
    if p-1 in targets: a.label('L%d'%(p-1))
    return a
