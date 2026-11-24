#!/usr/bin/env python3
"""Generate original standby (待受) SWFs for the KYF31 Flash wallpaper.

Everything here is drawn from code, so the output can be committed and shared.
The stage is 240x388, the shape of the standby area (480x777 at scale 2.5).
Flash 4 / Flash Lite 1.1 content: the clock, battery and signal come from
fscommand2, the hands are sprites turned with setProperty(_rotation).
"""
import math, os, random, sys
from swfgen.core import U16, tag, sprite
from swfgen.avm1 import Assembler
from swfgen import draw as d

W, H = 240, 388
ROTATION, XSCALE, ALPHA = 10, 2, 6  # setProperty indexes

def movie(fps, frames, tags, background=(8, 14, 36)):
    from swfgen.core import rect, U32
    body = rect(0, W, 0, H) + U16(fps * 256) + U16(frames) + tag(9, bytes(background))
    body += b''.join(tags) + tag(0)
    return b'FWS' + bytes([4]) + U32(len(body) + 8) + body

def fs(a, name, command):
    a.push(name, command, 1).op('fscommand2').op('set_variable')

def setprop(a, target, index, *expr):
    """expr is a callable that leaves the value on the stack."""
    a.push(target, index)
    for e in expr: e(a)
    a.op('set_property')

def var(name): return lambda a: a.push(name).op('get_variable')
def num(n): return lambda a: a.push(n)
def op(name): return lambda a: a.op(name)

def update_script():
    """Read the clock and the device state; turn the hands, scale the bars."""
    a = Assembler()
    for v, c in (('h', 'GetTimeHours'), ('m', 'GetTimeMinutes'), ('s', 'GetTimeSeconds'),
                 ('bl', 'GetBatteryLevel'), ('bm', 'GetMaxBatteryLevel'),
                 ('sl', 'GetSignalLevel'), ('sm', 'GetMaxSignalLevel')):
        fs(a, v, c)
    # hour hand: h*30 + m/2, minute hand: m*6 + s/10, second hand: s*6
    setprop(a, 'hh', ROTATION, var('h'), num(30), op('multiply'), var('m'), num(2), op('divide'), op('add'))
    setprop(a, 'mh', ROTATION, var('m'), num(6), op('multiply'), var('s'), num(10), op('divide'), op('add'))
    setprop(a, 'sh', ROTATION, var('s'), num(6), op('multiply'))
    # Battery bar: 100 * level / max; unknown (-1) leaves it empty.
    setprop(a, 'batt', XSCALE, var('bl'), num(100), op('multiply'), var('bm'), op('divide'))
    # Signal bars i=1..4 are lit when level*4/max >= i (alpha 100, else 25).
    for i in range(1, 5):
        setprop(a, 'sig%d' % i, ALPHA, num(100), var('sl'), num(4), op('multiply'), var('sm'),
                op('divide'), num(i), op('less'), num(75), op('multiply'),
                op('subtract'))
    return tag(12, a.assemble())

def yozora():
    rnd = random.Random(1124)
    t, cid = [], 1
    def new():
        nonlocal cid; cid += 1; return cid - 1
    def clip(shape_id):
        # setProperty needs a movie clip: a named plain shape is not a target.
        sp = new(); t.append(sprite(sp, [d.place(shape_id, 1), tag(1)], 1)); return sp
    # Sky: vertical gradient, navy to deep teal near the horizon.
    sky = new()
    t.append(d.shape(sky, [d.gradient('linear', [(0, (10, 16, 50, 255)), (140, (28, 52, 112, 255)),
                                                 (255, (56, 112, 152, 255))], W / 2, H / 2, H, math.pi / 2)],
                     [], [(1, 0, d.box(0, 0, W, H))]))
    # Moon with a soft glow, upper right.
    glow = new()
    t.append(d.shape(glow, [d.gradient('radial', [(0, (255, 248, 210, 150)), (120, (255, 240, 200, 40)),
                                                  (255, (255, 240, 200, 0))], 186, 64, 120)],
                     [], [(1, 0, d.circle(186, 64, 60))]))
    moon = new()
    t.append(d.shape(moon, [d.solid((255, 246, 214, 255))], [], [(1, 0, d.circle(186, 64, 22))]))
    # Overlapping regions go into separate shapes: one shape's fills share edges.
    craters = new()
    t.append(d.shape(craters, [d.solid((232, 220, 182, 255))], [],
                     [(1, 0, d.circle(179, 58, 5)), (1, 0, d.circle(194, 72, 3.5)), (1, 0, d.circle(190, 53, 2.5))]))
    # Stars: three twinkling sprites with different phases, many instances.
    dot = new()
    t.append(d.shape(dot, [d.solid((255, 255, 255, 255))], [], [(1, 0, d.circle(0, 0, 1.2, 6))]))
    twinkle = []
    for phase in range(3):
        sp = new(); twinkle.append(sp)
        frames = []
        levels = [256, 200, 120, 70, 120, 200, 256, 256]
        for f in range(8):
            a = levels[(f + phase * 3) % 8]
            frames.append(d.place(dot, 1, 0, 0, alpha=a) if f == 0 else d.set_alpha(1, a))
            frames.append(tag(1))
        t.append(sprite(sp, frames, 8))
    depth = 10
    order = [sky, glow, moon]
    places = [d.place(sky, 1), d.place(glow, 2), d.place(moon, 3), d.place(craters, 4)]
    for i in range(38):
        x, y = rnd.uniform(6, W - 6), rnd.uniform(6, H * .62)
        if (x - 186) ** 2 + (y - 64) ** 2 < 40 ** 2: continue
        places.append(d.place(twinkle[i % 3], depth, x, y, scale=rnd.choice((0.7, 1, 1, 1.4))))
        depth += 1
    # Town silhouette with lit windows along the bottom.
    town = new()
    pts, x = [(0, H)], 0
    while x < W:
        w, h = rnd.randint(14, 30), rnd.randint(30, 82)
        pts += [(x, H - h), (x + w, H - h)]; x += w
    pts += [(W, H)]
    win = []
    for i in range(1, len(pts) - 2, 2):
        (x0, y0), (x1, _) = pts[i], pts[i + 1]
        for wy in range(int(y0) + 6, H - 6, 9):
            for wx in range(int(x0) + 4, int(min(x1, W)) - 4, 7):
                if rnd.random() < .22: win.append(d.box(wx, wy, wx + 3, wy + 4))
    t.append(d.shape(town, [d.solid((6, 10, 24, 255))], [], [(1, 0, d.polygon(pts))]))
    windows = new()
    t.append(d.shape(windows, [d.solid((255, 214, 120, 255))], [], [(1, 0, p) for p in win]))
    places += [d.place(town, 100), d.place(windows, 101)]
    # Clock face in the lower part (the calendar covers the upper part).
    cx, cy, r = 84, 292, 54
    face = new()
    ticks = []
    for i in range(12):
        a = i * math.pi / 6
        r0, r1, wd = (r - 11, r - 3, 2.2) if i % 3 == 0 else (r - 8, r - 3, 1.2)
        ux, uy, qx, qy = math.sin(a), -math.cos(a), math.cos(a) * wd / 2, math.sin(a) * wd / 2
        ticks.append(d.polygon([(cx + ux * r0 - qx, cy + uy * r0 - qy), (cx + ux * r1 - qx, cy + uy * r1 - qy),
                                (cx + ux * r1 + qx, cy + uy * r1 + qy), (cx + ux * r0 + qx, cy + uy * r0 + qy)]))
    t.append(d.shape(face, [d.gradient('radial', [(0, (24, 46, 80, 215)), (255, (8, 16, 36, 235))], cx, cy, 2 * r)],
                     [(1.5, (170, 200, 240, 220))], [(1, 1, d.circle(cx, cy, r, 12))]))
    marks = new()
    t.append(d.shape(marks, [d.solid((236, 242, 255, 255))], [], [(1, 0, p) for p in ticks]))
    places += [d.place(face, 110), d.place(marks, 111)]
    # Hands are drawn pointing up from the sprite origin, then placed at the centre.
    def hand(length, width, tail, color):
        sh = new()
        t.append(d.shape(sh, [d.solid(color)], [], [(1, 0, d.polygon([
            (-width / 2, tail), (-width / 4, -length), (width / 4, -length), (width / 2, tail)]))]))
        sp = new()
        t.append(sprite(sp, [d.place(sh, 1), tag(1)], 1))
        return sp
    for name, (length, width, tail, color), dep in (
            ('hh', (30, 5, 6, (236, 242, 255, 255)), 120),
            ('mh', (44, 3.5, 8, (236, 242, 255, 255)), 121),
            ('sh', (48, 1.4, 12, (255, 150, 90, 255)), 122)):
        places.append(d.place(hand(length, width, tail, color), dep, cx, cy, name=name))
    pin = new()
    t.append(d.shape(pin, [d.solid((255, 150, 90, 255))], [], [(1, 0, d.circle(cx, cy, 3, 6))]))
    places.append(d.place(pin, 123))
    # Signal bars and battery to the right of the clock.
    bx, by = 160, 270
    for i in range(1, 5):
        bar = new(); h = 5 + i * 4
        t.append(d.shape(bar, [d.solid((236, 242, 255, 255))], [],
                         [(1, 0, d.box(bx + (i - 1) * 9, by - h, bx + (i - 1) * 9 + 6, by))]))
        places.append(d.place(clip(bar), 130 + i, name='sig%d' % i, alpha=64))
    shell = new()
    yb = by + 22
    t.append(d.shape(shell, [d.solid((236, 242, 255, 255))], [(1.5, (236, 242, 255, 255))],
                     [(0, 1, d.box(bx, yb, bx + 40, yb + 16)), (1, 0, d.box(bx + 40, yb + 5, bx + 43, yb + 11))]))
    places.append(d.place(shell, 140))
    fill = new()
    # Battery level bar: origin at its left edge so _xscale grows it rightwards.
    t.append(d.shape(fill, [d.solid((140, 230, 150, 255))], [], [(1, 0, d.box(0, 0, 36, 12))]))
    places.append(d.place(clip(fill), 141, bx + 2, yb + 2, name='batt'))
    t += places
    t.append(update_script())
    t.append(tag(1))
    t.append(update_script())
    t.append(tag(1))
    return movie(4, 2, t)

WORKS = {'yozora': yozora}

def main(out):
    os.makedirs(out, exist_ok=True)
    for name, fn in WORKS.items():
        with open(os.path.join(out, name + '.swf'), 'wb') as f: f.write(fn())

if __name__ == '__main__':
    if len(sys.argv) != 2: sys.exit('Usage: make_standby.py OUTDIR')
    main(sys.argv[1])
