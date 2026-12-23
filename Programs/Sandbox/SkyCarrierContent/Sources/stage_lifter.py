"""Assault lifter: two-seat fan-in-wing transport, 15 m long, 18 m span.

A helicopter-like head with a beak and framed windows, a domed hold behind it with a second row of windows and an arch band
over the back, thick drooping wings with a lift fan each, and two engines riding high on the back with canted fins.

SM_AssaultLifter         parked: the outer panels folded down, landing gear down
SM_AssaultLifter_Flight  panels spread, gear up
The lift fans are the carrier's own rotor meshes, scaled down and placed by the scene (FANS). The cockpit is a real room
behind real window openings, because the tour looks out of it (EYE).
"""
import math

import carrier_lib as lib
from mathutils import Matrix, Vector

TAU = math.tau
FANS = [(-.95, 4.10, 1.42)]                              # x, y, duct radius; mirrored
FAN_Z = 3.56
FOLD_Y, FOLD_Z, FOLD_DEG = 6.40, 3.02, -62.0             # hinge line of the outer panels
NACELLE_Y, NACELLE_Z, NOZZLE_X = 2.12, 4.78, -7.05
SHIFT = Vector((-.30, 0, -.24))                          # the cockpit furniture sits this far from the numbers it is written in
EYE = (4.86, .46, 3.23)                                  # left pilot
NOSE_WHEEL, MAIN_WHEEL = (5.35, .33), (-2.35, .42)       # x, tyre radius
FLOOR = 1.92
NARROW = .89                                             # the hull tables are drawn a little too wide


def duct_z(v):
    """Heights inside the fan duct are written for a deeper wing."""
    return FAN_Z + (v - 3.72) * .84


FAN_UPPER, FAN_LOWER = duct_z(3.80), duct_z(3.54)        # rotor heights


def spline(xs, ys, x):
    """Monotone cubic through the points: no overshoot, so the lines stay taut."""
    i = min(max(0, sum(v <= x for v in xs) - 1), len(xs) - 2)
    d = [(b - a) / (q - p) for p, q, a, b in zip(xs, xs[1:], ys, ys[1:])]
    def slope(k):
        if k == 0 or k == len(xs) - 1:
            return d[0 if k == 0 else -1]
        return 0 if d[k - 1] * d[k] <= 0 else 2 * d[k - 1] * d[k] / (d[k - 1] + d[k])
    h = xs[i + 1] - xs[i]; u = (x - xs[i]) / h
    return (2 * u ** 3 - 3 * u * u + 1) * ys[i] + (u ** 3 - 2 * u * u + u) * h * slope(i) + (3 * u * u - 2 * u ** 3) * ys[i + 1] + (u ** 3 - u * u) * h * slope(i + 1)


class Hull:
    """Skin lofted through stations. A station lists the port half from the keel to the roof as (x, y, z) character points;
    cells: columns between neighbouring points, crown: outward swell of each of those plates in metres.
    windows: (station range, column range on the port half, material), mirrored to starboard. room: stations with an inner wall."""

    def __init__(self, stations, cells, crown, windows=(), room=None):
        self.along, self.rows, self.cells, self.crown, self.windows, self.room = [q[0] for q in stations], [[(x, y * NARROW, z) for x, y, z in q[1:]] for q in stations], cells, crown, windows, room
        self.half, self.cache = sum(cells), {}

    def points(self, s):
        if s not in self.cache:
            self.cache[s] = [Vector([spline(self.along, [q[k][c] for q in self.rows], s) for c in range(3)]) for k in range(len(self.rows[0]))]
        return self.cache[s]

    def at(self, s, j, out=0.0):
        """Point at station s and column j: 0 keel, half roof, on to 2 half over starboard; out: metres off the skin."""
        j %= 2 * self.half; starboard = j > self.half; k = 2 * self.half - j if starboard else j
        points, plate = self.points(s), 0
        while plate < len(self.cells) - 1 and k > self.cells[plate]:
            k -= self.cells[plate]; plate += 1
        a, b = points[plate], points[plate + 1]; t = k / self.cells[plate]
        normal = Vector((0, (b - a).z, -(b - a).y)).normalized()
        v = a + (b - a) * t + normal * min(self.crown[plate], .10 * (b - a).length) * 4 * t * (1 - t)
        if out:
            d = v - Vector((v.x, 0, (points[0].z + points[-1].z) / 2))
            v = v + d.normalized() * max(out, -.8 * d.length)
        return Vector((v.x, -v.y, v.z)) if starboard else v

    def centre(self, s):
        """Point inside the hull at station s, level with the middle of its flank."""
        q = self.points(s); return Vector((q[2].x, 0, (q[0].z + q[-1].z) / 2))

    def normal(self, s, j):
        e = 1e-2; lo, hi = max(self.along[0], s - .03), min(self.along[-1], s + .03)
        n = (self.at(hi, j) - self.at(lo, j)).cross(self.at(s, j + e) - self.at(s, j - e)).normalized(); v = self.at(s, j)
        return n if n.dot(v - self.centre(s)) > 0 else -n

    def height(self, x, y, top=True):
        """Height of the skin above or below (x, y)."""
        best = None
        for j in range(self.half // 2, self.half + 1) if top else range(self.half // 2):
            lo, hi = self.along[0], self.along[-1]
            for _ in range(18):
                m = (lo + hi) / 2
                lo, hi = (m, hi) if self.at(m, j).x < x else (lo, m)
            v = self.at(lo, j)
            if best is None or abs(v.y - abs(y)) < abs(best.y - abs(y)):
                best = v
        return best.z

    def pane(self, s0, s1, j):
        m, j = (s0 + s1) / 2, j % (2 * self.half); j = min(j, 2 * self.half - 1 - j)
        return next((mat for (a, b), (lo, hi), mat in self.windows if a < m < b and lo <= j < hi), None)

    def build(self, p, step):
        marks = sorted({self.along[0], self.along[-1], *(self.room or ()), *(s for w in self.windows for s in w[0])})
        stations = [s for a, b in zip(marks, marks[1:]) for s in lib.spaced(a, b, step)[:-1]] + [self.along[-1]]
        n = 2 * self.half
        grid = [[p.bm.verts.new(self.at(s, j)) for j in range(n)] for s in stations]
        for i, (s0, s1) in enumerate(zip(stations, stations[1:])):
            centre = self.centre((s0 + s1) / 2)
            inside = self.room and self.room[0] - .01 < s0 and s1 < self.room[1] + .01
            for j in range(n):
                k, glass = (j + 1) % n, self.pane(s0, s1, j)
                f = p.bm.faces.new((grid[i][j], grid[i][k], grid[i + 1][k], grid[i + 1][j]))
                f.normal_update(); f.material_index = p.slot(glass or "LifterSkin")
                c = f.calc_center_median()
                if f.normal.dot(c - centre) < 0:
                    f.normal_flip()
                if not inside:
                    continue
                q = [self.at(s0, j, -.07), self.at(s1, j, -.07), self.at(s1, k, -.07), self.at(s0, k, -.07)]
                middle = sum(q, Vector()) / 4
                if not glass and middle.z > FLOOR - .2:
                    quad(p, q, "Cockpit", centre)
                if glass:                                # the reveal between the outer and the inner opening
                    outer = [self.at(s0, j), self.at(s1, j), self.at(s1, k), self.at(s0, k)]
                    sides = ((0, 1, self.pane(s0, s1, j - 1)), (2, 3, self.pane(s0, s1, j + 1)), (1, 2, i + 2 < len(stations) and self.pane(s1, stations[i + 2], j)), (3, 0, self.pane(stations[i - 1], s0, j)))
                    for a, b, open_side in sides:
                        if not open_side:
                            quad(p, [outer[a], outer[b], q[b], q[a]], "JetDark", sum(outer, Vector()) / 4)
        for (s0, s1), (lo, hi), _ in self.windows:       # raised frames
            ss = [s for s in stations if s0 - 1e-6 <= s <= s1 + 1e-6]
            closed = hi < self.half                      # a pane that reaches the roof line joins its mirror image
            for mirror in (1, -1):
                at = lambda s, j: Vector([a * b for a, b in zip((1, mirror, 1), self.at(s, j, .004))])
                loop = [at(s1, j) for j in range(hi, lo, -1)] + [at(s, lo) for s in ss[::-1]] + [at(s0, j) for j in range(lo + 1, hi + 1)]
                if closed:
                    loop += [at(s, hi) for s in ss[1:]]
                for a, b in zip(loop, loop[1:]):
                    p.cylinder(a, b, .020, "JetDark", sides=8, caps=False)
        return grid

    def plate(self, p, s0, s1, j0, j1, rise=.03, mat="LifterSkin", cut0=0.0, cut1=0.0, step=.12):
        """A raised plate that follows the skin (both sides). cut0, cut1 slant its rear and front edge from j0 to j1, in metres."""
        rows, columns = lib.spaced(0, 1, step / abs(s1 - s0)), lib.spaced(0, 1, 1 / abs(j1 - j0))
        def ring(edge, out):
            pts = []
            corner = lambda u, w: (s0 + cut0 * w + (s1 + cut1 * w - s0 - cut0 * w) * u, j0 + (j1 - j0) * w)
            e = edge / abs(s1 - s0); f = edge / .13 / abs(j1 - j0)
            grid = lambda u, w: (min(1 - e, max(e, u)), min(1 - f, max(f, w)))
            return [[(lambda q: self.at(*q) + self.normal(*q) * out)(corner(*grid(u, w))) for w in columns] for u in rows]
        low, high = ring(0, -.02), ring(.02, rise)
        for mirror in (1, -1):
            flip = lambda v: Vector((v.x, mirror * v.y, v.z))
            for a, b in zip(high, high[1:]):
                for q in range(len(columns) - 1):
                    f = p.poly([flip(a[q]), flip(b[q]), flip(b[q + 1]), flip(a[q + 1])], mat); f.normal_update(); c = f.calc_center_median()
                    if f.normal.dot(c - Vector((c.x, 0, 2.7))) < 0:
                        f.normal_flip()
            rim = lambda g: [flip(r[0]) for r in g] + [flip(v) for v in g[-1][1:]] + [flip(r[-1]) for r in g[-2::-1]] + [flip(v) for v in g[0][-2:0:-1]]
            a, b = rim(low), rim(high); middle = sum(b, Vector()) / len(b)
            for q in range(len(a)):
                t = (q + 1) % len(a)
                f = p.poly([a[q], a[t], b[t], b[q]], mat); f.normal_update()
                if f.normal.dot(f.calc_center_median() - middle) < 0:
                    f.normal_flip()


# keel, chin edge, cheek, chine, sill, window post, roof
HEAD = Hull([
    (2.5, (2.5, 0, 1.08), (2.5, .85, 1.12), (2.5, 1.28, 1.60), (2.5, 1.42, 2.25), (2.5, 1.40, 2.85), (2.5, 1.12, 3.72), (2.5, 0, 3.98)),
    (3.5, (3.5, 0, 1.08), (3.5, .85, 1.12), (3.5, 1.28, 1.60), (3.5, 1.42, 2.25), (3.5, 1.38, 2.84), (3.5, 1.08, 3.74), (3.5, 0, 4.00)),
    (4.5, (4.5, 0, 1.09), (4.5, .82, 1.14), (4.5, 1.26, 1.61), (4.5, 1.40, 2.25), (4.5, 1.36, 2.78), (4.35, 1.04, 3.75), (4.50, 0, 4.02)),
    (5.2, (5.2, 0, 1.13), (5.2, .78, 1.19), (5.2, 1.21, 1.65), (5.2, 1.35, 2.25), (5.2, 1.30, 2.73), (4.98, 1.00, 3.62), (5.24, 0, 3.86)),
    (5.8, (5.8, 0, 1.21), (5.8, .71, 1.27), (5.8, 1.13, 1.72), (5.85, 1.26, 2.24), (5.8, 1.20, 2.67), (5.56, .96, 3.24), (5.84, 0, 3.44)),
    (6.3, (6.28, 0, 1.36), (6.28, .62, 1.42), (6.3, 1.01, 1.83), (6.38, 1.13, 2.23), (6.30, 1.06, 2.59), (6.08, .88, 2.86), (6.36, 0, 2.95)),
    (6.75, (6.62, 0, 1.57), (6.62, .51, 1.62), (6.70, .84, 1.95), (6.86, .94, 2.22), (6.78, .88, 2.49), (6.66, .70, 2.67), (6.82, 0, 2.76)),
    (7.1, (6.80, 0, 1.78), (6.80, .40, 1.81), (6.90, .68, 2.01), (7.10, .77, 2.18), (7.07, .72, 2.40), (7.00, .56, 2.55), (7.12, 0, 2.62)),
    (7.3, (6.90, 0, 1.92), (6.90, .30, 1.94), (7.02, .52, 2.06), (7.26, .60, 2.18), (7.26, .56, 2.34), (7.22, .43, 2.45), (7.32, 0, 2.50)),
    (7.4, (6.96, 0, 2.03), (6.96, .19, 2.04), (7.09, .33, 2.11), (7.35, .39, 2.18), (7.37, .36, 2.27), (7.34, .28, 2.34), (7.42, 0, 2.37)),
    (7.46, (7.03, 0, 2.11), (7.03, .09, 2.12), (7.16, .16, 2.15), (7.40, .19, 2.18), (7.42, .18, 2.22), (7.41, .14, 2.25), (7.46, 0, 2.26))],
    (4, 4, 4, 5, 9, 20), (.0, .05, .03, .03, .05, .09),
    [((4.62, 5.80), (18, 25), "SmokedGlass"), ((4.95, 5.80), (14, 16), "SmokedGlass"),       # side windows
     ((4.95, 6.40), (26, 31), "SmokedGlass"), ((4.95, 6.56), (32, 46), "SmokedGlass")], (3.5, 6.72))      # windscreen: corner and centre panes
# keel, belly edge, lower side, side, shoulder, dome side, arch edge, roof
TORSO = Hull([
    (-7.0, (-6.75, 0, 2.62), (-6.75, .62, 2.64), (-6.78, .84, 2.76), (-6.8, .94, 3.02), (-6.8, .94, 3.24), (-6.75, .84, 3.44), (-6.7, .46, 3.56), (-6.7, 0, 3.58)),
    (-6.6, (-6.6, 0, 2.35), (-6.6, .85, 2.38), (-6.6, 1.10, 2.55), (-6.6, 1.20, 2.95), (-6.6, 1.20, 3.30), (-6.5, 1.08, 3.60), (-6.4, .60, 3.82), (-6.4, 0, 3.86)),
    (-5.0, (-5.0, 0, 1.66), (-5.0, 1.00, 1.70), (-5.0, 1.32, 1.98), (-5.0, 1.42, 2.60), (-5.0, 1.45, 3.20), (-5.0, 1.36, 3.75), (-5.0, .70, 4.12), (-5.0, 0, 4.18)),
    (-3.0, (-3.0, 0, 1.19), (-3.0, 1.05, 1.23), (-3.0, 1.42, 1.60), (-3.0, 1.50, 2.40), (-3.0, 1.55, 3.20), (-3.0, 1.46, 3.85), (-3.0, .74, 4.46), (-3.0, 0, 4.55)),
    (-1.0, (-1.0, 0, 1.12), (-1.0, 1.08, 1.16), (-1.0, 1.45, 1.55), (-1.0, 1.52, 2.40), (-1.0, 1.56, 3.20), (-1.0, 1.47, 3.90), (-1.0, .76, 4.72), (-1.0, 0, 4.84)),
    (1.0, (1.0, 0, 1.12), (1.0, 1.08, 1.16), (1.0, 1.45, 1.55), (1.0, 1.52, 2.40), (1.0, 1.52, 3.20), (1.0, 1.42, 3.92), (1.0, .72, 4.84), (1.0, 0, 4.98)),
    (2.4, (2.4, 0, 1.08), (2.4, 1.00, 1.12), (2.4, 1.40, 1.56), (2.4, 1.48, 2.35), (2.4, 1.46, 3.12), (2.35, 1.34, 3.82), (2.2, .68, 4.72), (2.25, 0, 4.86)),
    (3.4, (3.2, 0, 1.06), (3.2, .93, 1.10), (3.2, 1.35, 1.58), (3.25, 1.47, 2.30), (3.3, 1.44, 3.02), (3.42, 1.25, 3.76), (3.35, .66, 4.38), (3.52, 0, 4.54)),
    (4.3, (3.6, 0, 1.05), (3.6, .88, 1.09), (3.6, 1.32, 1.58), (3.7, 1.455, 2.27), (3.9, 1.42, 2.90), (4.25, 1.10, 3.72), (4.62, .62, 3.94), (4.80, 0, 4.06))],
    (4, 4, 6, 5, 5, 8, 6), (.0, .06, .03, .03, .04, .10, .03),
    [((2.55, 4.00), (25, 31), "Glass"), ((2.55, 4.08), (32, 38), "Glass")])


def roof(x, y):
    return TORSO.height(x, y)


def belly(x, y):
    return (HEAD if x > 3.55 else TORSO).height(x, y, False)


def flank(x, z):
    """Half width of the head at height z."""
    return min((HEAD.at(x, j) for j in range(HEAD.half + 1)), key=lambda v: abs(v.z - z) + (1 if v.y < .3 else 0)).y


def quad(p, points, mat, towards):
    """A quad that faces the point towards."""
    f = p.poly(points, mat); f.normal_update()
    if f.normal.dot(Vector(towards) - f.calc_center_median()) < 0:
        f.normal_flip()
    return f


def fuselage(p):
    grid = HEAD.build(p, .11)
    middle = p.bm.verts.new(sum((v.co for v in grid[-1]), Vector()) / len(grid[-1]) + Vector((.02, 0, 0)))
    for a, b in zip(grid[-1], grid[-1][1:] + grid[-1][:1]):                                  # tip of the beak
        f = p.bm.faces.new((a, b, middle)); f.normal_update(); f.material_index = p.slot("LifterSkin")
        if f.normal.x < 0:
            f.normal_flip()
    for s in HEAD.room:                                  # rear and front bulkhead of the cockpit
        ring, middle = [HEAD.at(s, j, -.07) for j in range(2 * HEAD.half)], HEAD.centre(s)
        for a, b in zip(ring, ring[1:] + ring[:1]):
            quad(p, [a, b, (b + middle) / 2, (a + middle) / 2], "Cockpit", (5, 0, 2.6))
    grid = TORSO.build(p, .16)
    middle = p.bm.verts.new((-6.72, 0, 3.1))
    for a, b in zip(grid[0], grid[0][1:] + grid[0][:1]):
        f = p.bm.faces.new((a, b, middle)); f.normal_update(); f.material_index = p.slot("JetDark")
        if f.normal.x > 0:
            f.normal_flip()
    rim = [TORSO.at(TORSO.along[-1], j) for j in range(2 * TORSO.half)]
    for a, b in zip(rim, rim[1:] + rim[:1]):             # seam where the hold takes over from the head
        p.cylinder(a, b, .030, "LifterSkin", sides=8, caps=False)
    inner = [Vector((v.x + .10, v.y * .93, v.z - (.12 if v.z > 3 else -.05))) for v in rim]
    for a, b, c, d in zip(rim, rim[1:] + rim[:1], inner[1:] + inner[:1], inner):
        quad(p, [a, b, c, d], "JetDark", (9, 0, 2.7))
    # raised plates, all of them large
    HEAD.plate(p, 4.30, 6.85, 8.4, 12.2, .075, cut0=.35, cut1=-.50)                          # cheek armour
    HEAD.plate(p, 3.75, 4.55, 9, 24, .022)                                                   # crew door


def seat(p, y, eyes):
    """Ejection seat with its pilot. eyes: the camera sits in this helmet, so it carries nothing in front of the face."""
    lean = Matrix.Rotation(-.20, 3, "Y")
    p.box((4.82, y, 3.02), (.16, .54, 1.12), "Cockpit", .05, lean); p.box((5.08, y, 2.56), (.60, .54, .16), "Cockpit", .05)
    p.box((4.74, y, 3.52), (.15, .36, .28), "JetDark", .05, lean); p.box((5.02, y, 2.33), (.46, .40, .34), "JetDark", .03)
    for s in (-.23, .23):
        p.box((5.06, y + s * 1.28, 2.66), (.56, .05, .10), "BareMetal", .015); p.cylinder((4.72, y + s, 2.2), (4.60, y + s, 3.7), .025, "BareMetal", sides=10)
    p.box((4.97, y, 3.00), (.25, .44, .60), "FlightSuit", .10, lean); p.box((5.04, y, 2.98), (.17, .37, .40), "Rubber", .05, lean)
    for s in (-.11, .11):
        p.box((5.135, y + s, 3.02), (.012, .045, .46), "PaintAmber", .003, lean)
    p.box((5.16, y, 2.92), (.03, .07, .07), "BareMetal", .01, lean); p.box((5.12, y, 2.70), (.12, .30, .12), "JetDark", .03)
    p.cylinder((5.02, y, 3.22), (5.05, y, 3.34), .075, "FlightSuit", sides=16)
    x, z = 5.13, 3.47
    p.lathe((x, y, z), [(.01, .155)] + [(.148 * math.sin(t), .155 * math.cos(t)) for t in (math.pi * k / 14 for k in range(1, 14))] + [(.01, -.155)], "Helmet", 32)
    if not eyes:
        p.lathe((x + .030, y, z + .012), [(.140 * math.sin(t), .140 * math.cos(t)) for t in (math.pi * k / 16 for k in range(5, 11))], "Glass", 32)
        p.box((x + .125, y, z - .095), (.10, .11, .11), "Rubber", .035); p.cylinder((x + .16, y + .02, z - .12), (5.20, y + .13, 3.05), .020, "Rubber", sides=10)
    for s in (-1, 1):                                    # arms on stick and throttle, legs to the pedals
        shoulder, elbow, hand = Vector((4.99, y + s * .235, 3.17)), Vector((5.16, y + s * .33, 2.87)), Vector((5.52, y + s * .24, 2.80))
        p.cylinder(shoulder, elbow, .070, "FlightSuit", .056, 16); p.cylinder(elbow, hand, .055, "FlightSuit", .038, 16)
        p.lathe(shoulder, [(.01, .085), (.06, .06), (.082, 0), (.06, -.06), (.01, -.085)], "FlightSuit", 16); p.lathe(elbow, [(.01, .06), (.043, .043), (.058, 0), (.043, -.043), (.01, -.06)], "FlightSuit", 14)
        p.box(hand + Vector((.05, 0, 0)), (.10, .075, .055), "Rubber", .02)
        for k in range(4):
            q = hand + Vector((.10, (-1.5 + k) * .019, .004)); p.cylinder(q, q + Vector((.040, 0, -.030)), .011, "Rubber", .009, 8)
        knee, foot = Vector((5.52, y + s * .15, 2.72)), Vector((5.86, y + s * .15, 2.30))
        p.cylinder((5.06, y + s * .11, 2.68), knee, .088, "FlightSuit", .070, 16); p.cylinder(knee, foot, .068, "FlightSuit", .050, 14)
        p.box(foot + Vector((.05, 0, -.03)), (.26, .10, .10), "Rubber", .03); p.box(foot + Vector((.16, 0, .06)), (.03, .12, .20), "BareMetal", .01, Matrix.Rotation(-.3, 3, "Y"))
        p.cylinder((hand.x + .07, hand.y, 2.42), (hand.x + .07, hand.y, 2.84), .016, "JetDark", sides=10); p.box((hand.x + .07, hand.y, 2.46), (.20, .13, .10), "JetDark", .02)


# Screens of the instrument panel: centre, width, height, cell of T_CockpitDisplay (4 x 2)
TILT = -.30                                              # the board leans away from the pilots
SCREENS = []


def board(y, z, out=0.0):
    """Point on the instrument board; out: towards the pilots."""
    turn = Matrix.Rotation(TILT, 3, "Y")
    return Vector((6.02, y, 2.84)) + turn @ Vector((-out, 0, z))


def cockpit(p):
    first = len(p.bm.verts)
    SCREENS.clear()
    turn = Matrix.Rotation(TILT, 3, "Y")
    lift = -SHIFT                                        # floor and door are written in aircraft coordinates
    xs = lib.spaced(3.6, 6.5, .25)
    for x0, x1 in zip(xs, xs[1:]):
        half = lambda x: max(.05, flank(x, FLOOR) - .06)
        quad(p, [Vector(q) + lift for q in ((x0, -half(x0), FLOOR), (x1, -half(x1), FLOOR), (x1, half(x1), FLOOR), (x0, half(x0), FLOOR))], "JetDark", Vector((x0, 0, 9)) + lift)
    p.box((3.88, 0, 2.90), (.05, .74, 1.45), "JetDark", .02)
    for y in (EYE[1], -EYE[1]):
        seat(p, y, y > 0)
    p.box(board(0, -.03, -.07), (.12, 1.76, .46), "Cockpit", .03, turn)                       # board, cowl and its padded lip
    p.box((6.19, 0, 3.085), (.56, 1.50, .055), "Cockpit", .02, Matrix.Rotation(.10, 3, "Y"))
    p.box((6.56, 0, 3.02), (.36, .86, .05), "Cockpit", .02, Matrix.Rotation(.10, 3, "Y"))           # cowl under the windscreen
    p.cylinder((5.915, -.82, 3.105), (5.915, .82, 3.105), .030, "Rubber", sides=12)
    cells = [(EYE[1] + .27, 1), (EYE[1] + .005, 0), (EYE[1] - .26, 2), (.0, 4), (-EYE[1] + .26, 3), (-EYE[1] - .005, 0), (-EYE[1] - .27, 5)]
    for y, cell in cells:
        wide, high = (.215, .235) if cell != 4 else (.19, .235)
        p.box(board(y, .05, .012), (.035, wide + .045, high + .050), "JetDark", .008, turn)
        SCREENS.append((board(y, .05, .0315) + SHIFT, wide, high, cell))
        a = [board(y + e * wide / 2, .05 + h * high / 2, .0315) for e, h in ((1, -1), (-1, -1), (-1, 1), (1, 1))]
        quad(p, a, "CockpitDisplay", (5.0, y, 3.3))
        for k in range(5):                               # bezel keys
            for e in (-1, 1):
                p.box(board(y + e * (wide / 2 + .013), .05 + (k - 2) * .042, .033), (.008, .013, .020), "Cockpit", .002, turn)
            p.box(board(y + (k - 2) * .038, .05 - high / 2 - .014, .033), (.008, .020, .012), "Cockpit", .002, turn)
    for y in (EYE[1], -EYE[1]):                          # control strip, standby dials
        for k in range(9):
            p.cylinder(board(y - .24 + k * .06, -.155, -.005), board(y - .24 + k * .06, -.155, .030), .012, "BareMetal" if k % 3 else "PaintAmber", .010, 10)
            p.box(board(y - .24 + k * .06, -.205, .006), (.02, .032, .020), "ScreenGreen" if k in (1, 6) else "LightWarm" if k == 4 else "Cockpit", .003, turn)
        # head-up display: the frame, and symbols as hairline bars
        base = Vector((5.93, y, 3.12))
        p.box(base + Vector((.03, 0, .02)), (.20, .20, .07), "JetDark", .015)
        for e in (-.115, .115):
            p.cylinder(base + Vector((-.02, e, .03)), base + Vector((-.11, e, .47)), .0055, "JetDark", sides=8)
        p.cylinder(base + Vector((-.11, -.115, .47)), base + Vector((-.11, .115, .47)), .0045, "JetDark", sides=8)
        def bar(y0, z0, y1, z1, wide=.0016):
            hud = lambda a, b: base + Vector((-.075 - (b - .20) * .206, a, b + .10))      # the cross sits level with the eyes
            a, b = hud(y0, z0), hud(y1, z1)
            n = (b - a).cross(Vector((1, 0, 0))).normalized() * wide / 2
            quad(p, [a - n, b - n, b + n, a + n], "HudGreen", (5.0, y, 3.4))
        for z, half in ((.27, .040), (.31, .030), (.19, .030), (.15, .026)):
            for e in (-1, 1):
                bar(e * .016, z, e * (.016 + half), z); bar(e * (.016 + half), z, e * (.016 + half), z - .006 if z > .23 else z + .006)
        for e in (-1, 1):
            bar(e * .012, .23, e * .032, .23, .0022); bar(e * .012, .23, 0, .222, .0022)
            bar(e * .086, .14, e * .086, .32); bar(e * .086, .23, e * .094, .235); bar(e * .086, .23, e * .094, .225)
            for k in range(10):
                bar(e * .086, .14 + k * .02, e * (.079 if k % 2 else .074), .14 + k * .02)
        for k in range(-4, 5):
            a, b = k * .11, .125
            bar(b * math.sin(a), .215 + b * math.cos(a), (b - (.010 if k % 2 == 0 else .006)) * math.sin(a), .215 + (b - (.010 if k % 2 == 0 else .006)) * math.cos(a))
    p.box((5.42, 0, 2.48), (.86, .30, .66), "Cockpit", .04); p.box((5.36, 0, 2.825), (.60, .25, .02), "JetDark", .006)   # centre pedestal
    for y in (-.06, .06):
        p.cylinder((5.40, y, 2.82), (5.50, y, 2.98), .012, "BareMetal", sides=10); p.box((5.505, y, 2.99), (.05, .08, .04), "Rubber", .015)
    for k in range(14):
        p.box((5.12 + .04 * (k // 2), (-.09 if k % 2 else .09), 2.842), (.022, .040, .018), ("Cockpit", "BareMetal", "PaintAmber", "Cockpit", "PaintRed")[k % 5], .004)
    for s in (-1, 1):                                    # side consoles, grab handles, frame padding
        p.box((5.0, s * .98, 2.55), (1.4, .24, .34), "Cockpit", .04)
        for k in range(16):
            p.box((4.66 + .07 * (k // 2), s * (.93 + .10 * (k % 2)), 2.735), (.035, .050, .028), ("JetDark", "BareMetal", "JetDark", "PaintAmber")[k % 4], .005)
    p.box((4.45, 0, 3.98), (.62, .40, .10), "Cockpit", .03)                                  # overhead panel
    for k in range(24):
        p.box((4.26 + .075 * (k // 4), -.14 + .093 * (k % 4), 3.915), (.022, .045, .035), ("JetDark", "BareMetal", "JetDark", "PaintRed", "JetDark", "ScreenGreen")[k % 6], .004)
    p.bm.verts.ensure_lookup_table()
    for v in p.bm.verts[first:]:
        v.co += SHIFT


def nacelle(p):
    """One engine on the back: a square intake turned towards the spine, its lower lip far ahead, running into a round barrel."""
    y0, z0 = NACELLE_Y, NACELLE_Z
    front, n = -1.75, 64
    def ring(x, r, square, rake=0.0):
        out, roll = [], math.radians(-24) * min(1, square * 1.5)
        for j in range(n):
            a = TAU * j / n; c, d = math.cos(a), math.sin(a); m = max(abs(c), abs(d))
            q = r * (1 - square + square * min(1 / m, 1.27)); u, v = q * c, q * d
            u, v = u * math.cos(roll) - v * math.sin(roll), u * math.sin(roll) + v * math.cos(roll)
            out.append((x - rake * v, y0 + u, z0 + v))
        return out
    xs, rs = (-6.60, -5.40, -3.80, -2.60, front), (.57, .73, .80, .77, .72)
    square = lambda x: max(0, min(1, (x + 4.6) / 2.6)); rake = lambda x: .72 * max(0, min(1, (x + 4.0) / 2.0))
    p.loft([ring(x, spline(xs, rs, x), square(x), rake(x)) for x in lib.spaced(xs[0], front, .15)], lambda c, m, i: "LifterSkin", caps=False)
    lip = [ring(front, .72, 1, .72), ring(front + .05, .715, 1, .72), ring(front + .05, .685, 1, .72), ring(front - .08, .665, 1, .72)]
    p.loft(lip, lambda c, m, i: "BareMetal", caps=False)
    p.loft([lip[-1], ring(-2.9, .63, .7, .45), ring(-4.3, .60, 0)], lambda c, m, i: "JetDark", caps=False)
    p.cylinder((-4.36, y0, z0), (-4.32, y0, z0), .62, "Rubber", sides=40)
    for k in range(20):                                  # compressor face
        turn = Matrix.Rotation(TAU * k / 20, 3, "X")
        p.box(Vector((-4.24, y0, z0)) + turn @ Vector((0, 0, .36)), (.03, .15, .46), "BladeMetal", 0, turn @ Matrix.Rotation(.75, 3, "Z"))
    p.cylinder((-4.35, y0, z0), (-3.95, y0, z0), .17, "BareMetal", .02, 24)
    p.loft([ring(-6.60, .57, 0), ring(-6.61, .60, 0), ring(-6.72, .60, 0), ring(-6.72, .54, 0)], lambda c, m, i: "BareMetal", caps=False)
    for k in range(16):                                  # nozzle petals
        turn = Matrix.Rotation(TAU * k / 16, 3, "X")
        def petal(x, d, w):
            return [Vector((x, y0, z0)) + turn @ Vector((0, e * w, d - o)) for e, o in ((-1, 0), (1, 0), (1, .03), (-1, .03))]
        p.loft([petal(-6.70, .575, .104), petal(NOZZLE_X, .47, .084)], lambda c, m, i: "HotMetal")
    p.cylinder((-6.55, y0, z0), (-6.53, y0, z0), .56, "Rubber", sides=40)
    for r, m in ((.44, "HotMetal"), (.32, "JetBurner"), (.16, "JetDark")):
        p.cylinder((-6.55, y0, z0), (-6.62 - .4 * (.44 - r), y0, z0), r, m, sides=32)


def section(n=18):
    """Closed aerofoil outline (chord fraction, height -1..1) from the leading edge over the top: blunt nose, flatter below."""
    top = []
    for k in range(n + 1):
        u = (1 - math.cos(math.pi * k / n)) / 2
        top.append((u, 5 * 2 * (.2969 * math.sqrt(u) - .1260 * u - .3516 * u * u + .2843 * u ** 3 - .1036 * u ** 4) + .02))
    return top + [(u, -v * .72) for u, v in top[::-1]][:-1]


def surface(p, rows, step=.16, place=None, tip="LifterSkin", reach=None):
    """Lofts an aerofoil through (span y, leading edge x, trailing edge x, z, thickness) rows."""
    shape, rings = section(), []
    ys = lib.spaced(*(reach or (rows[0][0], rows[-1][0])), step)
    for y in ys:
        le, te, z, h = rib(rows, y)
        ring = [Vector((le + (te - le) * u, y, z + v * h / 2)) for u, v in shape]
        rings.append([place @ q for q in ring] if place else ring)
    p.loft(rings, lambda c, n, i: "LifterSkin" if i >= 0 else tip)


# y, leading edge x, trailing edge x, height, thickness
WING = [(1.10, 3.05, -5.20, 3.48, 1.30), (2.20, 2.40, -5.05, 3.56, 1.16), (3.60, 1.52, -4.55, 3.55, .96), (5.00, .62, -4.02, 3.40, .76), (6.40, -.42, -3.60, 3.10, .52), (7.40, -1.45, -3.90, 2.84, .32), (8.50, -2.75, -4.55, 2.62, .17), (9.40, -3.95, -5.25, 2.50, .06)]


def rib(rows, y):
    ys = [q[0] for q in rows]
    return [spline(ys, [q[k] for q in rows], y) for k in range(1, 5)]


def wing_z(x, y, top=True):
    le, te, z, h = rib(WING, abs(y))
    u = min(1, max(0, (le - x) / (le - te))); shape = section(); half = shape[:len(shape) // 2]
    for (a, v), (b, w) in zip(half, half[1:]):
        if a <= u <= b:
            q = v + (w - v) * (u - a) / max(1e-6, b - a); break
    return z + (q if top else -.66 * q) * h / 2


def inner_wing():
    p = lib.Part("LifterWing")
    surface(p, WING, .15, tip="JetDark", reach=(WING[0][0], FOLD_Y))
    p.mirror_y()
    return p


def cut_fans(ob):
    import bpy
    cutter = lib.Part("LifterCutter")
    for x, y, r in FANS:
        for s in (1, -1):
            cutter.cylinder((x, s * y, 1), (x, s * y, 6), r + .10, "LifterSkin", sides=72)
    tool = cutter.build()
    m = ob.modifiers.new("Fans", "BOOLEAN"); m.operation, m.object, m.solver = "DIFFERENCE", tool, "EXACT"
    mesh = bpy.data.meshes.new_from_object(ob.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    ob.modifiers.clear(); old, ob.data = ob.data, mesh
    bpy.data.meshes.remove(old); bpy.data.meshes.remove(tool.data); mesh.name = ob.name


def fan_duct(p, x, y, r):
    def wall(a, top_side):                               # the lip follows the curved wing skin
        c, s = math.cos(a), math.sin(a); return wing_z(x + r * c, y + r * s, top_side)
    n, rows = 96, []
    for dr, side, dz in ((.17, True, .004), (.13, True, .045), (.05, True, .040), (0, True, -.05)):
        rows.append([Vector((x + (r + dr) * math.cos(a), y + (r + dr) * math.sin(a), wall(a, True) + dz)) for a in (TAU * j / n for j in range(n))])
    rows.append([Vector((x + r * math.cos(a), y + r * math.sin(a), duct_z(3.720))) for a in (TAU * j / n for j in range(n))])
    for dr, dz in ((0, .06), (.05, -.035), (.13, -.035), (.17, .0)):
        rows.append([Vector((x + (r + dr) * math.cos(a), y + (r + dr) * math.sin(a), wall(a, False) + dz)) for a in (TAU * j / n for j in range(n))])
    p.loft([q[::-1] for q in rows], lambda c, nn, i: "JetDark" if math.hypot(c.x - x, c.y - y) < r + .02 else "BareMetal" if c.z > duct_z(3.720) else "LifterSkin", caps=False)
    for z in (3.520, duct_z(3.880)):
        p.lathe((x, y, 0), [(r - .015, z + .035), (r - .035, z + .015), (r - .035, z - .015), (r - .015, z - .035)], "PaintAmber" if z > duct_z(3.760) else "BareMetal", 72)
    p.lathe((x, y, 0), [(.02, duct_z(4.080)), (.16, duct_z(4.060)), (.27, duct_z(4.000)), (.30, duct_z(3.920)), (.30, duct_z(3.880)), (.02, duct_z(3.880))], "LifterSkin", 40)                 # upper bearing on three beams
    for k in range(3):
        a = TAU * k / 3 + .5; turn = Matrix.Rotation(a, 3, "Z")
        p.box(Vector((x, y, duct_z(3.960))) + turn @ Vector(((r + .28) / 2, 0, 0)), (r - .26, .10, .12), "BareMetal", .03, turn)
        p.box(Vector((x, y, duct_z(3.430))) + turn @ Vector(((r + .20) / 2, 0, 0)), (r - .18, .08, .14), "BareMetal", .02, turn)
    p.lathe((x, y, 0), [(.02, duct_z(3.460)), (.26, duct_z(3.450)), (.27, duct_z(3.360)), (.18, duct_z(3.290)), (.02, duct_z(3.270))], "JetDark", 40)
    for k in range(9):                                   # intake louvres, open; vectoring vanes in the exhaust
        q = (k - 4) * .30; half = math.sqrt(max(.02, (r - .03) ** 2 - q * q))
        p.box((x + q, y, duct_z(4.025) - .012 * abs(k - 4)), (.17, 2 * half, .018), "LifterSkin", .004, Matrix.Rotation(-.95, 3, "Y"))
    for k in range(7):
        q = (k - 3) * .38; half = math.sqrt(max(.02, (r - .03) ** 2 - q * q))
        p.box((x + q, y, duct_z(3.480)), (.13, 2 * half, .020), "BareMetal", .005, Matrix.Rotation(1.25, 3, "Y"))


def tail(p):
    """A canted fin and a level one on each engine."""
    lean = Matrix.Translation((0, NACELLE_Y + .18, NACELLE_Z + .50)) @ Matrix.Rotation(math.radians(66), 4, "X")
    surface(p, [(-.10, -4.55, -6.45, 0, .24), (.40, -4.95, -6.60, 0, .19), (1.6, -5.90, -7.00, 0, .12), (2.65, -6.75, -7.40, 0, .06)], .14, lean)
    level = Matrix.Translation((0, NACELLE_Y + .50, NACELLE_Z + .02)) @ Matrix.Rotation(math.radians(-6), 4, "X")
    surface(p, [(0, -4.70, -6.30, 0, .20), (.40, -5.00, -6.40, 0, .16), (1.5, -5.80, -6.70, 0, .10), (2.35, -6.40, -6.95, 0, .05)], .14, level)
    p.box(lean @ Vector((-7.05, 2.66, 0)), (.16, .05, .05), "LightRed", .01)


def shoulder(p):
    """The arch band runs from the roof over the hold and down in front of the wing root, where it frames a tall air intake."""
    path = [((1.62, 0, 5.02), (0, 0, 1), .34), ((1.64, .70, 4.90), (0, .45, .9), .34), ((1.92, 1.10, 4.42), (0, .82, .57), .36), ((2.30, 1.52, 4.02), (0, .80, .60), .40), ((2.72, 1.98, 3.74), (.2, .80, .50), .46), ((3.02, 2.16, 3.30), (.3, .95, 0), .50), ((3.00, 2.08, 2.80), (.3, .95, -.2), .50), ((2.78, 1.86, 2.36), (.2, .80, -.55), .46), ((2.50, 1.46, 2.08), (0, .5, -.85), .40)]
    ts = [float(k) for k in range(len(path))]
    rings = []
    for t in lib.spaced(0, len(path) - 1, .2):
        at = Vector([spline(ts, [q[0][c] for q in path], t) for c in range(3)]); out = Vector([spline(ts, [q[1][c] for q in path], t) for c in range(3)]).normalized(); w = spline(ts, [q[2] for q in path], t)
        fore = (Vector((1, 0, 0)) - out * out.x).normalized()
        rings.append([at + fore * a * w + out * b for a, b in ((-.5, -.14), (-.5, .03), (-.38, .07), (.38, .07), (.5, .03), (.5, -.14))])
    p.loft(rings, lambda c, n, i: "LifterSkin")
    p.loft([[Vector((x, y, z)) for y, z in ((1.05, z0), (y1, z0 + .12), (y1 + .02, 3.1), (y1, z1 - .55), (1.05, z1))] for x, y1, z0, z1 in ((-.6, 1.45, 2.55, 3.8), (1.2, 1.84, 2.30, 3.9), (2.58, 2.00, 2.18, 3.92))], lambda c, n, i: "JetDark" if n.x > .7 else "LifterSkin")
    for k in range(7):                                   # vanes of the intake
        z = 2.44 + k * .22; p.box((2.74, 1.70, z), (.24, .56, .030), "BareMetal", .006, Matrix.Rotation(-.35, 3, "Y"))
    p.box((2.60, 1.38, 3.0), (.10, .04, 1.4), "JetDark", .01)


def armour(p):
    """Parts of the port half below and behind the wing."""
    p.box((-2.35, 1.62, 1.46), (2.30, .86, .74), "LifterSkin", .16, taper=(1.25, 1.0)); p.box((2.15, 1.58, 1.78), (1.25, .46, .62), "LifterSkin", .12, taper=(1.2, 1.0))            # wheel and forward pods
    for y in (2.75, 5.35):                               # flap tracks
        te = rib(WING, y)[1]; p.box((te + .55, y, wing_z(te + .55, y, False) - .05), (1.25, .10, .15), "LifterSkin", .04, taper=(1.12, 1))
    q = HEAD.at(6.6, 12); p.cylinder(q, q + Vector((.75, .10, -.02)), .016, "BareMetal", .008, 10)               # air data probe
    p.box((3.2, .55, belly(3.2, .55) - .005), (.20, .16, .05), "LightCool", .02)


def middle(p):
    """Parts on the centre line."""
    surface(p, [(-1.62, -3.35, -5.05, 4.98, .16), (0, -3.15, -5.15, 5.02, .20), (1.62, -3.35, -5.05, 4.98, .16)], .18)                    # bridge between the engines, grille below it
    for k in range(23):
        y = -1.32 + k * .12; p.box((-3.75, y, 4.66), (.34, .022, .66), "BareMetal" if k % 6 == 0 else "JetDark", .004)
    p.box((-4.05, 0, 4.62), (.10, 2.8, .66), "Rubber")
    p.box((1.05, 0, roof(1.05, 0) + .005), (.62, .52, .05), "LifterSkin", .02)               # roof vent
    for k in range(4):
        p.box((.84 + k * .14, 0, roof(1.05, 0) + .03), (.075, .40, .035), "JetDark", .006, Matrix.Rotation(.5, 3, "Y"))
    p.cylinder((-1.2, 0, roof(-1.2, 0) - .02), (-1.2, 0, roof(-1.2, 0) + .06), .05, "LightRed", .03, 16)
    p.box((-.4, 0, roof(-.4, 0) + .13), (.32, .022, .30), "JetDark", .006, taper=(.45, 1), shift=(-.12, 0))
    # mouth under the beak: dark recess with the gun
    p.box((6.76, 0, 1.86), (.30, .40, .17), "JetDark", .05)
    for y in (-.05, .05):
        p.cylinder((6.8, y, 1.85), (7.22, y, 1.84), .024, "JetDark", .020, 14); p.cylinder((7.16, y, 1.84), (7.28, y, 1.84), .032, "BareMetal", .030, 14); p.cylinder((7.278, y, 1.84), (7.283, y, 1.84), .016, "Rubber", sides=10)
    x = 6.0; p.lathe((x, 0, belly(x, 0) - .03), [(.01, .15)] + [(.145 * math.sin(t), .15 * math.cos(t)) for t in (math.pi * k / 10 for k in range(1, 10))] + [(.01, -.15)], "Glass", 28)
    p.cylinder((1.4, 0, belly(1.4, 0) + .02), (1.4, 0, belly(1.4, 0) - .06), .05, "LightRed", .03, 16)
    for y in (-.98, .98):                                # ramp edges
        q = [Vector((x, y * (1 - .02 * k), belly(x, 1) - .002)) for k, x in enumerate(lib.spaced(-3.1, -6.5, .5))]
        for c, d in zip(q, q[1:]):
            p.cylinder(c, d, .014, "Rubber", sides=6, caps=False)


def body():
    p = lib.Part("LifterBody")
    for fan in FANS:
        fan_duct(p, *fan)
    nacelle(p); tail(p); shoulder(p); armour(p)
    p.mirror_y()
    fuselage(p); middle(p); cockpit(p)
    return p


def tips():
    """The blades, spread. The parked aircraft folds them (fold())."""
    p = lib.Part("LifterTips")
    surface(p, WING, .12, tip="JetDark", reach=(FOLD_Y + .03, WING[-1][0]))
    p.box((-4.2, 9.39, 2.50), (.14, .06, .06), "LightRed", .015)
    for x in (-.75, -1.55, -2.35, -3.1):                  # hinge lugs, seen when folded
        p.box((x, FOLD_Y + .05, wing_z(x, FOLD_Y, False) + .05), (.16, .16, .09), "BareMetal", .02)
    p.mirror_y()
    return p


def gear():
    p = lib.Part("LifterGear")
    x, r = MAIN_WHEEL
    p.cylinder((x + .10, 1.52, 1.62), (x, 1.62, .92), .115, "BareMetal", sides=20); p.cylinder((x, 1.62, .98), (x, 1.62, r), .082, "WheelHub", sides=20)
    p.box((x, 1.62, r + .02), (1.10, .13, .15), "BareMetal", .04)
    for a in (-.46, .46):
        p.cylinder((x + a, 1.26, r), (x + a, 1.98, r), .055, "BareMetal", sides=16)
    p.cylinder((x + 1.0, 1.45, 1.50), (x + .05, 1.60, .78), .048, "BareMetal", sides=12)
    for z in (.72, .86, 1.0):
        p.cylinder((x + .13, 1.64, z), (x + .13, 1.67, z + .10), .014, "Rubber", sides=8)
    for s in (-1, 1):
        y = 1.62 + s * .25
        for a in (-.46, .46):
            tyre(p, x + a, y, r, .24)
    p.box((x + .1, 1.22, .98), (1.55, .035, .56), "LifterSkin", .01, Matrix.Rotation(-.12, 3, "X")); p.box((x + .1, 2.10, 1.02), (1.55, .035, .52), "LifterSkin", .01, Matrix.Rotation(.30, 3, "X"))
    p.mirror_y()
    x, r = NOSE_WHEEL
    p.cylinder((x - .12, 0, 1.45), (x - .02, 0, .78), .095, "BareMetal", sides=20); p.cylinder((x - .02, 0, .86), (x, 0, r), .066, "WheelHub", sides=18)
    p.cylinder((x, -.28, r), (x, .28, r), .045, "BareMetal", sides=14); p.cylinder((x - .95, 0, 1.36), (x - .05, 0, .82), .040, "BareMetal", sides=12)
    p.box((x + .13, 0, .98), (.10, .20, .16), "JetDark", .03); p.cylinder((x + .17, 0, .98), (x + .20, 0, .98), .075, "LightCool", sides=20)
    p.box((x + .02, 0, .62), (.16, .26, .07), "BareMetal", .02)
    for y in (-.19, .19):
        tyre(p, x, y, r, .19)
        p.box((x - .30, math.copysign(.40, y), 1.13), (1.25, .030, .46), "LifterSkin", .01, Matrix.Rotation(math.copysign(.16, -y), 3, "X"))
    return p


def tyre(p, x, y, r, w):
    """Tyre with rounded shoulders and grooves, bolted hub."""
    half = [(.60, -.50), (.80, -.50), (.93, -.42), (.985, -.28), (1.0, -.19), (.972, -.185), (.972, -.145), (1.0, -.14), (1.0, -.02), (.972, -.015)]
    profile = half + [(a, -b) for a, b in half[::-1]]
    n, rows = 40, []
    for a, b in profile:
        rows.append([Vector((x + r * a * math.cos(t), y + b * w, r + r * a * math.sin(t))) for t in (TAU * k / n for k in range(n))])
    p.loft([q[::-1] for q in rows], lambda c, nn, i: "Rubber", caps=False)
    for s in (-1, 1):
        p.cylinder((x, y, r), (x, y + s * w * .44, r), r * .62, "WheelHub", sides=32); p.cylinder((x, y + s * w * .44, r), (x, y + s * w * .60, r), r * .20, "BareMetal", r * .15, 20)
        for k in range(10):
            t = TAU * k / 10; c = (x + r * .42 * math.cos(t), r + r * .42 * math.sin(t))
            p.cylinder((c[0], y + s * w * .43, c[1]), (c[0], y + s * w * .47, c[1]), .017, "BareMetal", sides=6)


def fold(mesh):
    """Turns the spread outer wings up about their hinges."""
    for v in mesh.vertices:
        s = 1 if v.co.y > 0 else -1
        turn = Matrix.Rotation(math.radians(s * FOLD_DEG), 3, "X"); hinge = Vector((0, s * FOLD_Y, FOLD_Z))
        v.co = hinge + turn @ (v.co - hinge)
    mesh.update()


def project(ob, plan=False):
    """plan: only the views from above and below.
    Skin faces take the view they face in the sheet painted by make_lifter_textures.py; each screen shows one cell of its sheet."""
    import make_lifter_textures as sheet
    me, layer = ob.data, ob.data.uv_layers[0].data
    names = [m.name for m in me.materials]
    for f in me.polygons:
        name = names[f.material_index]
        if name == "LifterSkin":
            n = f.normal
            view = ("top" if n.z > 0 else "bottom") if plan or abs(n.z) > .55 else ("left" if n.y > 0 else "right")
            for li in f.loop_indices:
                layer[li].uv = sheet.uv(view, *me.vertices[me.loops[li].vertex_index].co)
        elif name == "CockpitDisplay":
            at, wide, high, cell = min(SCREENS, key=lambda q: (q[0] - f.center).length)
            for li in f.loop_indices:
                q = me.vertices[me.loops[li].vertex_index].co - at
                u, v = .5 - q.y / wide, .5 + q.z / (high * math.cos(TILT))     # the pilots look towards +x: port is on their left
                layer[li].uv = ((cell % 4 + min(1, max(0, u))) / 4, 1 - (cell // 4 + 1 - min(1, max(0, v))) / 2)


# preview and layout: x, y, heading in degrees
PARKED = [(-22.5, 16.8, -38), (-39.5, 16.2, -38), (-22.5, -16.8, 38), (-39.5, -16.2, 38)]
ASSETS = ("SM_AssaultLifter", "SM_AssaultLifter_Flight")


def join(name, parts):
    """One object from copies of parts; parts maps an object to a function that changes its mesh, or None."""
    import bpy
    copies = []
    for source, change in parts:
        c = bpy.data.objects.new(name, source.data.copy()); bpy.data.collections["Lifter"].objects.link(c)
        if change:
            change(c.data)
        copies.append(c)
    with bpy.context.temp_override(active_object=copies[0], object=copies[0], selected_objects=copies, selected_editable_objects=copies):
        bpy.ops.object.join()
    copies[0].name = copies[0].data.name = name
    return copies[0]


def steps():
    import bpy
    from stage_drones import weather
    old = bpy.data.collections.get("Lifter")
    for o in list(old.objects) if old else []:
        bpy.data.meshes.remove(o.data)
    made = {}
    for make in (body, inner_wing, tips, gear):
        wing = make in (inner_wing, tips); ob = make().build("Lifter", smooth_deg=48 if wing else 30)
        if make is inner_wing:
            cut_fans(ob)
        project(ob, wing); made[make.__name__] = ob
        yield
    whole = [(made["body"], None), (made["inner_wing"], None)]
    for name, more in (("SM_AssaultLifter", [(made["tips"], fold), (made["gear"], None)]), ("SM_AssaultLifter_Flight", [(made["tips"], None)])):
        ob = join(name, whole + more); weather(ob, .75)
        ob.location = (0, 0, 440)
        print(name, len(ob.data.polygons), "faces", sum(len(f.vertices) - 2 for f in ob.data.polygons), "triangles", [round(v, 2) for v in ob.dimensions])
        yield
    for ob in made.values():
        bpy.data.meshes.remove(ob.data)
    group = bpy.data.collections.get("PreviewLifter") or bpy.data.collections.new("PreviewLifter")
    if group.name not in bpy.context.scene.collection.children:
        bpy.context.scene.collection.children.link(group)
    for o in list(group.objects):
        bpy.data.objects.remove(o)
    for x, y, a in PARKED:
        o = bpy.data.objects.new("ParkedLifter", bpy.data.objects["SM_AssaultLifter"].data)
        o.location, o.rotation_euler = (x, y, 0), (0, 0, math.radians(a)); group.objects.link(o)
    yield
