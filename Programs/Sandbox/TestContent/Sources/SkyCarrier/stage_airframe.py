"""Airframe of the sky carrier: a fork-nosed flying wing, 100 m span, 204 m long.

Lift comes from long rectangular slots cut through the wings, thrust from six flat nozzles. The bridge is a
tailplane between two swept fins, and an observation tower hangs below the belly.
"""
import math, random
import carrier_lib as lib
from mathutils import Matrix, Vector

# y, leading edge x, trailing edge x, top z, depth
PLAN = [(0, 56, -86, 0, 17), (5.5, 60, -88, 0, 17), (7.5, 106, -89, 0, 16.5), (14.5, 112, -92, 0, 15), (19, 94, -90, 0, 12.5),
        (26, 54, -84, 0, 9), (36, 22, -74, -.5, 6.2), (46, -8, -66, -1.3, 3.4), (50, -26, -64, -1.8, 1.6)]
CHORD = [(0, .14), (.05, .34), (.16, .72), (.34, 1), (.70, 1), (.88, .74), (1, .42)]


def under(x, y):
    """Height of the lower skin."""
    le, te, top, depth = lib.lerp_table(PLAN, abs(y))
    t = min(1, max(0, (le - x) / (le - te)))
    return top - depth * lib.lerp_table(CHORD, t)[0]


def upper(y):
    return lib.lerp_table(PLAN, abs(y))[2]


def airframe():
    p = lib.Part("SM_SkyCarrier_Airframe")
    n = 44
    rows = []
    ys = [0, 2.75, 5.5, 7.5, 9.8, 12.2, 14.5, 16.7, 19] + lib.spaced(19, 50, 2.6)[1:]
    for y in [-v for v in ys[:0:-1]] + ys:
        le, te, top, _ = lib.lerp_table(PLAN, abs(y))
        xs = [le + (te - le) * i / n for i in range(n + 1)]
        rows.append(([(x, y, top) for x in xs] + [(x, y, under(x, y)) for x in reversed(xs)])[::-1])
    def paint(c, normal, i):
        if normal.z > .7:
            return "Deck" if abs(c.y) < 26 else "HullDark"
        if abs(normal.x) > .8:
            return "Mech"
        return "HullDark" if 6 < abs(c.y) < 26 and c.x < 40 else "HullLight"
    faces = p.loft(rows, paint)
    low = [f for f in faces if f.is_valid and f.normal.z < -.3]
    p.relief(low, 3, .55, .10, (-.22, .34))
    p.relief([f for f in faces if f.is_valid and f.normal.z > .7 and abs(f.calc_center_median().y) > 27], 4, .5, .10, (-.12, .20))
    for s in (1, -1):                                  # armoured leading edges and drooped wing tips
        for a, b in zip(PLAN[3:-1], PLAN[4:]):
            p.cylinder((a[1] + .1, s * a[0], a[3] - a[4] * .08), (b[1] + .1, s * b[0], b[3] - b[4] * .08), a[4] * .085 + .25, "HullAccent", b[4] * .085 + .25, 10)
        p.box((-47, s * 48.2, -6.2), (30, 1.4, 10), "HullLight", .3, Matrix.Rotation(s * .16, 3, "X"), (1.25, 1), (4, 0))
        p.box((-47, s * 48.9, -10.6), (15, 1.6, .5), "LightCool", .1)
    return p


def slot(p, x, y, length, width, top, low):
    """A lift slot: louvred intake above, guide vanes and lit throat below."""
    for z, d in ((top, 1), (low, -1)):
        if z is None:
            continue
        for sx, sy, bx, by in ((0, 1, length + 1.4, .7), (0, -1, length + 1.4, .7), (1, 0, .7, width), (-1, 0, .7, width)):
            p.box((x + sx * (length / 2 + .35), y + sy * (width / 2 + .35), z + d * .30), (bx, by, 1.5), "Mech", .12)
        p.box((x, y, z + d * .06), (length, width, .12), "ThrusterGlow")
        n = round(length / 1.9)
        for k in range(n):
            p.box((x - length / 2 + (k + .5) * length / n, y, z + d * .52), (.16, width, .85), "HullDark", rot=Matrix.Rotation(d * .5, 3, "Y"))


def lift():
    p = lib.Part("SM_SkyCarrier_Lift")
    for s in (1, -1):
        for k, y in enumerate((29.6, 33.4, 37.2, 41.0)):
            le, te, top, _ = lib.lerp_table(PLAN, y)
            length, x = (le - te) * .50, le + (te - le) * .50
            for half in (1, -1):
                cx = x + half * (length / 4 + .8)
                slot(p, cx, s * y, length / 2 - .8, 2.3, top, under(cx, y) - .2)
        for x in (44, 20, -26, -50):                   # belly slots
            slot(p, x, s * 11.4, 19, 4.2, None, min(under(x + 9, 11.4), under(x - 9, 11.4)) - .3)
        for y in (4.2, 11.6, 19.0):                    # main drive
            x = lib.lerp_table(PLAN, y)[1]
            p.box((x + 3, s * y, -5.0), (22, 6.6, 7.4), "HullLight", .7, taper=(.9, .86))
            for q in (1, -1):
                p.box((x - 11, s * y, -5 + q * 2.7), (8, 6.0, .45), "BareMetal", .1, Matrix.Rotation(q * .13, 3, "Y"))
                p.box((x - 10, s * y + q * 3.0, -5), (6.5, .4, 5.2), "HullDark", .1)
            p.box((x - 8.3, s * y, -5), (.2, 5.6, 4.9), "ThrusterGlow")
            for k in range(3):
                p.box((x - 10.5, s * y, -6.5 + k * 1.5), (3.2, 5.5, .16), "HullDark")
    return p


def fin(p, s):
    """Swept, outward-leaning fin."""
    rings = []
    for t in lib.spaced(0, 1, .125):
        x, y, z, c, w = -60 - 21 * t, s * (22.5 + 6 * t), 27 * t - .4, 25 - 13.5 * t, 2.5 - 1.5 * t
        ring = [(x + c * .5, y, z), (x + c * .2, y + w * .5, z), (x - c * .3, y + w * .5, z), (x - c * .5, y, z), (x - c * .3, y - w * .5, z), (x + c * .2, y - w * .5, z)]
        rings.append(ring)
    p.loft(rings, lambda c, n, i: "HullAccent" if c.z > 22 else "HullLight")
    p.box((-82.0, s * 28.6, 27.0), (13, .9, .8), "HullDark", .2)
    p.box((-87.8, s * 28.6, 27.3), (.7, .7, .7), "LightRed", .1)


def bridge():
    p = lib.Part("SM_SkyCarrier_Bridge")
    for s in (1, -1):
        fin(p, s)
    rows = []                                          # the tailplane bridge
    for y in lib.spaced(-25, 25, 2.5):
        k = abs(y) / 25
        x, c, h = -66 - 5 * k, 17 - 5 * k, 5.2 - 2.2 * k
        rows.append([(x + c * .5, y, 14.2), (x + c * .38, y, 14.2 + h * .55), (x + c * .1, y, 14.2 + h), (x - c * .35, y, 14.2 + h * .8),
                     (x - c * .5, y, 14.0), (x - c * .3, y, 12.8), (x + c * .3, y, 12.8)])
    p.loft(rows, lambda c, n, i: "Glass" if i == 1 and abs(c.y) < 19 else ("Mech" if n.z < -.5 else "HullLight"))
    for y in lib.spaced(-18.75, 18.75, 2.5):
        k = abs(y) / 25
        x, c, h = -66 - 5 * k, 17 - 5 * k, 5.2 - 2.2 * k
        p.cylinder((x + c * .38 + .03, y, 14.25 + h * .55), (x + c * .1 + .03, y, 14.25 + h), .13, "HullDark", sides=6)
        p.box((x + c * .47, y, 15.0), (.3, 1.4, .3), "LightWarm")
        p.box((x, y, 12.7), (.5, .5, .2), "LightCool")
    p.box((-70, 0, 20.4), (7, 9, 3.4), "HullDark", .5, taper=(.6, .7), shift=(-1.2, 0))
    for y in (-3, 0, 3):
        p.cylinder((-71, y, 21.8), (-73, y, 30 - abs(y)), .14, "PaintWhite", .04, 8)
    # observation tower under the belly
    z0 = under(-3, 0) + .5
    tiers = [(z0, 34, 13), (z0 - 5, 28, 11), (z0 - 5.2, 31, 13.5), (z0 - 9.0, 29, 12.5), (z0 - 9.2, 21, 8.5), (z0 - 14, 17, 7), (z0 - 14.2, 19, 8.5),
             (z0 - 17, 15, 7), (z0 - 19.5, 7, 3.5)]
    rings = [[(-3 + l * .5 - (z0 - z) * .5, w * .22, z), (-3 + l * .32 - (z0 - z) * .5, w * .5, z), (-3 - l * .38 - (z0 - z) * .5, w * .5, z), (-3 - l * .5 - (z0 - z) * .5, w * .25, z),
              (-3 - l * .5 - (z0 - z) * .5, -w * .25, z), (-3 - l * .38 - (z0 - z) * .5, -w * .5, z), (-3 + l * .32 - (z0 - z) * .5, -w * .5, z), (-3 + l * .5 - (z0 - z) * .5, -w * .22, z)] for z, l, w in tiers]
    p.loft([r[::-1] for r in rings], lambda c, n, i: "Glass" if z0 - 9 < c.z < z0 - 5.2 or z0 - 17 < c.z < z0 - 14.3 else "HullLight")
    for z, l, w in ((z0 - 5.1, 31, 13.5), (z0 - 9.1, 29, 12.5), (z0 - 14.1, 19, 8.5)):
        for s in (1, -1):
            p.box((-3 - (z0 - z) * .5 - l * .03, s * w * .505, z), (l * .68, .12, .22), "LightWarm")
    p.cylinder((-14.5, 0, z0 - 19), (-14.5, 0, z0 - 28), .35, "HullDark", .06, 10)
    p.box((-14.5, 0, z0 - 21), (.8, .8, .5), "LightRed", .1)
    return p


def rail(p, a, b, z=0.0):
    n = max(1, round(math.dist(a, b) / 2.5))
    for i in range(n + 1):
        x, y = a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n
        p.cylinder((x, y, z), (x, y, z + 1.1), .035, "PaintWhite", sides=4, caps=False)
    for h in (.4, .75, 1.1):
        p.cylinder((*a, z + h), (*b, z + h), .025, "PaintWhite", sides=4, caps=False)


def deck():
    p, rng = lib.Part("SM_SkyCarrier_Deck"), random.Random(12)
    def stripe(x0, x1, y, w, mat):
        p.box(((x0 + x1) / 2, y, .015), (x1 - x0, w, .03), mat)
    for x in lib.spaced(-82, 50, 12)[:-1]:
        stripe(x, x + 7, 0, .5, "PaintWhite")
    for s in (1, -1):
        stripe(-86, 50, s * 5.4, .3, "PaintWhite")
        for x in lib.spaced(-50, 84, 5)[:-1]:
            stripe(x, x + 3, s * 17.2, .4, "PaintAmber")
        p.box((54, s * 11, .03), (112, 1.5, .08), "HullDark")              # launch rails run out along each prong
        p.box((54, s * 11, .06), (112, .22, .10), "BareMetal")
        p.box((-7, s * 11, 1.7), (.4, 9, 4.2), "HullDark", .1, Matrix.Rotation(-.72, 3, "Y"))
        for x in lib.spaced(-84, 108, 6):
            for y in (7.9, 14.1):
                if x > 0 or y < 8:
                    p.box((x, s * y, .05), (.35, .35, .12), "LightCool")
        for a, b in zip(PLAN[3:5], PLAN[4:6]):
            rail(p, (a[1] - 1.5, s * (a[0] - .6)), (b[1] - 1.5, s * (b[0] - .6)))
        rail(p, (58, s * 6.2), (104, s * 8.0)); rail(p, (-44, s * 26.4), (50, s * 26.4))
        for x in (-34, 28):
            p.cylinder((x, s * 23.2, 0), (x, s * 23.2, .8), 1.9, "HullDark", 1.7, 24)
            p.box((x, s * 23.2, 1.6), (2.8, 2.2, 1.7), "HullLight", .3, taper=(.65, .8))
            for k in (-.35, .35):
                p.cylinder((x + 1, s * 23.2 + k, 1.7), (x + 4.4, s * 23.2 + k, 2.2), .11, "BareMetal", .08, 10)
    rail(p, (55, -5.2), (55, 5.2))
    for _ in range(26):
        x, y = rng.uniform(-44, 44), rng.choice((-1, 1)) * rng.uniform(24.4, 25.4)
        if min(abs(x + 34), abs(x - 28)) > 5:
            p.box((x, y, .8), (rng.choice((2.2, 3.4)), 1.3, 1.6), rng.choice(("HullAccent", "HullDark", "PaintAmber")), .08)
    return p


class Cell:
    """A frame bay on the lower skin: local x aft-fore, y across, h outwards (down)."""

    def __init__(self, p, x, y, lx, ly):
        self.p, self.lx, self.ly = p, lx, ly
        slope = math.atan((under(x + 1, y) - under(x - 1, y)) / 2)
        roll = math.atan((under(x, y + 1) - under(x, y - 1)) / 2)
        self.rot = (Matrix.Rotation(-slope, 3, "Y") @ Matrix.Rotation(roll, 3, "X"))
        self.at = Vector((x, y, under(x, y)))

    def world(self, x, y, h):
        return self.at + self.rot @ Vector((x, y, -h))

    def box(self, x, y, h, size, mat, bevel=.04, turn=None):
        self.p.box(self.world(x, y, h), size, mat, bevel, self.rot @ turn if turn else self.rot)

    def tube(self, a, b, r, mat, sides=10):
        self.p.cylinder(self.world(*a), self.world(*b), r, mat, sides=sides)

    def frame(self, w, h, t, mat):
        for s in (1, -1):
            self.box(0, s * (w[1] / 2 - t / 2), h / 2, (w[0], t, h), mat)
            self.box(s * (w[0] / 2 - t / 2), 0, h / 2, (t, w[1] - 2 * t, h), mat)


def radiator(c, rng):
    w = (c.lx * .84, c.ly * .80)
    c.frame(w, .55, .22, "HullDark"); c.box(0, 0, .06, (w[0], w[1], .12), "Mech")
    n = int(w[0] / .32)
    for i in range(1, n):
        c.box(-w[0] / 2 + i * w[0] / n, 0, .28, (.07, w[1] - .5, .42), "BareMetal", 0)


def tanks(c, rng):
    c.box(0, 0, .10, (c.lx * .86, c.ly * .80, .2), "HullDark")
    n = rng.choice((2, 3))
    r = min(.62, c.ly * .36 / n)
    for i in range(n):
        y, l = (i - (n - 1) / 2) * r * 2.5, c.lx * .34
        c.tube((-l, y, r + .2), (l, y, r + .2), r, "HullLight", 20)
        for s in (1, -1):
            c.p.cylinder(c.world(s * l, y, r + .2), c.world(s * (l + r * .55), y, r + .2), r, "HullLight", r * .45, 20)
            c.box(s * l * .55, y, r * .7 + .2, (.16, r * 2.2, r * 1.5), "Mech", .02)
            c.tube((s * l * .55, y - r * 1.06, r + .2), (s * l * .55, y + r * 1.06, r + .2), .05, "BareMetal", 6)
        c.tube((l * .2, y, r * 2 + .1), (l * .2, y, r * 2 + .42), .10, "PaintAmber", 8)


def manifold(c, rng):
    c.box(0, 0, .08, (c.lx * .88, c.ly * .82, .16), "Mech")
    y = -c.ly * .36
    while y < c.ly * .36:
        r = rng.choice((.06, .09, .13, .19))
        h, bend = .22 + r, rng.random() < .35
        x = rng.uniform(-.25, .25) * c.lx if bend else c.lx * .5
        c.tube((-c.lx * .5, y, h), (x, y, h), r, rng.choice(("BareMetal", "HullDark", "HullLight")))
        if bend:
            c.tube((x, y, h + r * .2), (x, y, .05), r, "BareMetal"); c.box(x, y, .2, (r * 3.4, r * 3.4, .16), "HullDark", .02)
        y += r * 2 + rng.uniform(.06, .24)
    for x in (-.32, 0, .32):
        c.box(x * c.lx, 0, .30, (.14, c.ly * .80, .5), "HullDark", .02)


def hatch(c, rng):
    w = (c.lx * .72, c.ly * .68)
    c.frame((w[0] + .5, w[1] + .5), .34, .3, "HullDark")
    c.box(0, 0, .10, (w[0], w[1], .22), "HullLight", .06)
    for s in (1, -1):
        c.box(0, s * w[1] * .25, .24, (w[0] * .8, .10, .12), "HullDark", .02)
        for x in (-.4, 0, .4):
            c.tube((x * w[0] - .22, s * (w[1] / 2 + .12), .36), (x * w[0] + .22, s * (w[1] / 2 + .12), .36), .09, "BareMetal", 8)
    for k in range(int(w[1] / .5)):
        c.box(w[0] / 2 - .35, -w[1] / 2 + .3 + k * .5, .23, (.34, .2, .03), "PaintAmber", 0)
    c.box(-w[0] / 2 + .1, 0, .42, (.22, .5, .16), rng.choice(("LightWarm", "LightCool", "LightRed")), .03)


def machinery(c, rng):
    c.box(0, 0, .12, (c.lx * .88, c.ly * .84, .24), "HullDark", .05)
    nx, ny = 4, 3
    for i in range(nx):
        for j in range(ny):
            if rng.random() < .15:
                continue
            x, y = (i + .5) / nx - .5, (j + .5) / ny - .5
            sx, sy, h = c.lx * .8 / nx * rng.uniform(.6, .92), c.ly * .76 / ny * rng.uniform(.6, .92), rng.choice((.3, .45, .7, 1.05))
            px, py = x * c.lx * .82, y * c.ly * .78
            c.box(px, py, .22 + h / 2, (sx, sy, h), rng.choice(("HullLight", "HullDark", "Mech")), .06)
            kind = rng.random()
            if kind < .35:
                for k in range(4):
                    c.box(px - sx * .3 + k * sx * .2, py, .24 + h, (sx * .07, sy * .7, .10), "HullDark", 0)
            elif kind < .6:
                r = min(sx, sy) * .3
                c.tube((px, py, .2 + h), (px, py, .42 + h), r, "BareMetal", 16); c.tube((px, py, .3 + h), (px, py, .46 + h), r * .55, "HullDark", 12)
            elif kind < .75:
                c.box(px, py + sy * .3, .28 + h, (.24, .12, .10), rng.choice(("LightWarm", "LightCool", "LightCool")), .02)


def turbine(c, rng):
    r = min(c.lx, c.ly) * .36
    c.box(0, 0, .12, (r * 2.5, r * 2.5, .24), "HullLight", .10)
    c.p.cylinder(c.world(0, 0, .2), c.world(0, 0, .75), r * 1.06, "HullDark", r * .98, 32, False)
    c.p.cylinder(c.world(0, 0, .75), c.world(0, 0, .3), r * .98, "BareMetal", r * .92, 32, False)
    c.tube((0, 0, .2), (0, 0, .66), r * .24, "BareMetal", 16)
    for k in range(14):
        a = k * math.tau / 14
        c.box(math.cos(a) * r * .58, math.sin(a) * r * .58, .42, (r * .72, .05, .26), "Mech", 0, Matrix.Rotation(-a, 3, "Z") @ Matrix.Rotation(.6, 3, "X"))


def fittings():
    """Machinery in the frame bays of the underside. Everything follows the rib and stringer grid."""
    p, rng = lib.Part("SM_SkyCarrier_Fittings"), random.Random(77)
    lx, ly = 6.4, 4.4
    kinds = ((radiator, 3), (tanks, 2), (manifold, 4), (hatch, 4), (machinery, 6), (turbine, 1))
    bag = [k for k, n in kinds for _ in range(n)]
    def free(x, y):
        y = abs(y)
        le, te, _, _ = lib.lerp_table(PLAN, y)
        lo, hi = (min(lib.lerp_table(PLAN, v)[0] for v in (y - ly / 2, y, y + ly / 2)), max(lib.lerp_table(PLAN, v)[1] for v in (y - ly / 2, y, y + ly / 2)))
        if not hi + lx * .55 < x < lo - lx * .75:
            return False
        if 27 < y < 43.8 and abs((x - le) / (te - le) - .5) < .30:
            return False
        return not (7 < y < 16 and any(abs(x - q) < 13.2 for q in (44, 20, -26, -50))) and not (y < 9 and -34 < x < 22)
    for s in (1, -1):
        for j in range(11):
            y = ly * (j + .5)
            for i in range(-16, 18):
                x = i * lx
                if free(x, y):
                    rng.choice(bag)(Cell(p, x, s * y, lx, ly), rng)
        for j in range(12):                              # stringers and ribs of the frame grid
            y = max(.01, ly * j)
            if y > 48:
                continue
            le, te, _, _ = lib.lerp_table(PLAN, y)
            xs = lib.spaced(te + 2, le - 2, 3.2)
            for a, b in zip(xs, xs[1:]):
                m = (a + b) / 2
                if not (27 < y < 43.8 and abs((m - le) / (te - le) - .5) < .30):
                    p.box((m, s * y, (under(a, y) + under(b, y)) / 2 - .22), (math.dist((a, under(a, y)), (b, under(b, y))) + .05, .34, .62), "HullDark", .05,
                          Matrix.Rotation(-math.atan2(under(b, y) - under(a, y), b - a), 3, "Y"))
        for y in lib.spaced(15.5, 25, .95):              # lit galleries in the leading edge
            le, _, top, depth = lib.lerp_table(PLAN, y)
            p.box((le + .55, s * y, top - depth * .10), (.5, .6, .34), "LightWarm", .03)
    return p


def steps():
    for make in (airframe, lift, bridge, deck, fittings):
        make().build()
        yield
