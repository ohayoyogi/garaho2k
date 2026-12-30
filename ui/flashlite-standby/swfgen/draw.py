# SPDX-License-Identifier: MIT
"""Path-based DefineShape3 builder and text fields. Coordinates are pixels."""
import math
from .core import Bits, U16, bits_signed, matrix, rect, tag

def solid(rgba): return b'\x00' + bytes(rgba)

def gradient(kind, stops, x, y, size, angle=0):
    """kind 'linear' or 'radial'; stops [(ratio 0-255, (r,g,b,a))]; size spans the
    gradient square (pixels), centred on (x, y)."""
    out = bytes([0x10 if kind == 'linear' else 0x12])
    out += matrix(x, y, scale=size / 1638.4, angle=angle) + bytes([len(stops)])
    return out + b''.join(bytes([r]) + bytes(c) for r, c in stops)

def circle(cx, cy, r, n=8):
    """Closed path of n quadratic segments, clockwise on screen."""
    k = r / math.cos(math.pi / n)
    pts = [(cx + r, cy)]
    segs = []
    for i in range(n):
        a0, a1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        am = (a0 + a1) / 2
        segs.append(('Q', cx + k * math.cos(am), cy + k * math.sin(am),
                     cx + r * math.cos(a1), cy + r * math.sin(a1)))
    return pts[0], segs

def polygon(points):
    return points[0], [('L', x, y) for x, y in points[1:] + points[:1]]

def box(x0, y0, x1, y1): return polygon([(x0, y0), (x1, y0), (x1, y1), (x0, y1)])

def shape(cid, fills, lines, paths):
    """paths: [(fill index 1-based or 0, line index or 0, (start, segments))].
    Each path is its own sub-shape with fill style 0."""
    nf = bits_signed(len(fills)) if fills else 0
    nl = bits_signed(len(lines)) if lines else 0
    nf, nl = max(nf - 1, 1 if fills else 0), max(nl - 1, 1 if lines else 0)
    styles = bytes([len(fills)]) + b''.join(fills) + bytes([len(lines)])
    styles += b''.join(U16(round(w * 20)) + bytes(c) for w, c in lines)
    b = Bits().u(nf, 4).u(nl, 4)
    xs, ys = [], []
    for fill, line, (start, segs) in paths:
        px, py = round(start[0] * 20), round(start[1] * 20)
        n = max(bits_signed(px), bits_signed(py))
        # Style change: new fill0 and line, absolute move.
        b.u(0, 1).u(0, 1).u(1 if nl else 0, 1).u(1, 1).u(1, 1).u(1, 1)
        b.u(n, 5).sgn(px, n).sgn(py, n)
        b.u(fill, nf).u(0, nf)
        if nl: b.u(line, nl)
        xs.append(px); ys.append(py)
        for s in segs:
            if s[0] == 'L':
                x, y = round(s[1] * 20), round(s[2] * 20)
                dx, dy = x - px, y - py
                if dx == 0 and dy == 0: continue
                n = max(2, bits_signed(dx), bits_signed(dy))
                b.u(1, 1).u(1, 1).u(n - 2, 4).u(1, 1).sgn(dx, n).sgn(dy, n)
                px, py = x, y
            else:
                cx, cy = round(s[1] * 20), round(s[2] * 20)
                x, y = round(s[3] * 20), round(s[4] * 20)
                v = (cx - px, cy - py, x - cx, y - cy)
                n = max(2, *map(bits_signed, v))
                b.u(1, 1).u(0, 1).u(n - 2, 4)
                for d in v: b.sgn(d, n)
                xs.append(cx); ys.append(cy)
                px, py = x, y
            xs.append(px); ys.append(py)
    b.u(0, 6)
    pad = max([w for w, _ in lines] + [1]) * 20
    bounds = rect((min(xs) - pad) / 20, (max(xs) + pad) / 20, (min(ys) - pad) / 20, (max(ys) + pad) / 20)
    return tag(32, U16(cid) + bounds + styles + b.bytes())

def text_field(cid, variable, width, height, color=(255, 255, 255, 255), align=2, initial=''):
    """Read-only device-font text bound to a variable; align 0 left, 1 right, 2 centre."""
    flags = 0x8000 | 0x0800 | 0x0400 | 0x0010 | 0x0020  # text, read-only, colour, no-select, layout
    body = U16(cid) + rect(0, width, 0, height) + flags.to_bytes(2, 'big') + bytes(color)
    body += bytes([align]) + U16(0) + U16(0) + U16(0) + U16(0)
    # SWF 5 and older text is in the device code page: Shift_JIS on Japanese phones.
    return tag(37, body + variable.encode() + b'\0' + initial.encode('shift_jis') + b'\0')

def place(cid, depth, x=0, y=0, scale=1, angle=0, name=None, alpha=None):
    from .core import cxform
    flags = 0x06 | (0x20 if name else 0) | (0x08 if alpha is not None else 0)
    return tag(26, bytes([flags]) + U16(depth) + U16(cid) + matrix(x, y, scale, angle) +
               (cxform(alpha) if alpha is not None else b'') + (name.encode() + b'\0' if name else b''))

def set_alpha(depth, alpha):
    """Change only the colour transform of the object at depth."""
    from .core import cxform
    return tag(26, bytes([0x09]) + U16(depth) + cxform(alpha))

def layered_shape(cid, layers):
    """DefineShape3 drawn in layers: [(fills, lines, paths)], paths as in shape(). Each
    layer after the first starts with new style arrays (StateNewStyles), so it is drawn
    over the layers before it, strokes included. Overlapping parts of one moving piece can
    then share a single character, which a renderer tracks as one object."""
    def styles(fills, lines):
        out = bytes([len(fills)]) + b''.join(fills) + bytes([len(lines)])
        return out + b''.join(U16(round(w * 20)) + bytes(c) for w, c in lines)
    def widths(fills, lines):
        nf = max(bits_signed(len(fills)) - 1, 1) if fills else 0
        nl = max(bits_signed(len(lines)) - 1, 1) if lines else 0
        return nf, nl
    fills0, lines0, _ = layers[0]
    nf, nl = widths(fills0, lines0)
    b = Bits().u(nf, 4).u(nl, 4)
    xs, ys = [], []
    pad = 20
    for k, (fills, lines, paths) in enumerate(layers):
        if k:
            # StyleChangeRecord with StateNewStyles. It also clears the fill and line
            # selection (in the old bit widths), so no style index outlives its array.
            b.u(0, 1).u(1, 1).u(1 if nl else 0, 1).u(1, 1).u(1, 1).u(0, 1)
            b.u(0, nf).u(0, nf)
            if nl: b.u(0, nl)
            # The new style arrays are byte aligned.
            b.s += '0' * (-len(b.s) % 8)
            for byte in styles(fills, lines): b.u(byte, 8)
            nf, nl = widths(fills, lines)
            b.u(nf, 4).u(nl, 4)
        pad = max([pad] + [w * 20 for w, _ in lines])
        for fill, line, (start, segs) in paths:
            px, py = round(start[0] * 20), round(start[1] * 20)
            n = max(bits_signed(px), bits_signed(py))
            b.u(0, 1).u(0, 1).u(1 if nl else 0, 1).u(1, 1).u(1, 1).u(1, 1)
            b.u(n, 5).sgn(px, n).sgn(py, n)
            b.u(fill, nf).u(0, nf)
            if nl: b.u(line, nl)
            xs.append(px); ys.append(py)
            for s in segs:
                if s[0] == 'L':
                    x, y = round(s[1] * 20), round(s[2] * 20)
                    dx, dy = x - px, y - py
                    if dx == 0 and dy == 0: continue
                    n = max(2, bits_signed(dx), bits_signed(dy))
                    b.u(1, 1).u(1, 1).u(n - 2, 4).u(1, 1).sgn(dx, n).sgn(dy, n)
                    px, py = x, y
                else:
                    cx, cy = round(s[1] * 20), round(s[2] * 20)
                    x, y = round(s[3] * 20), round(s[4] * 20)
                    v = (cx - px, cy - py, x - cx, y - cy)
                    n = max(2, *map(bits_signed, v))
                    b.u(1, 1).u(0, 1).u(n - 2, 4)
                    for dv in v: b.sgn(dv, n)
                    xs.append(cx); ys.append(cy)
                    px, py = x, y
                xs.append(px); ys.append(py)
    b.u(0, 6)
    bounds = rect((min(xs) - pad) / 20, (max(xs) + pad) / 20, (min(ys) - pad) / 20, (max(ys) + pad) / 20)
    return tag(32, U16(cid) + bounds + styles(fills0, lines0) + b.bytes())
