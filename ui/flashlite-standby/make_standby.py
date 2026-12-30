#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate original standby (待受) SWFs for the KYF31 Flash wallpaper.

Everything here is drawn from code, so the output can be committed and shared.
The stage is 240x388, the shape of the standby area (480x777 at scale 2.5).
Flash 4 / Flash Lite 1.1 content: the clock, battery and signal come from
fscommand2, the hands are sprites turned with setProperty(_rotation).
"""
import math, os, random, sys
from swfgen.core import U16, matrix, tag, sprite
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
    # Stars: most are still (one shape); six twinkle on their own, out of phase. Each
    # twinkling star is its own small sprite, so a renderer that redraws only what changed
    # touches six tiny squares a frame instead of the whole sky.
    still, twinkling = [], []
    k = 0
    while k < 38:
        x, y = rnd.uniform(6, W - 6), rnd.uniform(6, H * .62)
        if (x - 186) ** 2 + (y - 64) ** 2 < 40 ** 2: continue
        r = rnd.choice((0.8, 1.2, 1.2, 1.6))
        (twinkling if k % 6 == 0 and len(twinkling) < 6 else still).append((x, y, r)); k += 1
    order = [sky, glow, moon]
    places = [d.place(sky, 1), d.place(glow, 2), d.place(moon, 3), d.place(craters, 4)]
    sh = new()
    t.append(d.shape(sh, [d.solid((255, 255, 255, 200))], [], [(1, 0, d.circle(x, y, r, 6)) for x, y, r in still]))
    places.append(d.place(sh, 9))
    levels = [256, 200, 120, 70, 120, 200, 256, 256]
    for phase, (x, y, r) in enumerate(twinkling):
        sh = new()
        t.append(d.shape(sh, [d.solid((255, 255, 255, 255))], [], [(1, 0, d.circle(x, y, r + 0.4, 6))]))
        sp = new(); frames = []
        for f in range(8):
            a = levels[(f + phase * 3) % 8]
            frames += [d.place(sh, 1, alpha=a) if f == 0 else d.set_alpha(1, a), tag(1)]
        t.append(sprite(sp, frames, 8))
        places.append(d.place(sp, 10 + phase))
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
    # 1 fps: the second hand ticks once a second and each frame costs ~100 ms of CPU
    # in the phone's software renderer.
    return movie(1, 2, t)


# 7-segment layout: (x0, y0, x1, y1) of each segment in a 26x48 digit box.
SEGMENTS = {'a': (4, 0, 22, 5), 'b': (21, 3, 26, 23), 'c': (21, 25, 26, 45), 'd': (4, 43, 22, 48),
            'e': (0, 25, 5, 45), 'f': (0, 3, 5, 23), 'g': (4, 21.5, 22, 26.5)}
DIGITS = ['abcdef', 'bc', 'abdeg', 'abcdg', 'bcfg', 'acdfg', 'acdefg', 'abc', 'abcdefg', 'abcdfg']

def segment(x0, y0, x1, y1):
    """A bevelled bar: pointed ends along its long side."""
    if x1 - x0 > y1 - y0:
        m = (y0 + y1) / 2; k = (y1 - y0) / 2
        return d.polygon([(x0, m), (x0 + k, y0), (x1 - k, y0), (x1, m), (x1 - k, y1), (x0 + k, y1)])
    m = (x0 + x1) / 2; k = (x1 - x0) / 2
    return d.polygon([(m, y0), (x1, y0 + k), (x1, y1 - k), (m, y1), (x0, y1 - k), (x0, y0 + k)])

def ge(var_name, n):
    """1 when var >= n, else 0."""
    return lambda a: a.push(1, var_name).op('get_variable').push(n).op('less').op('subtract')

def sora():
    """Time-of-day sky (night, dawn, day, dusk) with a 7-segment clock and the date."""
    t, cid = [], 1
    def new():
        nonlocal cid; cid += 1; return cid - 1
    stop = tag(12, Assembler().op('stop').assemble())
    # Sky frames: gradient, sun or moon, two hills. Each frame stops.
    looks = [  # top, bottom, (body, x, y, r, colour), hill back, hill front
        ((8, 12, 44), (34, 46, 100), ('moon', 176, 70, 18, (250, 244, 214)), (16, 26, 46), (10, 18, 32)),
        ((70, 84, 156), (252, 178, 140), ('sun', 64, 186, 20, (255, 214, 150)), (70, 76, 104), (46, 54, 80)),
        ((56, 136, 226), (176, 218, 250), ('sun', 182, 62, 18, (255, 246, 190)), (104, 178, 104), (66, 146, 76)),
        ((44, 40, 112), (250, 128, 84), ('sun', 170, 184, 24, (255, 150, 90)), (76, 52, 78), (48, 32, 56)),
    ]
    frames = []
    for i, (top, bottom, body, back, front) in enumerate(looks):
        sky = new()
        t.append(d.shape(sky, [d.gradient('linear', [(0, top + (255,)), (255, bottom + (255,))], W / 2, 120, 240, math.pi / 2)],
                         [], [(1, 0, d.box(0, 0, W, 240))]))
        kind, bx, by, br, col = body
        glow = new()
        t.append(d.shape(glow, [d.gradient('radial', [(0, col + (130,)), (255, col + (0,))], bx, by, br * 5)],
                         [], [(1, 0, d.circle(bx, by, br * 2.5))]))
        orb = new()
        t.append(d.shape(orb, [d.solid(col + (255,))], [], [(1, 0, d.circle(bx, by, br))]))
        hills = new()
        back_pts = [(0, 250)] + [(x, 200 - 26 * math.sin(x / 38 + 1)) for x in range(0, W + 1, 12)] + [(W, 250)]
        t.append(d.shape(hills, [d.solid(back + (255,))], [], [(1, 0, d.polygon(back_pts))]))
        hills2 = new()
        front_pts = [(0, H)] + [(x, 214 - 18 * math.sin(x / 26 + 3)) for x in range(0, W + 1, 12)] + [(W, H)]
        t.append(d.shape(hills2, [d.solid(front + (255,))], [], [(1, 0, d.polygon(front_pts))]))
        f = []
        if i: f += [tag(28, U16(d_)) for d_ in (1, 2, 3, 4, 5, 6)]  # RemoveObject2
        f += [d.place(sky, 1), d.place(glow, 2), d.place(orb, 3), d.place(hills, 5), d.place(hills2, 6)]
        if kind == 'moon':
            stars = new(); rnd = random.Random(7)
            t.append(d.shape(stars, [d.solid((255, 255, 255, 230))], [],
                             [(1, 0, d.circle(rnd.uniform(4, W - 4), rnd.uniform(4, 150), rnd.choice((0.8, 1.1)), 6)) for _ in range(30)]))
            f.append(d.place(stars, 4))
        frames += f + [stop, tag(1)]
    skyclip = new()
    t.append(sprite(skyclip, frames, 4))
    # A cloud drifting across in 240 frames (2 minutes at 2 fps), in small steps.
    cloud = new()
    t.append(d.shape(cloud, [d.solid((255, 255, 255, 255))], [], [(1, 0, d.circle(0, 0, 14))]))
    puff = new()
    t.append(d.shape(puff, [d.solid((255, 255, 255, 255))], [],
                     [(1, 0, d.circle(-16, 6, 10)), (1, 0, d.circle(17, 5, 11))]))
    base = new()
    t.append(d.shape(base, [d.solid((255, 255, 255, 255))], [], [(1, 0, d.box(-26, 6, 27, 16))]))
    drift = new()
    df = [d.place(base, 1), d.place(puff, 2), d.place(cloud, 3), tag(1)]
    cl = new()
    t.append(sprite(cl, df, 1))
    moves = []
    for f in range(240):
        x = -40 + (W + 80) * f / 240
        moves += [d.place(cl, 1, x, 120, alpha=220) if f == 0 else tag(26, bytes([0x05]) + U16(1) + matrix(x, 120)), tag(1)]
    t.append(sprite(drift, moves, 240))
    # Digits: 10 frames each, all lit segments in one shape per frame.
    digit = new()
    dframes = []
    for n, segs in enumerate(DIGITS):
        sh = new()
        t.append(d.shape(sh, [d.solid((255, 255, 255, 255))], [], [(1, 0, segment(*SEGMENTS[c])) for c in segs]))
        dframes += ([tag(28, U16(1))] if n else []) + [d.place(sh, 1), stop, tag(1)]
    t.append(sprite(digit, dframes, 10))
    colon = new()
    t.append(d.shape(colon, [d.solid((255, 255, 255, 255))], [], [(1, 0, d.box(0, 12, 6, 18)), (1, 0, d.box(0, 30, 6, 36))]))
    colonclip = new()
    t.append(sprite(colonclip, [d.place(colon, 1), tag(1)], 1))
    plate = new()
    t.append(d.shape(plate, [d.solid((0, 0, 0, 90))], [], [(1, 0, d.box(18, 236, W - 18, 336))]))
    places = [d.place(skyclip, 1, name='sky'), d.place(drift, 2, name='cloud'), d.place(plate, 3)]
    x0, y0, step = 33, 248, 36
    for k, name in enumerate(('d0', 'd1', 'd2', 'd3')):
        x = x0 + k * step + (14 if k >= 2 else 0)
        places.append(d.place(digit, 10 + k, x, y0, name=name))
    places.append(d.place(colonclip, 20, x0 + 2 * step - 3, y0, name='colon'))
    for k, (dx, col) in enumerate(((1, (0, 0, 0, 160)), (0, (255, 255, 255, 255)))):
        fld = new()
        t.append(d.text_field(fld, 'date', 150, 20, col))
        places.append(d.place(fld, 30 + k, W / 2 - 150 * 0.7 + dx, 302 + dx, scale=1.4))
    t += places
    a = Assembler('shift_jis')
    for v, c in (('h', 'GetTimeHours'), ('m', 'GetTimeMinutes'), ('s', 'GetTimeSeconds'),
                 ('mo', 'GetDateMonth'), ('dd', 'GetDateDay'), ('wd', 'GetDateWeekday')):
        fs(a, v, c)
    def show(target, value):
        # Compute first: after SetTarget, variables resolve in the target clip.
        value(a); a.push(1).op('add'); a.set_target(target); a.op('goto_frame2', b'\0'); a.set_target('')
    tens = lambda v: (lambda a: a.push(v).op('get_variable').push(10).op('divide').op('to_integer'))
    ones = lambda v: (lambda a: (a.push(v).op('get_variable'), tens(v)(a), a.push(10).op('multiply').op('subtract')))
    show('d0', tens('h')); show('d1', ones('h')); show('d2', tens('m')); show('d3', ones('m'))
    # Colon blinks with the seconds: alpha 100 on even seconds, 25 on odd.
    setprop(a, 'colon', ALPHA, num(100), var('s'), var('s'), num(2), op('divide'), op('to_integer'), num(2),
            op('multiply'), op('subtract'), num(75), op('multiply'), op('subtract'))
    # Sky frame: 1 night, 2 dawn (5-6), 3 day (7-16), 4 dusk (17-18).
    a.push(1); ge('h', 5)(a); a.op('add'); ge('h', 7)(a); a.op('add'); ge('h', 17)(a); a.op('add')
    ge('h', 19)(a); a.push(3).op('multiply').op('subtract')
    a.set_target('sky'); a.op('goto_frame2', b'\0'); a.set_target('')
    # date = mo + "月" + dd + "日(" + weekday + ")"
    for n, ch in enumerate('日月火水木金土'):
        a.push('wd').op('get_variable').push(n).op('equals').op('not').branch('if', 'w%d' % n)
        a.push('wn', ch).op('set_variable').label('w%d' % n)
    a.push('date', 'mo').op('get_variable').push('月').op('string_add')
    a.push('dd').op('get_variable').op('string_add').push('日(').op('string_add')
    a.push('wn').op('get_variable').op('string_add').push(')').op('string_add').op('set_variable')
    script = tag(12, a.assemble())
    t += [script, tag(1), script, tag(1)]
    return movie(2, 2, t, (56, 136, 226))

def hoshino():
    import hoshino as work
    return work.build(movie)

def haguruma():
    import haguruma as work
    return work.build(movie)

WORKS = {'yozora': yozora, 'sora': sora, 'hoshino': hoshino, 'haguruma': haguruma}

def main(out):
    os.makedirs(out, exist_ok=True)
    for name, fn in WORKS.items():
        with open(os.path.join(out, name + '.swf'), 'wb') as f: f.write(fn())

if __name__ == '__main__':
    if len(sys.argv) != 2: sys.exit('Usage: make_standby.py OUTDIR')
    main(sys.argv[1])
