# SPDX-License-Identifier: MIT
"""Minimal SWF writer. Coordinates exposed by the public helpers are pixels."""
import math, struct, zlib
U16 = lambda n: struct.pack('<H', n)
U32 = lambda n: struct.pack('<I', n)

def bits_unsigned(n): return max(1, n.bit_length())
def bits_signed(n): return max(1, n.bit_length() + 1 if n >= 0 else (~n).bit_length() + 1)
class Bits:
    def __init__(self): self.s = ''
    def u(self, n, w):
        if n < 0 or n >= 1 << w: raise ValueError((n, w))
        self.s += format(n, '0%db' % w) if w else ''; return self
    def sgn(self, n, w): return self.u(n & ((1 << w)-1), w)
    def bytes(self):
        s = self.s + '0' * (-len(self.s) % 8)
        return bytes(int(s[i:i+8], 2) for i in range(0, len(s), 8))

def rect(x0, x1, y0, y1):
    vals = [round(v * 20) for v in (x0, x1, y0, y1)]; n = max(map(bits_signed, vals)); b = Bits().u(n, 5)
    for v in vals: b.sgn(v, n)
    return b.bytes()

def matrix(x=0, y=0, scale=1, angle=0):
    b = Bits(); c = round(math.cos(angle)*scale*65536); s = round(math.sin(angle)*scale*65536)
    if c != 65536:
        n = max(bits_signed(c), 1); b.u(1,1).u(n,5).sgn(c,n).sgn(c,n)
    else: b.u(0,1)
    if s:
        n = max(bits_signed(s), bits_signed(-s)); b.u(1,1).u(n,5).sgn(s,n).sgn(-s,n)
    else: b.u(0,1)
    tx, ty = round(x*20), round(y*20); n = max(bits_signed(tx), bits_signed(ty)); b.u(n,5).sgn(tx,n).sgn(ty,n)
    return b.bytes()

def affine(a=1, b=0, c=0, d=1, tx=0, ty=0):
    """General MATRIX: x' = a*x + c*y + tx, y' = b*x + d*y + ty (tx, ty in pixels)."""
    bb = Bits(); sx, sy = round(a * 65536), round(d * 65536)
    if (sx, sy) != (65536, 65536):
        n = max(bits_signed(sx), bits_signed(sy)); bb.u(1, 1).u(n, 5).sgn(sx, n).sgn(sy, n)
    else: bb.u(0, 1)
    r0, r1 = round(b * 65536), round(c * 65536)
    if r0 or r1:
        n = max(bits_signed(r0), bits_signed(r1)); bb.u(1, 1).u(n, 5).sgn(r0, n).sgn(r1, n)
    else: bb.u(0, 1)
    x, y = round(tx * 20), round(ty * 20); n = max(bits_signed(x), bits_signed(y))
    bb.u(n, 5).sgn(x, n).sgn(y, n)
    return bb.bytes()

def cxform(alpha=256):
    n = max(10, bits_signed(alpha)); b = Bits().u(0,1).u(1,1).u(n,4)
    for v in (256,256,256,alpha): b.sgn(v,n)
    return b.bytes()

def tag(code, data=b''):
    n = len(data)
    return U16((code << 6) | (n if n < 63 else 63)) + (U32(n) if n >= 63 else b'') + data

def shape(cid, size, color, gradient=None, curved=False):
    # DefineShape3, with a line style and either solid or gradient fill.
    fill = b'\0' + bytes(color) if gradient is None else bytes([gradient]) + matrix(scale=size/1638.4, x=size/2, y=size/2) + b'\x02\x00' + bytes(color) + b'\xff' + bytes((255,255,255,color[3]))
    styles = b'\x01' + fill + b'\x01' + U16(20) + bytes((80,80,80,255))
    b = Bits().u(1,4).u(1,4)
    b.u(0,1).u(0x0b,5).u(1,5).sgn(0,1).sgn(0,1).u(1,1).u(1,1)
    def line(dx,dy):
        n=max(2,bits_signed(dx),bits_signed(dy)); b.u(1,1).u(1,1).u(n-2,4).u(1,1).sgn(dx,n).sgn(dy,n)
    t=round(size*20)
    line(t,0); line(0,t)
    if curved:
        # A shallow quadratic edge back to the lower left.
        vals=(-t//2, t//4, -t//2, -t//4); n=max(2,*map(bits_signed, vals)); b.u(1,1).u(0,1).u(n-2,4)
        for v in vals: b.sgn(v,n)
    else: line(-t,0)
    line(0,-t); b.u(0,6)
    return tag(32, U16(cid)+rect(-1,size+1,-1,size*1.3+1)+styles+b.bytes())

def place(cid, depth, x=0, y=0, alpha=None, angle=0, name=None, clip=None):
    flags=0x06 | (0x20 if name else 0) | (8 if alpha is not None else 0) | (0x80 if clip else 0)
    return tag(26, bytes([flags])+U16(depth)+U16(cid)+matrix(x,y,angle=angle)+(cxform(alpha) if alpha is not None else b'')+(name.encode()+b'\0' if name else b'')+(clip or b''))

def move(depth,x,y,alpha=None,angle=0):
    return tag(26,bytes([0x05 | (8 if alpha is not None else 0)])+U16(depth)+matrix(x,y,angle=angle)+(cxform(alpha) if alpha is not None else b''))

def edit(cid, variable, width=220, height=18, initial='', editable=False):
    # HasText, HasTextColor, ReadOnly by default, device font.
    flags=0x8000 | 0x0400 | (0 if editable else 0x0800)
    return tag(37,U16(cid)+rect(0,width,0,height)+struct.pack('>H',flags)+bytes((0,0,0,255))+variable.encode()+b'\0'+initial.encode()+b'\0')

def button(cid, shape_id, key, actions):
    # Button record in hit state, then keypress condition and AVM1 actions.
    rec=b'\x08'+U16(shape_id)+U16(1)+matrix()+b'\0' # CXFORMWITHALPHA, identity
    # BUTTONCONDACTION flags: transitions in bits 0-8, CondKeyPress in bits 9-15.
    cond=U16(0)+U16(key << 9)+actions
    return tag(34,U16(cid)+b'\0'+U16(len(rec)+3)+rec+b'\0'+cond)

def click_button(cid, shape_id, conds):
    # Visible in every state; conds is a list of (condition flags, action bytes).
    rec=b'\x0f'+U16(shape_id)+U16(1)+matrix()+b'\0'
    body=b''
    for i,(flags,actions) in enumerate(conds):
        cond=U16(flags)+actions
        body+=U16(0 if i==len(conds)-1 else len(cond)+2)+cond
    return tag(34,U16(cid)+b'\0'+U16(len(rec)+3)+rec+b'\0'+body)

def sprite(cid, tags, frames=1): return tag(39,U16(cid)+U16(frames)+b''.join(tags)+tag(0))
def bitmap(cid):
    raw=bytearray()
    for y in range(64):
        for x in range(64): raw.extend((255, x*4, y*4, (x^y)*4)) # ARGB premultiplied
    return tag(36,U16(cid)+b'\x05'+U16(64)+U16(64)+zlib.compress(raw))

def bitmap_shape(cid, bitmap_id):
    styles=b'\x01\x41'+U16(bitmap_id)+matrix(scale=20)+b'\x00'
    b=Bits().u(1,4).u(0,4).u(0,1).u(3,5).u(1,5).sgn(0,1).sgn(0,1).u(1,1)
    for dx,dy in ((1280,0),(0,1280),(-1280,0),(0,-1280)):
        n=max(2,bits_signed(dx),bits_signed(dy)); b.u(1,1).u(1,1).u(n-2,4).u(1,1).sgn(dx,n).sgn(dy,n)
    b.u(0,6)
    return tag(32,U16(cid)+rect(0,64,0,64)+styles+b.bytes())

def movie(version, fps, frames, tags, background=(255,255,255)):
    body=rect(0,240,0,320)+U16(fps*256)+U16(frames)+tag(9,bytes(background))+b''.join(tags)+tag(0)
    return b'FWS'+bytes([version])+U32(len(body)+8)+body
