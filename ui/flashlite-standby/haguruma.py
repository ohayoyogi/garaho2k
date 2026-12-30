# SPDX-License-Identifier: MIT
"""haguruma: an original standby (待受) clockwork, drawn from code.

A skeleton clock in front of an open movement: brass wheels and steel pinions mesh and turn
across the whole screen, an escape wheel drives a pallet fork and a swinging balance, a fly
spins, and two small discs show the moon phase and day or night.

Flash 4, 24 fps. Every frame one DoAction reads the clock with fscommand2 and turns the
parts with setProperty(_rotation): the second hand sweeps (whole seconds plus the frames
counted since the seconds value last changed, divided by the frames the last whole second
took), and every wheel is an affine function of that time, theta = omega * t + c, with
omega and c from its mesh, so the train is locked to the clock and the teeth stay engaged.

The phone renderer redraws only the rectangles of objects that changed, and a fill costs
about its bounding box inside each such rectangle. So:
- a wheel takes the time t rounded down to its update interval: 1 frame, or 3 * 2^k frames,
  the longest in which its rim moves about a device pixel (0.4 stage px at 2.5x). The same
  angle comes back on the frames between, and wheels that mesh at the same rim speed
  update on the same frames, so their rectangles merge. Only the second hand, the balance,
  the fork, the escape wheel and the fly train change every frame; the big wheels behind
  the calendar move every 1 to 32 seconds, on frames shifted off the busy ones.
- all parts on one arbor are one character (draw.layered_shape), so a turn is one object;
- the balance rim is a still ring and only its arms swing;
- rings are drawn as sectors and far-apart marks get separate fills, so no fill's bounding
  box covers an empty middle; the plate is the background colour; there are no gradients,
  strokes or masks.
"""
import math
from swfgen.core import U16, tag, sprite
from swfgen.avm1 import Assembler
from swfgen import draw as d
from hoshino import smooth, strand

W, H = 240, 388
FPS = 24
ROTATION = 10
Q = 0.4                 # rim movement (stage px) worth a new angle: a device pixel at 2.5x
DIAL = (120, 292)       # main dial centre; the calendar covers y 60..233, the softkeys y 357..
DIAL_R = 56
SWING = 150             # balance amplitude (degrees)

# Palette
PLATE = (24, 28, 36, 255)
BRASS = (204, 166, 88)
BRASS_HI = (240, 212, 140)
BRASS_LO = (150, 116, 56)
STEEL = (176, 184, 196)
STEEL_HI = (226, 232, 240)
STEEL_LO = (104, 112, 126)
RUBY = (196, 36, 70, 255)
RUBY_HI = (255, 150, 170, 255)
BLUE = (52, 86, 176, 255)
IVORY = (248, 242, 224, 255)
INK = (12, 14, 20, 255)
RING = (16, 20, 32, 255)
GOLD = (214, 178, 96, 255)


def tone(c, k=1.0, a=255):
    return tuple(min(255, round(v * k)) for v in c[:3]) + (a,)


def polar(cx, cy, r, a):
    return cx + r * math.cos(a), cy + r * math.sin(a)


# ---------------------------------------------------------------- gear outlines

def gear_outline(N, m, kind='wheel'):
    """A toothed outline about (0, 0), tooth 0 centred on the +x axis. Wheel teeth taper to
    a round tip; pinion leaves are narrower with deep gaps, as in clockwork. Tooth widths
    leave room for the mate's tip at the root, so meshing pairs never overlap."""
    r = N * m / 2; p = math.pi * m
    if kind == 'pinion':
        ra, rf = r + 0.85 * m, r - 1.35 * m
        hw = (0.18 * p, 0.18 * p, 0.14 * p)
    else:
        ra, rf = r + 1.0 * m, r - 1.25 * m
        hw = (0.28 * p, 0.21 * p, 0.11 * p)
    pa = 2 * math.pi / N
    segs = []
    start = None
    for k in range(N):
        a = k * pa
        b0, b1, b2 = hw[0] / rf, hw[1] / r, hw[2] / ra
        pts = [polar(0, 0, rf, a - b0), polar(0, 0, r, a - b1), polar(0, 0, ra, a - b2)]
        if start is None:
            start = pts[0]
        else:
            segs.append(('L',) + pts[0])
        segs.append(('L',) + pts[1]); segs.append(('L',) + pts[2])
        segs.append(('Q',) + polar(0, 0, ra / math.cos(b2), a) + polar(0, 0, ra, a + b2))
        segs.append(('L',) + polar(0, 0, r, a + b1))
        segs.append(('L',) + polar(0, 0, rf, a + b0))
        span = pa - 2 * b0
        nxt = polar(0, 0, rf, a + pa - b0)
        segs.append(('Q',) + polar(0, 0, rf / math.cos(span / 2), a + pa / 2) + nxt)
    return start, segs, (r, ra, rf)


def escape_outline(N, r_tip, r_root):
    """Ratchet-like escape teeth leaning clockwise (the way the wheel turns)."""
    pa = 2 * math.pi / N
    pts = []
    for k in range(N):
        a = k * pa
        pts += [polar(0, 0, r_root, a - 0.45 * pa), polar(0, 0, r_root + 1.2, a - 0.30 * pa),
                polar(0, 0, r_tip, a + 0.12 * pa), polar(0, 0, r_tip - 1.6, a + 0.22 * pa),
                polar(0, 0, r_root + 0.6, a + 0.05 * pa)]
    return d.polygon(pts)


def windows(rh, rr, spokes, w, twist=0.0, a0=0.0, steps=6):
    """Openings between `spokes` arms of half width w from the hub (rh) to the rim (rr);
    `twist` bends the arms (radians from hub to rim)."""
    out = []
    def centre(k, rho):
        return a0 + 2 * math.pi * k / spokes + twist * (rho - rh) / (rr - rh)
    def half(rho):
        return math.asin(min(0.95, w / rho))
    for k in range(spokes):
        pts = []
        radii = [rh + (rr - rh) * i / steps for i in range(steps + 1)]
        # outer arc
        a_from, a_to = centre(k, rr) + half(rr), centre(k + 1, rr) - half(rr)
        for i in range(steps + 1):
            pts.append(polar(0, 0, rr, a_from + (a_to - a_from) * i / steps))
        for rho in reversed(radii[1:-1]):
            pts.append(polar(0, 0, rho, centre(k + 1, rho) - half(rho)))
        a_from, a_to = centre(k + 1, rh) - half(rh), centre(k, rh) + half(rh)
        n = max(2, steps // 2)
        for i in range(n + 1):
            pts.append(polar(0, 0, rh, a_from + (a_to - a_from) * i / n))
        for rho in radii[1:-1]:
            pts.append(polar(0, 0, rho, centre(k, rho) + half(rho)))
        out.append(smooth(pts))
    return out


def moved(path, dx, dy):
    (sx, sy), segs = path
    return (sx + dx, sy + dy), [(sg[0],) + tuple(v + (dx if i % 2 == 0 else dy) for i, v in enumerate(sg[1:])) for sg in segs]


def band(r0, r1, cx=0, cy=0, n=8, a0=0.0, a1=2 * math.pi):
    """A ring as n separate sectors. The renderer's cost for a fill follows its bounding
    box, so a whole ring would cost as much as a disc; sectors only cost along the ring."""
    out = []
    for i in range(n):
        b0, b1 = a0 + (a1 - a0) * i / n, a0 + (a1 - a0) * (i + 1) / n
        k = (b1 - b0) / 2
        start = polar(cx, cy, r1, b0)
        segs = [('Q',) + polar(cx, cy, r1 / math.cos(k), (b0 + b1) / 2) + polar(cx, cy, r1, b1),
                ('L',) + polar(cx, cy, r0, b1),
                ('Q',) + polar(cx, cy, r0 / math.cos(k), (b0 + b1) / 2) + polar(cx, cy, r0, b0),
                ('L',) + start]
        out.append((start, segs))
    return out


def annulus(r0, r1, cx=0, cy=0, n=12):
    return [d.circle(cx, cy, r1, n), d.circle(cx, cy, r0, n)]


# ---------------------------------------------------------------- movie building

def _box(path):
    (sx, sy), segs = path
    xs, ys = [sx], [sy]
    for sg in segs:
        xs += sg[1::2]; ys += sg[2::2]
    return min(xs), min(ys), max(xs), max(ys)


def _overlap(a, b):
    ba, bb = [_box(p) for p in a], [_box(p) for p in b]
    return any(p[0] < q[2] and q[0] < p[2] and p[1] < q[3] and q[1] < p[3] for p in ba for q in bb)


def _clusters(paths, cell=48):
    """Paths grouped so that overlapping ones share a fill (an inner path cuts a hole), and
    the rest are bucketed by a grid: each fill then has a compact bounding box without
    turning dozens of small marks into dozens of fills."""
    hit = lambda p, q: p[0] < q[2] and q[0] < p[2] and p[1] < q[3] and q[1] < p[3]
    groups = []
    for p in paths:
        b = _box(p)
        joined = [g for g in groups if any(hit(b, gb) for gb in g[1])]
        g = ([p], [b])
        for o in joined:
            groups.remove(o); g = (o[0] + g[0], o[1] + g[1])
        groups.append(g)
    cells = {}
    for ps, bs in groups:
        x = (min(b[0] for b in bs) + max(b[2] for b in bs)) / 2
        y = (min(b[1] for b in bs) + max(b[3] for b in bs)) / 2
        cells.setdefault((int(x // cell), int(y // cell)), []).extend(ps)
    return list(cells.values())


class Movie:
    def __init__(self):
        self.t, self.cid = [], 1

    def new(self):
        self.cid += 1; return self.cid - 1

    def shape(self, layers):
        """layers: [(rgba, [paths])], each layer drawn over the last; paths of one layer
        share a fill, so an inner path cuts a hole. Consecutive layers of one colour whose
        paths do not overlap are joined, then regrouped by place (see _clusters)."""
        merged = []
        for c, paths in layers:
            if not paths: continue
            if merged and merged[-1][0] == c and not _overlap(merged[-1][1], paths):
                merged[-1] = (c, merged[-1][1] + list(paths))
            else:
                merged.append((c, list(paths)))
        # Then split every layer into clusters of overlapping paths (holes need one fill):
        # far-apart pieces get fills of their own with small bounding boxes.
        layers = [(c, cl) for c, paths in merged for cl in _clusters(paths)]
        cid = self.new()
        self.t.append(d.layered_shape(cid, [([d.solid(c)], [], [(1, 0, p) for p in paths]) for c, paths in layers]))
        return cid

    def clip(self, shape_id):
        sp = self.new(); self.t.append(sprite(sp, [d.place(shape_id, 1), tag(1)], 1)); return sp


# ---------------------------------------------------------------- the train

class Part:
    """One rotating character: a wheel, a pinion, an escape wheel or a fly."""
    def __init__(self, arbor, kind, N=0, m=0, z=0):
        self.arbor, self.kind, self.N, self.m, self.z = arbor, kind, N, m, z

    @property
    def r(self): return self.N * self.m / 2


class Arbor:
    def __init__(self, name, x, y, omega, c=0.0, k=1.0):
        self.name, self.x, self.y, self.omega, self.c, self.k = name, x, y, omega, c, k
        self.parts = {}


def build_train():
    """Arbors with positions, angular speeds (degrees per second, clockwise positive) and
    phase offsets. Each mesh puts the child at the sum of the pitch radii along `phi` from
    the parent, turns it the other way at omega * N_parent / N_child, and phases it so a
    tooth of the parent at phi sits in a gap of the child."""
    arbors = {}
    def arbor(name, x, y, omega, c=0.0, k=1.0):
        a = Arbor(name, x, y, omega, c, k); arbors[name] = a; return a
    def part(a, key, kind, N, m, z):
        a.parts[key] = Part(a, kind, N, m, z); return a.parts[key]
    meshes = []
    def mesh(pa, pkey, name, ckey, ckind, N, m, z, phi, k=1.0):
        parent = pa.parts[pkey]
        assert abs(parent.m - m) < 1e-9, 'meshing gears need the same module'
        dist = parent.r + N * m / 2
        x, y = polar(pa.x, pa.y, dist, math.radians(phi))
        omega = -pa.omega * parent.N / N
        c = -(pa.c - phi) * parent.N / N + phi + 180 - 180 / N
        a = arbors.get(name) or arbor(name, x, y, omega, c, k)
        part(a, ckey, ckind, N, m, z)
        meshes.append((parent, a.parts[ckey], phi))
        return a
    def add(a, key, kind, N, m, z):
        return part(a, key, kind, N, m, z)

    # Fourth wheel: behind the dial centre, turning with the second hand, once a minute.
    F = arbor('F', DIAL[0], DIAL[1], 6.0)
    add(F, 'w', 'wheel', 60, 1.2, 20)
    # Upward, the wheels slow down towards the mainspring barrel (behind the calendar).
    U = mesh(F, 'w', 'U', 'w', 'wheel', 40, 1.2, 20, -90, 0.9)
    add(U, 'p', 'pinion', 10, 1.4, 14)
    M = mesh(U, 'p', 'M', 'w', 'wheel', 36, 1.4, 14, -150, 0.82)
    add(M, 'p', 'pinion', 10, 1.4, 13)
    V = mesh(M, 'p', 'V', 'w', 'wheel', 72, 1.4, 12, -80, 0.74)
    add(V, 'p', 'pinion', 12, 1.4, 11)
    Wh = mesh(V, 'p', 'W', 'w', 'wheel', 64, 1.4, 10, -30, 0.72)
    add(Wh, 'p', 'pinion', 10, 1.6, 9)
    mesh(Wh, 'p', 'B', 'w', 'barrel', 80, 1.6, 6, -120, 0.7)
    # Side wheels that fill the corners.
    mesh(Wh, 'w', 'R', 'w', 'wheel', 26, 1.4, 10, 80, 0.74)
    mesh(V, 'w', 'K', 'w', 'wheel', 30, 1.4, 12, 180, 0.72)
    mesh(Wh, 'w', 'T', 'w', 'wheel', 32, 1.4, 10, 20, 0.72)
    mesh(arbors['B'], 'w', 'L', 'w', 'wheel', 24, 1.6, 6, 200, 0.68)
    mesh(arbors['B'], 'w', 'Z', 'w', 'wheel', 28, 1.6, 6, -12, 0.68)
    # Right: an intermediate wheel to the escapement.
    X = mesh(F, 'w', 'X', 'w', 'wheel', 30, 1.2, 22, -30)
    E = mesh(X, 'w', 'E', 'p', 'pinion', 12, 1.2, 23, 16)
    add(E, 'e', 'escape', 15, 0, 24)
    # Left: a step-up train to a spinning fly.
    Y = mesh(F, 'w', 'Y', 'w', 'wheel', 30, 1.2, 22, 210)
    add(Y, 'w2', 'wheel', 40, 0.9, 25)
    G = mesh(Y, 'w2', 'G', 'p', 'pinion', 8, 0.9, 25, -150)
    add(G, 'w', 'wheel', 30, 0.8, 26)
    Hh = mesh(G, 'w', 'H', 'p', 'pinion', 6, 0.8, 26, 200)
    add(Hh, 'f', 'fly', 0, 0, 27)
    return arbors, meshes


ARBORS, MESHES = build_train()


def escape_hz():
    """Balance frequency: one swing there and back per escape tooth."""
    return ARBORS['E'].omega / 360 * 15


# ---------------------------------------------------------------- drawing parts

def wheel_layers(p, k):
    start, segs, (r, ra, rf) = gear_outline(p.N, p.m, 'pinion' if p.kind == 'pinion' else 'wheel')
    outline = (start, segs)
    if p.kind == 'pinion':
        return [(tone(STEEL, k), [outline]), (tone(STEEL_LO, k), [d.circle(0, 0, min(2.2, rf * 0.45), 8)])]
    rim = max(2.2, 0.08 * r)
    rr = rf - rim
    hub = max(4.5, 0.2 * r)
    spokes = 4 if r < 22 else 5 if r < 40 else 6
    w = max(1.2, 0.045 * r)
    twist = 0.0 if r < 18 else 0.35
    holes = windows(hub, rr, spokes, w, twist, a0=0.3 * p.N) if rr - hub > 4 else []
    # Three fills: each is replayed wherever the wheel is redrawn. Light rings at the rim
    # and the hub, a dark ring inside the rim and the arbor hole.
    # One fill spans the wheel; the hub details are small.
    return [(tone(BRASS, k), [outline] + holes),
            (tone(BRASS_HI, k), annulus(hub - 2.0, hub - 1.1, n=8)),
            (tone(BRASS_LO, k), [d.circle(0, 0, 1.6, 8)])]


def barrel_layers(p, k):
    """The mainspring barrel: a toothed drum with a closed, engraved cover."""
    start, segs, (r, ra, rf) = gear_outline(p.N, p.m)
    rings = []
    for rr in (rf - 5, rf - 12, rf - 19):
        rings += band(rr - 0.6, rr + 0.6, n=12)
    return [(tone(BRASS, k), [(start, segs)]),
            (tone(BRASS_LO, k), [d.circle(0, 0, rf - 2.4, 16)]), (tone(BRASS, k * 0.92), rings)]


def ratchet(cx, cy, k):
    """The still ratchet wheel on the barrel arbor, its click and the click spring."""
    pts = []
    n, r1, r0 = 24, 26, 22.5
    for i in range(n):
        a = 2 * math.pi * i / n
        pts += [polar(cx, cy, r0, a), polar(cx, cy, r1, a + 2 * math.pi / n * 0.85)]
    teeth = d.polygon(pts)
    spokes = [moved(p, cx, cy) for p in windows(7, 18, 3, 2.4, 0.0, 0.5)]
    click = smooth([(cx + 30, cy - 10, True), (cx + 25.5, cy - 4.5, True), (cx + 33, cy - 3), (cx + 36, cy - 9)])
    return [(tone(STEEL_LO, k), [d.circle(cx, cy, r1 + 1.0, 16)]), (tone(STEEL, k), [teeth] + spokes),
            (tone(STEEL_HI, k), annulus(r0 - 2.2, r0 - 1.4, cx, cy, 16)),
            (tone(STEEL, k), [click]), ((40, 44, 54, 255), [d.circle(cx + 33.5, cy - 7, 1.0, 6)])] + \
        screw(cx, cy, 0.7, 4.2)


def escape_layers(k):
    rt, rr = 15.5, 11.0
    return [(tone(STEEL, k), [escape_outline(15, rt, rr)] + windows(3.6, rr - 1.6, 4, 1.0, 0.0, 0.4)),
            (tone(STEEL_HI, k), annulus(rr - 1.6, rr - 0.8, n=12)),
            (tone(STEEL_LO, k), [d.circle(0, 0, 2.0, 8)])]


def fly_layers(k):
    """Two thin blades on a rod: the air brake of a striking train."""
    blades = [d.polygon([(-11, -3.0), (-4, -2.2), (-4, 2.2), (-11, 3.0)]), d.polygon([(11, -3.0), (4, -2.2), (4, 2.2), (11, 3.0)])]
    return [(tone(STEEL_LO, k), [d.box(-10, -0.9, 10, 0.9)]),
            (tone(STEEL, k), blades),
            (tone(STEEL_HI, k), [d.box(-10.6, -2.6, -9.6, 2.6), d.box(9.6, -2.6, 10.6, 2.6)]),
            (tone(BRASS, k), [d.circle(0, 0, 2.2, 8)])]


BAL_R = (17.5, 21.0)


def balance_rim(cx, cy):
    """The balance rim is a plain ring, the same at any angle, so it is drawn once as a
    still shape; only the arms, roller and impulse pin swing (a much smaller object)."""
    r0, r1 = BAL_R
    return [(tone(BRASS), band(r0, r1, cx, cy, 12)), (tone(BRASS_HI), band(r1 - 1.2, r1 - 0.5, cx, cy, 12)),
            (tone(BRASS_LO), band(r0, r0 + 0.7, cx, cy, 12))]


def balance_layers():
    r0, r1 = BAL_R
    arm = [strand([(-r0 - 0.6, 0), (-9, -3.5), (0, 0), (9, 3.5), (r0 + 0.6, 0)], [3.2, 2.4, 3.6, 2.4, 3.2])]
    weights = [d.polygon([polar(0, 0, r0 + 0.4, a + da) for da in (-0.16, 0.16)] +
                         [polar(0, 0, r0 - 2.0, a + da) for da in (0.12, -0.12)]) for a in (0, math.pi)]
    roller = [d.circle(0, 0, 4.2, 8)]
    pin = [d.box(-0.9, -4.6, 0.9, -2.4)]
    return [(tone(BRASS), arm), (tone(BRASS_HI), weights), (tone(STEEL), roller), (RUBY, pin),
            (tone(STEEL_LO), [d.circle(0, 0, 1.4, 6)])]


def fork_layers():
    """Pallet fork about its pivot: two arms up to the escape wheel (24 px above) with ruby
    pallets between its teeth, and a lever down to the balance roller ending in horns."""
    arms = strand([(-9.6, -10.4), (-6, -5.5), (0, 0), (6, -5.5), (9.6, -10.4)], [2.0, 2.6, 4.2, 2.6, 2.0])
    lever = strand([(0, 0), (0, 14), (0, 27)], [4.4, 2.8, 2.2])
    horns = d.polygon([(-2.8, 26), (2.8, 26), (2.8, 32), (1.5, 32), (1.0, 29.2), (-1.0, 29.2), (-1.5, 32), (-2.8, 32)])
    pallets = []
    for sx in (-1, 1):
        cx, cy = 8.9 * sx, -11.6
        ux, uy = (cx - 0) / math.hypot(cx, cy + 24), (cy + 24) / math.hypot(cx, cy + 24)  # towards the escape centre
        ux, uy = -ux, -uy
        px, py = -uy, ux
        pallets.append(d.polygon([(cx + ux * 2.2 + px * 1.0, cy + uy * 2.2 + py * 1.0), (cx + ux * 2.2 - px * 1.0, cy + uy * 2.2 - py * 1.0),
                                  (cx - ux * 1.6 - px * 1.0, cy - uy * 1.6 - py * 1.0), (cx - ux * 1.6 + px * 1.0, cy - uy * 1.6 + py * 1.0)]))
    return [(tone(STEEL), [arms, lever, horns]), (tone(STEEL_HI), [strand([(0, 2), (0, 14), (0, 25)], [1.2, 0.8, 0.6])]),
            (RUBY, pallets), (tone(STEEL_HI), [d.circle(0, 0, 2.2, 8)]), (tone(STEEL_LO), [d.circle(0, 0, 1.0, 6)])]


# ---------------------------------------------------------------- static scenery

def jewel(x, y, s=1.0):
    return [((150, 140, 120, 255), [d.circle(x, y, 3.6 * s, 8)]), (RUBY, [d.circle(x, y, 2.6 * s, 8)]),
            (RUBY_HI, [d.circle(x - 0.8 * s, y - 0.8 * s, 0.8 * s, 6)])]


def screw(x, y, a=0.6, r=3.2):
    c, s = math.cos(a), math.sin(a)
    slot = d.polygon([(x - c * r + s * 0.6, y - s * r - c * 0.6), (x + c * r + s * 0.6, y + s * r - c * 0.6),
                      (x + c * r - s * 0.6, y + s * r + c * 0.6), (x - c * r - s * 0.6, y - s * r + c * 0.6)])
    return [((20, 24, 34, 255), [d.circle(x, y, r + 0.8, 8)]), (BLUE, [d.circle(x, y, r, 8)]),
            ((110, 150, 230, 255), [d.circle(x - r * 0.35, y - r * 0.35, r * 0.35, 6)]), ((18, 30, 70, 255), [slot])]


def stadium(p0, p1, r):
    """A bar with round ends from p0 to p1."""
    (x0, y0), (x1, y1) = p0, p1
    a = math.atan2(y1 - y0, x1 - x0)
    pts = []
    for i in range(9):
        pts.append(polar(x1, y1, r, a - math.pi / 2 + math.pi * i / 8))
    for i in range(9):
        pts.append(polar(x0, y0, r, a + math.pi / 2 + math.pi * i / 8))
    return d.polygon(pts)


def bridge(points, r, k=1.0):
    """A flat steel bridge through `points`: a dark edge, a light bevel (anglage) on the
    upper left and a flat brushed face."""
    segs = list(zip(points, points[1:]))
    sh = lambda p, dx, dy: [(x + dx, y + dy) for x, y in p]
    out = []
    # One layer per bar: overlapping paths in one layer would cut holes at the joints.
    # Three layers, not more: every layer is drawn over the whole bar.
    for col, dx, dy, dr in ((tone((50, 56, 68), k), 0.6, 0.9, 0), (tone((196, 204, 216), k), -0.3, -0.4, 0.4),
                            (tone((128, 136, 150), k), 0.2, 0.3, 1.5)):
        out += [(col, [stadium(*sh(s_, dx, dy), r - dr)]) for s_ in segs]
    return out


def chapter_ring(mv):
    cx, cy = DIAL
    # Thin rings side by side rather than stacked discs: each pixel is filled once.
    layers = [((8, 10, 16, 120), band(DIAL_R + 0.8, DIAL_R + 2.6, cx + 1.2, cy + 2.0, 16)),
              (GOLD, band(43, 44.2, cx, cy, 16) + band(DIAL_R - 0.4, DIAL_R + 0.8, cx, cy, 16)),
              (RING, band(44.2, DIAL_R - 0.4, cx, cy, 16))]
    ticks, bars = [], []
    for i in range(60):
        a = math.radians(i * 6 - 90)
        if i % 5 == 0:
            r0, r1, wd = (45.8, 54.2, 2.6) if i % 15 == 0 else (47.2, 54.0, 2.0)
            if i == 0:
                for dx in (-1.9, 1.9):
                    bars.append(_bar(cx, cy, a, r0, r1, 1.7, dx))
            else:
                bars.append(_bar(cx, cy, a, r0, r1, wd))
        else:
            ticks.append(_bar(cx, cy, a, 52.0, 54.2, 0.8))
    layers += [((150, 156, 170, 255), ticks), (IVORY, bars)]
    # The lower plate: the part of the dial below the centre is solid and holds the
    # day and night window; the upper part is open over the wheels.
    cut = 10
    pts = []
    a0 = math.asin(cut / 44.2)
    for i in range(25):
        a = a0 + (math.pi - 2 * a0) * i / 24
        pts.append(polar(cx, cy, 44.2, a))
    plate = d.polygon(pts)
    wx, wy, wr = cx, cy + 36, 16
    win = d.polygon([polar(wx, wy, wr, math.pi + math.pi * i / 16) for i in range(17)])
    layers += [(GOLD, [d.polygon([(cx - math.sqrt(44.2 ** 2 - (cut - 1.2) ** 2), cy + cut - 1.2),
                                  (cx + math.sqrt(44.2 ** 2 - (cut - 1.2) ** 2), cy + cut - 1.2),
                                  (cx + math.sqrt(44.2 ** 2 - cut ** 2), cy + cut),
                                  (cx - math.sqrt(44.2 ** 2 - cut ** 2), cy + cut)])]),
               ((26, 32, 52, 255), [plate, win])]
    # Guilloché rings on the plate around the window, and the window's gold frame.
    for rr in (19.5, 23.5, 27.5):
        arc_o = [polar(wx, wy, rr + 0.5, math.pi + math.pi * i / 20) for i in range(21)]
        arc_i = [polar(wx, wy, rr - 0.3, math.pi + math.pi * (20 - i) / 20) for i in range(21)]
        layers.append(((40, 48, 74, 255), [d.polygon(arc_o + arc_i)]))
    frame_o = [polar(wx, wy, wr + 1.4, math.pi + math.pi * i / 16) for i in range(17)]
    frame_i = [polar(wx, wy, wr, math.pi + math.pi * (16 - i) / 16) for i in range(17)]
    layers.append((GOLD, [d.polygon(frame_o + frame_i), d.box(wx - wr - 1.4, wy, wx + wr + 1.4, wy + 1.4)]))
    return mv.shape(layers)


def _bar(cx, cy, a, r0, r1, wd, dx=0.0):
    ux, uy = math.cos(a), math.sin(a)
    qx, qy = -uy * wd / 2, ux * wd / 2
    ox, oy = -uy * dx, ux * dx
    return d.polygon([(cx + ox + ux * r0 - qx, cy + oy + uy * r0 - qy), (cx + ox + ux * r1 - qx, cy + oy + uy * r1 - qy),
                      (cx + ox + ux * r1 + qx, cy + oy + uy * r1 + qy), (cx + ox + ux * r0 + qx, cy + oy + uy * r0 + qy)])


def star_path(x, y, r1, r0, n=4, rot=0.0):
    return d.polygon([polar(x, y, r1 if i % 2 == 0 else r0, rot + math.pi * i / n) for i in range(2 * n)])


def day_disc(mv):
    """24-hour disc about its centre: the sun on top at noon, a moon and stars at midnight."""
    r = 19
    day = d.polygon([(0, 0)] + [polar(0, 0, r, math.pi + math.pi * i / 16) for i in range(17)])
    night = d.polygon([(0, 0)] + [polar(0, 0, r, math.pi * i / 16) for i in range(17)])
    sun_rays = [star_path(0, -10, 6.4, 3.0, 8, math.pi / 16)]
    stars = [star_path(x, y, 1.8, 0.6, 4) for x, y in ((-8, 7), (7, 13), (11, 5), (-3, 14), (-12, 12))]
    moon = [d.circle(0, 10, 4.4, 8)]
    bite = [d.circle(1.9, 9.0, 3.8, 8)]
    return mv.shape([((96, 160, 220, 255), [day]), ((130, 190, 236, 255), [d.polygon([(0, 0)] + [polar(0, 0, r, math.pi * 1.25 + math.pi * i / 16 / 2) for i in range(9)])]),
                     ((24, 30, 70, 255), [night]),
                     ((255, 196, 80, 255), sun_rays), ((255, 236, 150, 255), [d.circle(0, -10, 3.6, 8)]),
                     ((240, 236, 210, 255), stars + moon), ((24, 30, 70, 255), bite)])


MOON = (34, 322)       # moon-phase subdial: disc centre; the window is the upper half


MOON_R, MOON_AT = 7.6, 11     # moon radius and its distance from the disc centre
HUMP_R = 8.0                  # the window's humps cover a moon at +-MOON_AT


def moon_disc(mv):
    """Two moons on a starry disc; it turns half a turn per lunation."""
    r = 21
    stars = []
    for i, (rr, a) in enumerate(((16, 20), (17, 70), (6, 110), (15, 140), (17, 200), (8, 250), (16, 290), (12, 330),
                                 (18, 105), (5, 300), (13, 45), (14, 160), (11, 230), (18, 320), (18, 250))):
        stars.append(star_path(*polar(0, 0, rr, math.radians(a)), 1.6 if i % 3 else 2.2, 0.5, 4))
    moons = [d.circle(-MOON_AT, 0, MOON_R, 12), d.circle(MOON_AT, 0, MOON_R, 12)]
    marks = [d.circle(-MOON_AT - 2.4, -2.2, 1.5, 6), d.circle(-MOON_AT + 2.2, 2.8, 1.0, 6),
             d.circle(MOON_AT + 1.8, -2.6, 1.6, 6), d.circle(MOON_AT - 2.6, 2.4, 1.0, 6)]
    return mv.shape([((22, 34, 92, 255), [d.circle(0, 0, r, 16)]), ((230, 222, 180, 255), stars),
                     ((250, 222, 132, 255), moons), ((226, 190, 100, 255), marks)])


POWER = (MOON[0], MOON[1] + 17)    # power reserve (battery) pivot, under the moon window


def moon_frame(mv):
    """Subdial plate with the classic two-hump window over the moon disc, and a small
    power-reserve scale (the battery level) below it."""
    cx, cy = MOON
    R = 20
    win = [polar(cx, cy, R, math.pi + math.pi * i / 24) for i in range(25)]   # left, over the top, right
    win.append((cx + MOON_AT + HUMP_R, cy))
    for sx in (1, -1):
        hx = cx + sx * MOON_AT
        for i in range(13):
            a = math.pi * i / 12 if sx > 0 else math.pi * i / 12
            win.append((hx + HUMP_R * math.cos(a), cy - HUMP_R * math.sin(a)))
    outer = d.circle(cx, cy - 2, 26, 16)
    plate = [outer, d.polygon(win)]
    rim = band(24.8, 26.8, cx, cy - 2, 12)
    marks = [_bar(cx, cy, math.radians(a), 21.4, 23.6, 0.9) for a in range(-180, 1, 15)]
    px, py = POWER
    scale = [_bar(px, py, math.radians(a), 7.0, 9.2 if a in (-150, -90, -30) else 8.4, 0.9) for a in range(-150, -29, 15)]
    low = [_bar(px, py, math.radians(a), 7.0, 9.2, 1.2) for a in (-150,)]
    return mv.shape([((8, 10, 16, 120), band(25, 27.5, cx + 1.5, cy + 0.5, 12)), ((26, 32, 52, 255), plate),
                     (GOLD, rim + [d.polygon([(cx - R, cy), (cx + R, cy), (cx + R, cy + 1.1), (cx - R, cy + 1.1)])]),
                     ((150, 156, 170, 255), marks + scale), ((230, 90, 70, 255), low),
                     (GOLD, [d.circle(cx, cy - 0.6, 1.4, 6)])])


def power_hand():
    return [(INK, [d.polygon([(-1.3, 2), (-0.5, -7.6), (0.5, -7.6), (1.3, 2)]), d.circle(0, 0, 2.0, 8)]),
            (BLUE, [d.polygon([(-0.7, 1.4), (-0.25, -7.0), (0.25, -7.0), (0.7, 1.4)]), d.circle(0, 0, 1.4, 8)])]


def hand(length, width, tail, fill, edge=INK, tip=0.35):
    """A sword hand pointing up from the origin with a dark edge around a light face."""
    e = 1.0
    out = d.polygon([(-width / 2 - e, tail + e), (-width / 2 - e, -length * 0.15), (-width * tip / 2 - e * 0.6, -length - e * 1.2),
                     (width * tip / 2 + e * 0.6, -length - e * 1.2), (width / 2 + e, -length * 0.15), (width / 2 + e, tail + e)])
    face = d.polygon([(-width / 2, tail), (-width / 2, -length * 0.15), (-width * tip / 2, -length),
                      (width * tip / 2, -length), (width / 2, -length * 0.15), (width / 2, tail)])
    return [(edge, [out, d.circle(0, 0, width / 2 + 2.6, 8)]), (fill, [face, d.circle(0, 0, width / 2 + 1.6, 8)])]


def second_hand():
    red = (236, 72, 48, 255)
    needle = d.polygon([(-0.7, 16), (-0.55, -51), (0.55, -51), (0.7, 16)])
    weight = d.circle(0, 13, 3.4, 8)
    return [((34, 14, 16, 255), [d.polygon([(-1.6, 17), (-1.2, -52), (1.2, -52), (1.6, 17)]), d.circle(0, 13, 4.4, 8)]),
            (red, [needle, weight, d.circle(0, 0, 3.0, 8)]), (GOLD, [d.circle(0, 0, 1.6, 6)])]


# ---------------------------------------------------------------- script

def update_script(gears, steady=False):
    """gears: [(name, omega, c, q)] -> theta = int((omega t + c) / q) * q.

    steady=True is for measuring on a host: a headless player ticks frames faster than the
    wall clock, so time then starts at the first clock reading and advances by exactly
    1/FPS per frame."""
    a = Assembler()
    def get(v): a.push(v).op('get_variable')
    def fs(v, c): a.push(v, c, 1).op('fscommand2').op('set_variable')
    for v, c in (('h', 'GetTimeHours'), ('m', 'GetTimeMinutes'), ('s', 'GetTimeSeconds'),
                 ('yy', 'GetDateYear'), ('mo', 'GetDateMonth'), ('dd', 'GetDateDay'),
                 ('bl', 'GetBatteryLevel'), ('bm', 'GetMaxBatteryLevel')):
        fs(v, c)
    # First run: ps (previous seconds) -1, r (frames per second) 24.
    get('ok'); a.branch('if', 'ready')
    a.push('ps', -1).op('set_variable'); a.push('r', FPS).op('set_variable'); a.push('ok', 1).op('set_variable')
    a.label('ready')
    # Count frames since the seconds changed; when they change, the count of the second
    # that just ended (if it was whole) becomes the new frame rate estimate.
    get('s'); get('ps'); a.op('equals'); a.branch('if', 'same')
    get('st'); a.op('not'); a.branch('if', 'norate')
    a.push('r'); get('n'); a.push(1).op('add').op('set_variable')
    a.label('norate')
    a.push('st', -1); get('ps'); a.op('less').op('set_variable')   # st = -1 < ps
    a.push('ps'); get('s'); a.op('set_variable')
    a.push('n', 0).op('set_variable')
    a.branch('jump', 'counted')
    a.label('same')
    a.push('n'); get('n'); a.push(1).op('add').op('set_variable')
    a.label('counted')
    # rate clamp 8..60, fraction n / r clamp < 1
    get('r'); a.push(8).op('less').op('not'); a.branch('if', 'r_lo')
    a.push('r', 8).op('set_variable')
    a.label('r_lo')
    a.push(60); get('r'); a.op('less').op('not'); a.branch('if', 'r_hi')
    a.push('r', 60).op('set_variable')
    a.label('r_hi')
    a.push('fr'); get('n'); get('r'); a.op('divide').op('set_variable')
    get('fr'); a.push('0.97'); a.op('less'); a.branch('if', 'fr_ok')
    a.push('fr', '0.97').op('set_variable')
    a.label('fr_ok')
    # t: seconds since midnight, with the fraction of the current second.
    a.push('t'); get('h'); a.push(3600).op('multiply'); get('m'); a.push(60).op('multiply').op('add')
    get('s'); a.op('add'); get('fr'); a.op('add').op('set_variable')
    if steady:
        get('t0'); a.branch('if', 'has_t0')
        a.push('t0'); get('t'); a.op('set_variable'); a.push('k', 0).op('set_variable')
        a.label('has_t0')
        a.push('k'); get('k'); a.push(1).op('add').op('set_variable')
        a.push('t'); get('t0'); get('k'); a.push(FPS).op('divide').op('add').op('set_variable')
        a.push('h'); get('t'); a.push(3600).op('divide').op('to_integer').op('set_variable')
        a.push('m'); get('t'); a.push(60).op('divide').op('to_integer'); get('h'); a.push(60).op('multiply').op('subtract').op('set_variable')
        a.push('s'); get('t'); get('t'); a.push(60).op('divide').op('to_integer').push(60).op('multiply').op('subtract').op('set_variable')
        a.push('fr'); get('s'); get('s'); a.op('to_integer').op('subtract').op('set_variable')
        a.push('s'); get('s'); a.op('to_integer').op('set_variable')
    # Hands.
    def setprop(target, fn):
        a.push(target, ROTATION); fn(); a.op('set_property')
    setprop('hh', lambda: (get('h'), a.push(30).op('multiply'), get('m'), a.push(2).op('divide'), a.op('add')))
    setprop('mh', lambda: (get('m'), a.push(6).op('multiply'), get('s'), a.push(10).op('divide'), a.op('add')))
    setprop('sh', lambda: (get('s'), get('fr'), a.op('add'), a.push(6).op('multiply')))
    # Wheels: theta = omega * tq + c, where tq is t rounded down to whole periods of the
    # arbor's update interval (in frames), so slow wheels keep their angle between updates.
    # The slowest groups are shifted by a frame or two off the frames of the fast ones, so
    # a frame never collects so many changes that the renderer falls back to a full redraw.
    groups = sorted({q for _, _, _, q in gears})
    for q in groups:
        if q == 1: continue
        o = group_offset(q)
        a.push('t%d' % q); get('t'); a.push(num(FPS / q)).op('multiply').push(num(o / q)).op('add').op('to_integer')
        a.push(num(q / FPS)).op('multiply').push(num(o / FPS)).op('subtract').op('set_variable')
    for name, omega, c, q in gears:
        setprop(name, lambda: (get('t%d' % q if q > 1 else 't'), a.push(num(omega)).op('multiply'), a.push(num(c)).op('add')))
    # Balance: SWING * sin(2 pi u), u = frac(f t), with Bhaskara's sine on each half wave.
    hz = escape_hz()
    a.push('u'); get('t'); a.push(num(hz)).op('multiply').op('set_variable')
    a.push('u'); get('u'); get('u'); a.op('to_integer').op('subtract'); a.push(2).op('multiply').op('set_variable')
    a.push('sg', 1).op('set_variable')
    get('u'); a.push(1).op('less'); a.branch('if', 'pos')
    a.push('u'); get('u'); a.push(1).op('subtract').op('set_variable'); a.push('sg', -1).op('set_variable')
    a.label('pos')
    a.push('p'); get('u'); a.push(1); get('u'); a.op('subtract').op('multiply').op('set_variable')
    a.push('sv'); get('sg'); a.push(16).op('multiply'); get('p'); a.op('multiply')
    a.push(5); a.push(4); get('p'); a.op('multiply').op('subtract').op('divide').op('set_variable')
    setprop('bal', lambda: (get('sv'), a.push(SWING).op('multiply')))
    # Fork: flips between its banking pins as the balance passes the middle.
    a.push('fk'); get('sv'); a.push(4).op('multiply').op('set_variable')
    get('fk'); a.push(1).op('less'); a.branch('if', 'fk1')
    a.push('fk', 1).op('set_variable')
    a.label('fk1')
    a.push(-1); get('fk'); a.op('less'); a.branch('if', 'fk2')
    a.push('fk', -1).op('set_variable')
    a.label('fk2')
    setprop('fork', lambda: (get('fk'), a.push(-9).op('multiply')))
    # Day and night disc: one turn a day, the sun on top at noon.
    setprop('day', lambda: (get('h'), a.push(15).op('multiply'), get('m'), a.push(4).op('divide'), a.op('add'),
                            a.push(180).op('subtract')))
    # Moon phase from the Julian day number (Fliegel and Van Flandern), age since the new moon
    # of 2000-01-06 18:14 UTC in synodic months; the disc turns 180 degrees per lunation.
    a.push('ja'); a.push(14); get('mo'); a.op('subtract').push(12).op('divide').op('to_integer').op('set_variable')
    a.push('jy'); get('yy'); a.push(4800).op('add'); get('ja'); a.op('subtract').op('set_variable')
    a.push('jm'); get('mo'); get('ja'); a.push(12).op('multiply').op('add').push(3).op('subtract').op('set_variable')
    a.push('jd'); get('dd')
    a.push(153); get('jm'); a.op('multiply').push(2).op('add').push(5).op('divide').op('to_integer').op('add')
    get('jy'); a.push(365).op('multiply').op('add')
    get('jy'); a.push(4).op('divide').op('to_integer').op('add')
    get('jy'); a.push(100).op('divide').op('to_integer').op('subtract')
    get('jy'); a.push(400).op('divide').op('to_integer').op('add')
    a.push(32045).op('subtract')
    get('h'); a.push(24).op('divide').op('add')
    a.push(num(2451550.26 + 0.5)).op('subtract').push(num(29.530589)).op('divide').op('set_variable')
    a.push('jd'); get('jd'); get('jd'); a.op('to_integer').op('subtract').op('set_variable')
    get('jd'); a.push(0).op('less').op('not'); a.branch('if', 'jpos')
    a.push('jd'); get('jd'); a.push(1).op('add').op('set_variable')
    a.label('jpos')
    # Power reserve: the battery level over -60 (empty) .. +60 degrees (full); unknown
    # levels (-1, or a zero maximum) rest at empty.
    a.push('pw', -60).op('set_variable')
    a.push(0); get('bm'); a.op('less').op('not'); a.branch('if', 'nobat')
    get('bl'); a.push(0).op('less'); a.branch('if', 'nobat')
    a.push('pw'); get('bl'); a.push(120).op('multiply'); get('bm'); a.op('divide').push(60).op('subtract').op('set_variable')
    get('pw'); a.push(60).op('less'); a.branch('if', 'nobat')
    a.push('pw', 60).op('set_variable')
    a.label('nobat')
    setprop('pwr', lambda: get('pw'))
    setprop('moon', lambda: (get('jd'), a.push(180).op('multiply'), a.op('to_integer')))
    return tag(12, a.assemble())


def group_offset(q):
    """Frames by which an update group is shifted (see update_script)."""
    return 0 if q < 24 else 1 if q < 192 else 2 if q < 768 else 4


def num(v):
    """Integers push as integers; others as decimal strings, which AVM1 converts exactly
    enough (Flash 4 has no double push type)."""
    if abs(v - round(v)) < 1e-12 and abs(v) < 2 ** 31:
        return int(round(v))
    return repr(float(v))


# ---------------------------------------------------------------- scene

def part_layers(p, k):
    if p.kind == 'barrel': return barrel_layers(p, k)
    if p.kind == 'escape': return escape_layers(k)
    if p.kind == 'fly': return fly_layers(k)
    return wheel_layers(p, k)


def arbor_layers(ar):
    """All parts on one arbor in one character, lowest plane first: an arbor is then one
    object for the renderer, and its parts can never drift apart."""
    out = []
    for p in sorted(ar.parts.values(), key=lambda p: p.z):
        out += part_layers(p, ar.k)
    return out


def arbor_z(ar):
    return max(p.z for p in ar.parts.values())


def rim_speed(ar):
    """Fastest rim (px per second) among the parts on an arbor."""
    out = 0
    for p in ar.parts.values():
        rim = 15.5 if p.kind == 'escape' else 11 if p.kind == 'fly' else p.r + p.m
        out = max(out, abs(math.radians(ar.omega)) * rim)
    return out


def arbor_frames(ar):
    """Frames between angle updates: 1, or 3 times a power of two, the longest in which the
    rim moves about Q (up to 1.3 Q). Arbors with the same value update on the same frames,
    and longer periods fall on those frames too, so the redrawn rectangles of meshing
    wheels coincide and merge."""
    f = Q / rim_speed(ar) * FPS * 1.25
    if f < 2.8: return 1
    n = 3
    while n * 2 <= f and n < 1536: n *= 2
    return n


def haguruma(steady=False):
    mv = Movie(); t = mv.t
    places = []
    depth = [1]
    def put(cid, x=0, y=0, name=None):
        places.append(d.place(cid, depth[0], x, y, name=name)); depth[0] += 1
    def static(layers):
        put(mv.shape(layers))
    gears = []
    def turn(ar):
        name = 'g%d' % len(gears)
        put(mv.clip(mv.shape(arbor_layers(ar))), ar.x, ar.y, name)
        gears.append((name, ar.omega, ar.c, arbor_frames(ar)))

    # The plate is the background colour: SetBackgroundColor clears every redrawn rectangle.
    A = ARBORS
    E, Hf = A['E'], A['H']
    fork_at = (E.x, E.y + 24)
    bal_at = (E.x, 333)
    order = sorted((a for a in A.values() if a is not Hf), key=arbor_z)
    # The slow wheels behind the calendar, the still ratchet on the barrel, their bridges
    # and jewels; then the front train with soft shadows on the plate.
    for ar in order:
        if arbor_z(ar) < 14: turn(ar)
    static(ratchet(A['B'].x, A['B'].y, 0.78))
    # Bridges come in from the sides and stop at an arbor, clear of the meshes (a bar
    # between two meshing arbors would hide their teeth).
    for pts, r in (([(-8, 104), (A['V'].x, A['V'].y)], 7.5), ([(248, 200), (A['W'].x, A['W'].y)], 6.5)):
        static(bridge(pts, r, 0.72))
    for n in ('W', 'V', 'K', 'T', 'R', 'L', 'Z', 'M'):
        static(jewel(A[n].x, A[n].y))
    static(screw(14, 112, 0.4) + screw(228, 192, 1.2))
    for ar in order:
        if arbor_z(ar) >= 20 and ar.name not in ('F', 'U'):
            r = max(p.r + p.m for p in ar.parts.values() if p.kind != 'escape') if ar.name != 'E' else 15
            static([((0, 0, 0, 70), [d.circle(ar.x + 1.6, ar.y + 2.6, r * 0.97, 16)])])
    for ar in order:
        if arbor_z(ar) >= 14: turn(ar)
    # Escapement: the fork and the balance, the hairspring, and the cocks over them.
    put(mv.clip(mv.shape(fork_layers())), *fork_at, name='fork')
    static(balance_rim(*bal_at))
    put(mv.clip(mv.shape(balance_layers())), *bal_at, name='bal')
    spiral = [polar(bal_at[0], bal_at[1], 4.6 + i * 0.32, i * 0.64) for i in range(36)]
    static([((196, 202, 216, 255), [strand(spiral, [0] + [0.7] * 34 + [0])])])
    static(bridge([(240, 262), (E.x, E.y)], 6.0) + jewel(E.x, E.y) + screw(228, 266, 0.9))
    static(bridge([(238, 354), bal_at], 6.0) + jewel(*bal_at, 1.1) + screw(226, 348, 0.3))
    static(jewel(A['G'].x, A['G'].y, 0.8))
    # The fly spins over its cock, under a jewel of its own.
    turn(Hf)
    static(jewel(Hf.x, Hf.y, 0.7))
    # Day and night disc under the lower dial plate, then the dial, then the moon subdial.
    put(mv.clip(day_disc(mv)), DIAL[0], DIAL[1] + 36, 'day')
    put(chapter_ring(mv))
    put(mv.clip(moon_disc(mv)), MOON[0], MOON[1], 'moon')
    put(moon_frame(mv))
    put(mv.clip(mv.shape(power_hand())), *POWER, 'pwr')
    # Hands.
    put(mv.clip(mv.shape(hand(30, 5.4, 7, IVORY))), *DIAL, 'hh')
    put(mv.clip(mv.shape(hand(47, 3.8, 9, IVORY))), *DIAL, 'mh')
    put(mv.clip(mv.shape(second_hand())), *DIAL, 'sh')
    t += places
    script = update_script(gears, steady)
    t += [script, tag(1), script, tag(1)]
    return t


def build(movie, steady=False):
    return movie(FPS, 2, haguruma(steady), PLATE[:3])
