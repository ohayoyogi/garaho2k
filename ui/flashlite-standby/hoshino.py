# SPDX-License-Identifier: MIT
"""hoshino: an original Live2D-style standby (待受) girl, drawn from code.

A girl from the chest up under a twilight sky. She breathes, blinks, sways her head, and
her bangs, side locks, back hair and the strand on top follow the head with a lag. Soft
light motes rise behind her.

Flash 4, 24 fps, no ActionScript: every part is a small sprite whose origin is its joint
(neck, crown, temple, hair root), and each sprite's own timeline holds precomputed
PlaceObject2 matrices from sines with different periods and phase lags. A matrix is only
written when some corner of the part moved more than about a device pixel, so the phone's
partial redraw has nothing to do for parts that are still. Loop lengths: head and hair
192 frames (8 s), breathing 96 (4 s), blinking 170, motes 360-480.
"""
import math, random
from swfgen.core import U16, affine, cxform, tag, sprite
from swfgen import draw as d

W, H = 240, 388
FPS = 24
SWAY = 192        # head and hair loop (frames)
BREATH = 96       # breathing loop
BLINK = 170       # blink loop
NECK = (120, 196)  # head pivot, where the neck meets the head
Q = 0.4           # smallest movement (stage px) worth a new matrix: a device pixel at scale 2.5

# Palette
SKIN = (255, 238, 228, 255)
SKIN_LINE = (214, 156, 146, 255)
SKIN_SHADE = (246, 208, 198, 255)
HAIR = (62, 56, 104, 255)
HAIR_DARK = (40, 36, 74, 255)
HAIR2 = (70, 64, 116, 255)
HAIR_LINE = (34, 30, 62, 255)
HAIR_HI = (124, 118, 186, 255)
LASH = (44, 32, 58, 255)
DRESS = (226, 136, 150, 255)
DRESS_SHADE = (196, 104, 126, 255)
DRESS_LINE = (150, 76, 98, 255)
COLLAR = (255, 252, 250, 255)
COLLAR_SHADE = (226, 222, 236, 255)
RIBBON = (70, 72, 140, 255)


# ---------------------------------------------------------------- paths

def smooth(points):
    """Closed quadratic B-spline-like path. Points are (x, y) controls the curve rounds,
    or (x, y, True) corners it passes through."""
    items = [('A' if len(p) > 2 and p[2] else 'C', (p[0], p[1])) for p in points]
    seq = []
    for i, cur in enumerate(items):
        nxt = items[(i + 1) % len(items)]
        seq.append(cur)
        if cur[0] == 'C' and nxt[0] == 'C':
            seq.append(('A', ((cur[1][0] + nxt[1][0]) / 2, (cur[1][1] + nxt[1][1]) / 2)))
    k = next(i for i, s in enumerate(seq) if s[0] == 'A')
    seq = seq[k:] + seq[:k]
    start = seq[0][1]; segs = []; ctrl = None
    for kind, p in seq[1:] + [seq[0]]:
        if kind == 'C': ctrl = p; continue
        segs.append(('Q', ctrl[0], ctrl[1], p[0], p[1]) if ctrl else ('L', p[0], p[1]))
        ctrl = None
    return start, segs


def strand(center, widths):
    """A lock or a stroke along a centre line; a width of 0 makes a pointed end."""
    left, right = [], []
    n = len(center)
    for i, ((x, y), w) in enumerate(zip(center, widths)):
        a, b = center[max(i - 1, 0)], center[min(i + 1, n - 1)]
        dx, dy = b[0] - a[0], b[1] - a[1]; L = math.hypot(dx, dy) or 1
        nx, ny = -dy / L, dx / L
        if w == 0:
            left.append((x, y, True)); right.append(None)
        else:
            left.append((x + nx * w / 2, y + ny * w / 2)); right.append((x - nx * w / 2, y - ny * w / 2))
    return smooth(left + [p for p in reversed(right) if p])


def ellipse(cx, cy, rx, ry, rot=0, n=8):
    """A circle under an affine map is still exact with quadratic segments."""
    (sx, sy), segs = d.circle(0, 0, 1, n)
    c, s = math.cos(rot), math.sin(rot)
    f = lambda x, y: (cx + c * x * rx - s * y * ry, cy + s * x * rx + c * y * ry)
    out = []
    for seg in segs:
        out.append(('Q',) + f(seg[1], seg[2]) + f(seg[3], seg[4]))
    return f(sx, sy), out


def mirror(points):
    return [(W - p[0],) + tuple(p[1:]) for p in points]


def shift(path, ox, oy):
    (sx, sy), segs = path
    out = []
    for s in segs:
        out.append((s[0],) + tuple(v - (ox if i % 2 == 0 else oy) for i, v in enumerate(s[1:])))
    return (sx - ox, sy - oy), out


def path_bounds(path):
    (sx, sy), segs = path
    xs, ys = [sx], [sy]
    for s in segs:
        xs += s[1::2]; ys += s[2::2]
    return min(xs), min(ys), max(xs), max(ys)


# ---------------------------------------------------------------- movie building

class Movie:
    def __init__(self):
        self.t, self.cid, self.bounds = [], 1, {}

    def new(self):
        self.cid += 1; return self.cid - 1

    def shape(self, parts, origin=(0, 0), line=None):
        """parts: [(fill, path[, line])] drawn in order, each in its own layer, so they may
        overlap; fill is an RGBA tuple or a gradient ('linear'|'radial', stops, x, y,
        size[, angle]) in stage coordinates; line (width, RGBA) defaults to `line`. The
        shape's origin is `origin`, its joint."""
        ox, oy = origin
        layers, box = [], [1e9, 1e9, -1e9, -1e9]
        for part in parts:
            fill, path = part[:2]
            ln = part[2] if len(part) > 2 else line
            if isinstance(fill[0], str):
                kind, stops, x, y, size = fill[:5]
                fs = d.gradient(kind, stops, x - ox, y - oy, size, fill[5] if len(fill) > 5 else 0)
            else:
                fs = d.solid(fill)
            p = shift(path, ox, oy)
            layers.append(([fs], [ln] if ln else [], [(1, 1 if ln else 0, p)]))
            b = path_bounds(p)
            box = [min(box[0], b[0]), min(box[1], b[1]), max(box[2], b[2]), max(box[3], b[3])]
        cid = self.new()
        self.t.append(d.layered_shape(cid, layers))
        self.bounds[cid] = box
        return cid

    def group(self, children):
        """A one-frame sprite of [(cid, x, y)] placed in order."""
        sp = self.new(); box = [1e9, 1e9, -1e9, -1e9]
        tags = []
        for depth, (cid, x, y) in enumerate(children, 1):
            tags.append(d.place(cid, depth, x, y))
            b = self.bounds[cid]
            box = [min(box[0], b[0] + x), min(box[1], b[1] + y), max(box[2], b[2] + x), max(box[3], b[3] + y)]
        self.t.append(sprite(sp, tags + [tag(1)], 1))
        self.bounds[sp] = box
        return sp

    def motion(self, child, frames, fn, alpha=None, box=None, q=Q):
        """A sprite that moves `child` with fn(f) -> (angle deg, sx, sy, tx, ty), rotating
        and scaling about the child's origin. A frame writes a matrix only when a corner of
        the child moved by Q or more since the last one written (`box` overrides the child's
        bounds, so two sprites can share one schedule)."""
        x0, y0, x1, y1 = box or self.bounds[child]
        probes = [(x0, y0), (x1, y0), (x0, y1), (x1, y1)]
        def mat(f):
            ang, sx, sy, tx, ty = fn(f)
            r = math.radians(ang); c, s = math.cos(r), math.sin(r)
            return (c * sx, s * sx, -s * sy, c * sy, tx, ty)
        def apply(m, p):
            return (m[0] * p[0] + m[2] * p[1] + m[4], m[1] * p[0] + m[3] * p[1] + m[5])
        sp = self.new(); tags = []; last = None; last_a = None
        for f in range(frames):
            m = mat(f); a = round(alpha(f)) if alpha else None
            if last is None:
                flags = 0x06 | (0x08 if a is not None else 0)
                tags.append(tag(26, bytes([flags]) + U16(1) + U16(child) + affine(*m) + (cxform(a) if a is not None else b'')))
                last, last_a = m, a
            else:
                moved = max(math.hypot(*(u - v for u, v in zip(apply(m, p), apply(last, p)))) for p in probes)
                fade = a is not None and abs(a - last_a) >= 6
                if moved >= q or fade:
                    flags = 0x05 | (0x08 if fade else 0)
                    tags.append(tag(26, bytes([flags]) + U16(1) + affine(*m) + (cxform(a) if fade else b'')))
                    last = m
                    if fade: last_a = a
            tags.append(tag(1))
        self.t.append(sprite(sp, tags, frames))
        xs = [apply(mat(f), p)[0] for f in range(0, frames, 8) for p in probes]
        ys = [apply(mat(f), p)[1] for f in range(0, frames, 8) for p in probes]
        self.bounds[sp] = [min(xs), min(ys), max(xs), max(ys)]
        return sp


# ---------------------------------------------------------------- motion

def wave(f, period, phase=0.0):
    return math.sin(2 * math.pi * f / period + phase)


def breath(f):
    """0 (exhaled) .. 1 (inhaled); the inhale is a little quicker than the exhale."""
    x = (f % BREATH) / BREATH
    return 0.5 - 0.5 * math.cos(2 * math.pi * (x ** 1.25 if x < 1 else x))


def head_angle(f):
    return 2.4 * wave(f, SWAY) + 0.7 * wave(f, SWAY / 2, 1.1)


def head_xy(f):
    rise = (H - NECK[1]) * 0.014 * breath(f)  # the neck top rises with the chest
    return 1.0 * wave(f, SWAY, -0.4), -rise + 0.4 * wave(f, SWAY / 2, 2.0)


def follow(f, lag, gain, wind=0.0, wind_period=SWAY / 4, phase=0.0):
    """Angle relative to the head for hair that trails it: `gain` times how far the head
    turned during the last `lag` frames, back the other way, plus a little wind."""
    return gain * (head_angle(f - lag) - head_angle(f)) + wind * wave(f, wind_period, phase)


# ---------------------------------------------------------------- character

def eye_geometry(side):
    """Top and bottom contours of an eye in stage coordinates; side -1 left, +1 right."""
    cx, cy = 120 + side * 21, 166
    outer, inner = (-12.5, -2.5), (12.5, -5.0)
    def para(p0, pm, p1):
        # y = A x^2 + B x + C through three points.
        (x0, y0), (xm, ym), (x1, y1) = p0, pm, p1
        den = (x0 - xm) * (x0 - x1) * (xm - x1)
        A = (x1 * (ym - y0) + xm * (y0 - y1) + x0 * (y1 - ym)) / den
        B = (x1 * x1 * (y0 - ym) + xm * xm * (y1 - y0) + x0 * x0 * (ym - y1)) / den
        C = (xm * x1 * (xm - x1) * y0 + x1 * x0 * (x1 - x0) * ym + x0 * xm * (x0 - xm) * y1) / den
        return lambda x: A * x * x + B * x + C
    top = para(outer, (-1, -12.5), inner)
    bot = para(outer, (0, 11.5), inner)
    def g(x, y): return (cx - side * x, cy + y)  # left eye: outer corner on the left
    return cx, cy, outer, inner, top, bot, g


def eyes(mv):
    """Both eyes in one sprite with a BLINK-frame lid sequence."""
    whites, shades, irises, pupils, hi, lows, lashes = [], [], [], [], [], [], []
    lids = {}
    for side in (-1, 1):
        cx, cy, outer, inner, top, bot, g = eye_geometry(side)
        xs = [outer[0] + (inner[0] - outer[0]) * i / 10 for i in range(11)]
        pts = [g(outer[0], outer[1]) + (True,)] + [g(x, top(x)) for x in xs[1:-1]] + [g(inner[0], inner[1]) + (True,)]
        pts += [g(x, bot(x)) for x in reversed(xs[1:-1])]
        whites.append(smooth(pts))
        shades.append(strand([g(x, top(x) + 1.6) for x in xs[1:-1]], [0] + [2.6] * 7 + [0]))
        ix, iy = g(-0.5, 1.2)
        irises.append(ellipse(ix, iy, 7.6, 10.2))
        pupils.append(ellipse(ix, iy + 1.2, 3.6, 5.2))
        hi.append(ellipse(*g(2.6, -4.2), 2.8, 3.4))
        hi.append(ellipse(*g(-3.4, 6.4), 1.3, 1.3))
        lows.append(strand([g(x, bot(x) + 0.6) for x in (-6, -2, 3, 7)], [0, 1.0, 1.0, 0]))

        lashes.append(strand([g(-15.5, -1.0)] + [g(x, top(x) - 0.9) for x in xs[:-1]] + [g(inner[0] + 0.8, inner[1] - 0.4)],
                             [0, 2.2, 3.2, 3.6, 3.6, 3.4, 3.2, 3.0, 2.6, 2.0, 1.4, 0]))
        for c in (0.3, 0.55, 0.8, 1.0):
            sx = [outer[0] - 2.5 + (inner[0] - outer[0] + 5) * i / 12 for i in range(13)]
            def yl(x):
                x_ = min(max(x, outer[0]), inner[0])
                return top(x_) + c * (bot(x_) + 1.2 - top(x_))
            lid = [g(sx[0], -19) + (True,), g(sx[-1], -19) + (True,)] + [g(x, yl(x)) + ((True,) if x in (sx[0], sx[-1]) else ()) for x in reversed(sx)]
            wid = 1.8 if c == 1.0 else 2.6
            line = strand([g(outer[0] - 2.5, yl(outer[0]) + 0.6)] + [g(x, yl(x)) for x in xs] + [g(inner[0] + 0.6, yl(inner[0]))],
                          [0] + [wid * (0.7 + 0.3 * math.sin(math.pi * i / 10)) for i in range(11)] + [0])
            lids.setdefault(c, ([], []))
            lids[c][0].append(smooth(lid)); lids[c][1].append(line)
    iris_fill = lambda p: ('linear', [(0, (96, 52, 44, 255)), (120, (196, 120, 60, 255)), (255, (252, 206, 110, 255))],
                           path_bounds(p)[0] + 7.6, path_bounds(p)[1] + 10.2, 22, math.pi / 2)
    parts = [((255, 252, 250, 255), p) for p in whites] + [((214, 214, 236, 255), p) for p in shades]
    parts += [(iris_fill(p), p, (0.7, (92, 48, 40, 255))) for p in irises] + [((70, 34, 34, 255), p) for p in pupils]
    parts += [((255, 255, 255, 240), p) for p in hi] + [((130, 80, 90, 170), p) for p in lows] + [(LASH, p) for p in lashes]
    lid_ids = {c: mv.shape([(SKIN, p) for p in lid] + [(LASH, p) for p in line], NECK) for c, (lid, line) in lids.items()}
    seq = [0.0] * BLINK
    for start, pattern in ((54, (0.55, 1.0, 1.0, 0.8, 0.3)), (140, (0.55, 1.0, 0.8, 0.3)), (149, (0.55, 1.0, 1.0, 0.8, 0.55, 0.3))):
        for k, c in enumerate(pattern): seq[start + k] = c
    # The lids are the only thing in the blink sprite: open eyes are part of the face.
    tags, cur = [], 0.0
    for f in range(BLINK):
        c = seq[f]
        if c != cur:
            if cur: tags.append(tag(28, U16(1)))
            if c: tags.append(d.place(lid_ids[c], 1))
            cur = c
        tags.append(tag(1))
    sp = mv.new()
    mv.t.append(sprite(sp, tags, BLINK))
    mv.bounds[sp] = mv.bounds[lid_ids[1.0]]
    return parts, sp


def lock(center, widths, fill=HAIR, hi=None, dark=None):
    """Parts of a hair lock, optionally with a highlight streak and a dark streak that
    parts it from its neighbour."""
    parts = [(fill, strand(center, widths))]
    if dark:
        cl, w = dark
        cl = [(x - (widths[0] * 0.28 if i else widths[0] * 0.3), y) for i, (x, y) in enumerate(cl)]
        parts.append((HAIR_DARK, strand(cl, w)))
    if hi: parts.append((HAIR_HI, strand(*hi)))
    return parts


def hoshino():
    mv = Movie(); t = mv.t
    # ---- background: twilight sky and a few still stars, never redrawn on their own.
    # The sky is 97 solid bands 4 px high (10 device pixels): a gradient fill costs the
    # CPU renderer about as much as the whole character in every redrawn rectangle.
    stops = [(0, (34, 40, 98)), (110, (104, 96, 170)), (190, (206, 150, 186)), (255, (250, 196, 178))]
    def sky_at(u):
        for (r0, c0), (r1, c1) in zip(stops, stops[1:]):
            if u * 255 <= r1:
                k = (u * 255 - r0) / (r1 - r0)
                return tuple(round(a + (b - a) * k) for a, b in zip(c0, c1)) + (255,)
    n = 97
    sky = mv.shape([(sky_at((i + .5) / n), d.box(0, i * H / n, W, (i + 1) * H / n)) for i in range(n)])

    rnd = random.Random(31)
    stars = []
    while len(stars) < 22:
        x, y = rnd.uniform(6, W - 6), rnd.uniform(6, 150)
        if 60 < x < 180 and y > 70: continue
        stars.append(d.circle(x, y, rnd.choice((0.6, 0.8, 1.1)), 6))
    star_shape = mv.shape([((255, 250, 236, 190), p) for p in stars])
    places = [d.place(sky, 1), d.place(star_shape, 2)]

    # ---- light motes: small soft dots that rise slowly and fade, each its own sprite. They
    # move by 2 device pixels at a time, so most frames leave them alone.
    mote = mv.shape([(('radial', [(0, (255, 248, 220, 255)), (90, (255, 236, 200, 160)), (255, (255, 230, 200, 0))],
                       0, 0, 12), d.circle(0, 0, 6, 8))])
    for k, (x0, period, scale, phase) in enumerate(((24, 420, 0.8, 0.0), (214, 480, 1.0, 0.45), (196, 360, 0.6, 0.15),
                                                     (14, 450, 0.6, 0.7))):
        def fn(f, x0=x0, period=period, scale=scale, phase=phase):
            u = (f / period + phase) % 1
            return (0, scale, scale, x0 + 7 * math.sin(2 * math.pi * (u * 2 + phase)), 372 - 320 * u)
        def al(f, period=period, phase=phase):
            u = (f / period + phase) % 1
            return 256 * min(1, u / 0.15, (1 - u) / 0.3)
        places.append(d.place(mv.motion(mote, period, fn, al, q=0.8), 4 + k))

    # ---- back hair (behind the body): one shape that trails the head around the crown.
    tip = [(78, 196), (72, 226), (70, 254), (74, 272)]
    back = mv.shape([(HAIR_DARK, smooth([(120, 84), (158, 88), (180, 112), (188, 150), (186, 200), (184, 236), (180, 268),
                                          (60, 268), (56, 236), (54, 200), (52, 150), (60, 112), (82, 88)])),
                     (HAIR_DARK, strand(tip, [26, 24, 16, 0])), (HAIR_DARK, strand(mirror(tip), [26, 24, 16, 0]))],
                    (120, 100))
    crown_pivot = (120 - NECK[0], 100 - NECK[1])
    back_m = mv.motion(back, SWAY, lambda f: (follow(f, 12, 0.8, 0.5, SWAY / 3), 1, 1, *crown_pivot))
    head_back = mv.group([(back_m, 0, 0)])

    def head_fn(f):
        x, y = head_xy(f)
        return head_angle(f), 1, 1, NECK[0] + x, NECK[1] + y
    head_back_at = len(places); places.append(None)

    # ---- body: breathes by scaling up from the bottom edge.
    torso = smooth([(106, 226, True), (84, 230), (52, 238), (32, 254), (22, 296), (16, 388, True), (224, 388, True),
                    (218, 296), (208, 254), (188, 238), (156, 230), (134, 226, True)])
    neck = smooth([(109, 170, True), (131, 170, True), (131, 208), (134, 232, True), (106, 232, True), (109, 208)])
    arm = [(36, 262), (44, 300), (48, 340), (50, 388)]
    chest = [(84, 290), (100, 298), (120, 300)]
    flap = [(106, 225, True), (120, 241, True), (114, 259), (94, 265), (80, 253), (86, 237)]
    fold = [(84, 249), (96, 259), (110, 255)]
    loop = [(120, 243, True), (104, 235), (101, 249), (108, 253)]
    tail = [(117, 245, True), (110, 269, True), (115, 266), (119, 271, True)]
    navy = (0.6, (40, 40, 92, 255))
    # The arms and the lower torso stay still. Breathing lifts a copy of the top of the
    # torso (shoulders, neck, collar), a little inside the arms and with no outline, so its
    # lower edge vanishes into the same colour and only a strip across the shoulders is
    # redrawn.
    lower = mv.shape([(DRESS, torso), (DRESS_SHADE, strand(arm, [0, 2.4, 2.0, 1.6])),
                      (DRESS_SHADE, strand(mirror(arm), [0, 2.4, 2.0, 1.6]))])
    places.append(d.place(lower, 29))
    upper = smooth([(106, 226, True), (84, 230), (52, 238), (33.5, 255), (26, 290), (27, 306, True), (213, 306, True),
                    (214, 290), (206.5, 255), (188, 238), (156, 230), (134, 226, True)])
    body = mv.shape([
        (SKIN, neck, (0.7, SKIN_LINE)),
        (SKIN_SHADE, smooth([(106, 227, True), (120, 219), (134, 227, True), (134, 233, True), (106, 233, True)])),
        (DRESS, upper),
        (DRESS_SHADE, strand(chest, [0, 1.6, 0])), (DRESS_SHADE, strand(mirror(chest), [0, 1.6, 0])),
        (COLLAR, smooth(flap), (0.7, (176, 160, 184, 255))), (COLLAR, smooth(mirror(flap)), (0.7, (176, 160, 184, 255))),
        (COLLAR_SHADE, strand(fold, [0, 2.4, 0])), (COLLAR_SHADE, strand(mirror(fold), [0, 2.4, 0])),
        (RIBBON, smooth(loop), navy), (RIBBON, smooth(mirror(loop)), navy),
        (RIBBON, smooth(tail), navy), (RIBBON, smooth(mirror(tail)), navy),
        ((96, 100, 176, 255), ellipse(120, 243, 4, 3.6), navy)], (120, H))
    places.append(d.place(mv.motion(body, BREATH, lambda f: (0, 1, 1 + 0.014 * breath(f), 120, H)), 30))

    # ---- head (front). Everything is relative to the neck pivot. The face, open eyes and
    # crown are one shape; the moving hair is six more, so a head move touches few objects.
    eye_parts, lids = eyes(mv)
    face_parts = [
        (SKIN_SHADE, smooth([(108, 192, True), (120, 202), (132, 192, True), (132, 206), (120, 216), (108, 206)])),
        (SKIN, smooth([(80, 118), (79, 152), (82, 176), (92, 194), (110, 204), (120, 207, True), (130, 204),
                       (148, 194), (158, 176), (161, 152), (160, 118), (140, 96), (100, 96)]), (0.8, SKIN_LINE))]
    face_parts += [(('radial', [(0, (255, 140, 150, 130)), (255, (255, 140, 150, 0))], x, 183, 26), ellipse(x, 183, 10, 5))
                   for x in (95, 145)]
    face_parts += [((196, 92, 104, 255), smooth([(114.5, 191.5, True), (120, 193), (125.5, 191.5, True), (122.5, 196.5), (117.5, 196.5)])),
                   ((206, 150, 140, 255), strand([(121.5, 178), (120.5, 181.5), (119, 183)], [0, 1.1, 0]))]
    face_parts += eye_parts
    face_parts += [(HAIR, smooth([(77, 146), (75, 118), (86, 94), (104, 84), (120, 82), (136, 84), (154, 94), (165, 118),
                                  (163, 146), (156, 132), (120, 128), (84, 132)]), (0.6, HAIR_LINE)),
                   (HAIR_HI, strand([(88, 108), (96, 100), (106, 95)], [0, 2.6, 0])),
                   (HAIR_HI, strand([(112, 93), (121, 92), (130, 93)], [0, 2.8, 0])),
                   (HAIR_HI, strand([(136, 95), (145, 100), (152, 107)], [0, 2.6, 0]))]
    head_items = [(mv.shape(face_parts, NECK), 0, 0), (lids, 0, 0)]
    # Bangs: seven locks in three clumps rooted along the hairline, each clump trailing the
    # head with its own lag. Brows show through them, as drawn in anime.
    bangs = [((90, 106), (80, 154), -4, 24), ((100, 100), (94, 146), -3, 24), ((111, 98), (106, 152), -1, 24),
             ((122, 98), (121, 144), 0, 22), ((132, 98), (136, 153), 2, 24), ((142, 100), (148, 145), 3, 24),
             ((151, 106), (160, 154), 4, 24)]
    clumps = ((0, 1), (2, 3, 4), (5, 6))
    for k, members in enumerate(clumps):
        parts = []
        for i in members:
            (rx, ry), (tx, ty), bend, w = bangs[i]
            mx, my = (rx + tx) / 2 + bend, (ry + ty) / 2
            c = [(rx, ry), (mx - bend * 0.3, my - 10), (mx, my + 6), (tx, ty)]
            parts += lock(c, [w, w * 0.85, w * 0.55, 0], dark=(c[1:], [0, 1.6, 0]),
                          hi=([(rx + 2, ry + 10), (mx, my - 4), (mx + bend * 0.2, my + 6)], [0, 2.2, 0]))
        piv = (sum(bangs[i][0][0] for i in members) / len(members), min(bangs[i][0][1] for i in members))
        cid = mv.shape(parts, piv)
        head_items.append((mv.motion(cid, SWAY, lambda f, k=k, p=piv: (follow(f, 5 + 2 * k, 2.0, 1.0, SWAY / 4, k * 1.1), 1, 1,
                                                                        p[0] - NECK[0], p[1] - NECK[1])), 0, 0))
    brow = [(88, 147), (99, 142.5), (111, 144.5)]
    head_items.append((mv.shape([((60, 44, 80, 150), strand(brow, [0, 2.0, 0])),
                                 ((60, 44, 80, 150), strand(mirror(brow), [0, 2.0, 0]))], NECK), 0, 0))
    # Side locks: long, from the temples over the shoulders, with a thinner strand on the
    # cheek. The right one carries a star pin.
    side = [(88, 114), (79, 140), (72, 172), (70, 208), (72, 240), (77, 268), (84, 292)]
    side_w = [20, 21, 19, 17, 13, 8, 0]
    cheek = [(90, 118), (88, 146), (88, 170), (92, 190)]
    star = []
    for i in range(10):
        r = 5.5 if i % 2 == 0 else 2.4
        a = math.pi * i / 5 - math.pi / 2
        star.append((157 + r * math.cos(a), 118 + r * math.sin(a), True))
    for s, pts in ((-1, side), (1, mirror(side))):
        piv = pts[0]
        ch = cheek if s < 0 else mirror(cheek)
        hl = [(pts[1][0] + 2 * s, pts[1][1]), (pts[2][0] + 3 * s, pts[2][1]), (pts[3][0] + 3 * s, pts[3][1]), (pts[4][0] + 2 * s, pts[4][1])]
        parts = lock(ch, [9, 8, 5, 0]) + lock(pts, side_w, hi=(hl, [0, 2.4, 2.4, 0]))
        if s > 0: parts.append(((255, 222, 120, 255), smooth(star), (0.6, (186, 130, 60, 255))))
        cid = mv.shape(parts, piv)
        head_items.append((mv.motion(cid, SWAY, lambda f, s=s, p=piv: (0.9 * follow(f, 14, 1.0, 1.1, SWAY / 4, 2.0 + s * 0.6) - 0.55 * head_angle(f), 1, 1,
                                                                        p[0] - NECK[0], p[1] - NECK[1])), 0, 0))
    # The strand on top: the most lag and the widest swing.
    ahoge = mv.shape(lock([(118, 88), (120, 72), (128, 62), (138, 62), (141, 67)], [6, 5, 3.5, 2, 0]), (118, 88))
    head_items.append((mv.motion(ahoge, SWAY, lambda f: (follow(f, 10, 3.0, 5.0, SWAY / 4, 0.5), 1, 1,
                                                          118 - NECK[0], 88 - NECK[1])), 0, 0))
    head_front = mv.group(head_items)
    # Back and front of the head share one schedule, so they never part.
    b0, b1 = mv.bounds[head_back], mv.bounds[head_front]
    box = [min(b0[0], b1[0]), min(b0[1], b1[1]), max(b0[2], b1[2]), max(b0[3], b1[3])]
    places[head_back_at] = d.place(mv.motion(head_back, SWAY, head_fn, box=box), 20)
    places.append(d.place(mv.motion(head_front, SWAY, head_fn, box=box), 40))
    t += places
    t.append(tag(1))
    return t


def build(movie):
    return movie(FPS, 1, hoshino(), (34, 40, 98))
