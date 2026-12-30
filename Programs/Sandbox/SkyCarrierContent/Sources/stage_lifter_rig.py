"""The parts of the assault lifter that move, and the hold behind the ramp.

Everything is modelled in aircraft coordinates: panels spread, landing gear down with the struts compressed, all doors and the
ramp closed. The doors of the landing gear open before the legs move, so the parked aircraft stands with open doors.
"""
import math

import carrier_lib as lib
import stage_lifter as L
from mathutils import Matrix, Vector
from stage_rig import Foil, Joint, Ram, flip, mirrored, sides

# landing gear: trunnions, wheel bays
LEG = Vector((L.MAIN_WHEEL[0], 1.62, 1.66))
AXLE = Vector((L.MAIN_WHEEL[0], 1.62, L.MAIN_WHEEL[1]))
BAY_X, BAY_Y, BAY_Z = (-4.62, -1.30), (1.13, 2.09), (1.09, 2.17)
NOSE = Vector((5.23, 0, 1.47))
NOSE_BAY = L.NOSE_BAY
NOSE_ROOF = 1.86
STROKE = .20                                             # the struts extend this far when the weight comes off
RAMP_S, RAMP_J = L.RAMP, 4                               # stations and half width in columns of the ramp
RAMP_OPEN = 38.0
HOLD = (-6.55, 2.38)                                     # stations of the lined hold
HOLD_FLOOR, HOLD_ROOF = 1.36, 3.36

# control surfaces: y0, y1, chord of the moving part at both ends
FLAPS = [(1.95, 3.88, .98, .86), (4.06, 6.22, .84, .66)]
AILERON = (7.00, 8.92, .60, .36)
RUDDER = (.42, 2.30, .56, .30)
ELEVATOR = (.42, 2.05, .50, .26)
FIN = [(-.10, -4.55, -6.45, 0, .24), (.40, -4.95, -6.60, 0, .19), (1.6, -5.90, -7.00, 0, .12), (2.65, -6.75, -7.40, 0, .06)]
LEVEL = [(0, -4.70, -6.30, 0, .20), (.40, -5.00, -6.40, 0, .16), (1.5, -5.80, -6.70, 0, .10), (2.35, -6.40, -6.95, 0, .05)]


def height(u):
    v = 5 * 2 * (.2969 * math.sqrt(max(0, u)) - .1260 * u - .3516 * u * u + .2843 * u ** 3 - .1036 * u ** 4) + .02
    return v, -.72 * v


US = [(1 - math.cos(math.pi * k / 18)) / 2 for k in range(19)]


def foils():
    lean = Matrix.Translation((0, L.NACELLE_Y + .18, L.NACELLE_Z + .50)) @ Matrix.Rotation(math.radians(66), 4, "X")
    level = Matrix.Translation((0, L.NACELLE_Y + .50, L.NACELLE_Z + .02)) @ Matrix.Rotation(math.radians(-6), 4, "X")
    return Foil(lambda y: L.rib(L.WING, y), height, US), Foil(lambda y: L.rib(FIN, y), height, US, lean), Foil(lambda y: L.rib(LEVEL, y), height, US, level)


def panel(foil, flap, step=.12):
    def make():
        p = lib.Part("LifterPanel"); foil.moving(p, flap, step, "LifterSkin", "JetDark"); return p
    return make


# --- landing gear

def section(x):
    """Pod around the wheels: closed outline from the fuselage at the bottom, round the outside, back to the fuselage."""
    ahead, behind = max(0, (x - BAY_X[1]) / 1.30), max(0, (BAY_X[0] - x) / 2.10)
    t = min(1, max(ahead, behind)); k = math.cos(t * math.pi / 2) ** .8; lift = .60 * (1 - k)
    y0, y1, z0, z1 = 1.0, 1.0 + 1.16 * (.05 + .95 * k), BAY_Z[0] + lift * (.7 if ahead else 1.3), BAY_Z[1] - lift * .5
    out = [(y0, z0), (y1 - .06 * k, z0)]
    for a in (math.radians(q) for q in (-60, -30, 0)):   # small radius below, a large one above
        out.append((y1 - .06 * k + .06 * k * math.cos(a), z0 + .06 + .06 * math.sin(a)))
    high = min(.42, (z1 - z0) * .5); wide = min(.42, (y1 - y0) * .7)
    for a in (math.radians(q) for q in range(0, 91, 15)):
        out.append((y1 - wide + wide * math.cos(a), z1 - high + high * math.sin(a)))
    return [Vector((x, y, z)) for y, z in out + [(y0, z1)]]


def pod(p):
    """The wheel bay stands proud of the fuselage; fairings ahead of and behind it."""
    xs = lib.spaced(*BAY_X, .22)
    outer = [section(x) for x in xs]; n = len(outer[0])
    middle = Vector(((BAY_X[0] + BAY_X[1]) / 2, 1.60, 1.60))
    inner = [[Vector((q.x, q.y - .035 if q.y > 1.62 else q.y, q.z - .035 if q.z > 1.9 else q.z)) for q in r] for r in outer]
    for a, b, c, d in zip(outer, outer[1:], inner, inner[1:]):
        for k in range(1, n - 1):                        # everything but the bottom
            f = L.quad(p, [a[k], b[k], b[k + 1], a[k + 1]], "LifterSkin", (a[k].x, middle.y, middle.z)); f.normal_flip()
            L.quad(p, [c[k], d[k], d[k + 1], c[k + 1]], "JetDark", (a[k].x, middle.y, middle.z))
        L.quad(p, [a[1], b[1], b[1] - Vector((0, .035, 0)), a[1] - Vector((0, .035, 0))], "LifterSkin", (middle.x, middle.y, -9))
    for x, s in ((BAY_X[0], 1), (BAY_X[1], -1)):         # bulkheads of the bay
        r = section(x); q = [Vector((v.x + s * .03, v.y, v.z)) for v in r]
        f = p.poly(q, "JetDark"); f.normal_update()
        if f.normal.x * s < 0:
            f.normal_flip()
    for lo, hi in ((BAY_X[1], BAY_X[1] + 1.29), (BAY_X[0] - 2.08, BAY_X[0])):
        p.loft([section(x) for x in lib.spaced(lo, hi, .09)], lambda c, n, i: "LifterSkin")
    for k in range(5):                                   # frames and lines inside the bay
        x = BAY_X[0] + .45 + k * .60
        p.box((x, 1.45, BAY_Z[1] - .065), (.05, .56, .05), "BareMetal", .01); p.box((x, 2.09, 1.44), (.05, .05, .52), "BareMetal", .01)
    for k, m in enumerate(("Rubber", "BareMetal", "PaintAmber")):
        p.cylinder((BAY_X[0] + .1, 1.50 + k * .05, BAY_Z[1] - .11), (BAY_X[1] - .1, 1.50 + k * .05, BAY_Z[1] - .11), .014, m, sides=8)
    for y in (1.36, 1.88):                               # trunnion brackets
        p.box((LEG.x, y, LEG.z + .16), (.26, .08, .50), "BareMetal", .03)


def main_leg():
    p = lib.Part("LifterMainLeg"); x, y, z = LEG
    p.cylinder((x, y - .30, z), (x, y + .30, z), .085, "BareMetal", sides=20)
    p.cylinder((x, y, z + .06), (x, y, .98), .112, "BareMetal", sides=24); p.cylinder((x, y, 1.02), (x, y, .96), .125, "JetDark", sides=24)
    p.cylinder((x, y, 1.36), (x, y, 1.30), .125, "BareMetal", sides=24)
    p.box((x + .13, y, 1.12), (.09, .12, .16), "BareMetal", .02)                                # lug of the ram
    for s in (-.09, .09):
        p.cylinder((x - .09, y + s, z - .05), (x - .09, y + s, .98), .012, "Rubber", sides=8)
    p.box((x + .15, y, 1.42), (.012, .16, .20), "PaintWhite", .002)
    return p


def main_piston():
    p = lib.Part("LifterMainPiston"); x, y, _ = LEG; r = AXLE.z
    p.cylinder((x, y, 1.34), (x, y, r), .078, "Chrome", sides=24)
    p.box((x, y, r + .02), (.24, .20, .22), "BareMetal", .05)
    for s in (-1, 1):                                    # torque links
        p.cylinder((x - .10, y + s * .05, r + .10), (x - .27, y + s * .04, .76), .020, "BareMetal", sides=10); p.cylinder((x - .27, y + s * .04, .76), (x - .10, y + s * .05, 1.00), .020, "BareMetal", sides=10)
    p.cylinder((x - .27, y - .07, .76), (x - .27, y + .07, .76), .024, "BareMetal", sides=12)
    return p


def bogie():
    p = lib.Part("LifterBogie"); x, y, r = AXLE
    p.box((x, y, r + .02), (1.10, .13, .15), "BareMetal", .04)
    for a in (-.46, .46):
        p.cylinder((x + a, y - .36, r), (x + a, y + .36, r), .055, "BareMetal", sides=16)
        for s in (-1, 1):
            L.tyre(p, x + a, y + s * .25, r, .24)
        p.box((x + a * .72, y, r + .12), (.10, .30, .05), "BareMetal", .01)
    p.cylinder((x - .46, y + .08, r + .10), (x + .46, y + .08, r + .10), .010, "Rubber", sides=6)
    return p


def main_door(outer):
    def make():
        p = lib.Part("LifterDoor"); lo, hi = (1.625, BAY_Y[1] - .005) if outer else (BAY_Y[0] + .005, 1.615)
        p.box(((BAY_X[0] + BAY_X[1]) / 2, (lo + hi) / 2, BAY_Z[0] + .012), (BAY_X[1] - BAY_X[0] - .02, hi - lo, .030), "LifterSkin", .008)
        for k in range(5):
            p.box((BAY_X[0] + .45 + k * .60, (lo + hi) / 2, BAY_Z[0] + .040), (.05, hi - lo - .06, .030), "BareMetal", .006)
        for k in (0, 2, 4):
            p.box((BAY_X[0] + .45 + k * .60, hi - .03 if outer else lo + .03, BAY_Z[0] + .065), (.10, .06, .06), "BareMetal", .01)
        return p
    return make


def nose_bay(p):
    lo, hi = NOSE_BAY; y = .372; z = lambda x: L.HEAD.height(x, 0, False)
    towards = ((lo + hi) / 2, 0, 1.2)
    for x0, x1 in zip(lib.spaced(lo, hi, .29), lib.spaced(lo, hi, .29)[1:]):
        for s in (-1, 1):
            L.quad(p, [Vector((x0, s * y, z(x0))), Vector((x1, s * y, z(x1))), Vector((x1, s * y, NOSE_ROOF)), Vector((x0, s * y, NOSE_ROOF))], "JetDark", towards)
        L.quad(p, [Vector((x0, -y, NOSE_ROOF)), Vector((x1, -y, NOSE_ROOF)), Vector((x1, y, NOSE_ROOF)), Vector((x0, y, NOSE_ROOF))], "JetDark", towards)
        p.box((x0 + .02, 0, NOSE_ROOF - .03), (.04, .72, .05), "BareMetal", .008)
    for x in (lo, hi):
        L.quad(p, [Vector((x, -y, z(x))), Vector((x, y, z(x))), Vector((x, y, NOSE_ROOF)), Vector((x, -y, NOSE_ROOF))], "JetDark", towards)
    for s in (-1, 1):
        p.box((NOSE.x, s * .32, NOSE.z + .10), (.20, .08, .44), "BareMetal", .02)


SLIDE = (Vector((L.NOSE_WHEEL[0], 0, L.NOSE_WHEEL[1])) - NOSE).normalized()


def nose_leg():
    p = lib.Part("LifterNoseLeg"); at = lambda d: NOSE + SLIDE * d
    p.cylinder((NOSE.x, -.27, NOSE.z), (NOSE.x, .27, NOSE.z), .070, "BareMetal", sides=20)
    p.cylinder(at(-.05), at(.62), .090, "BareMetal", sides=22); p.cylinder(at(.58), at(.64), .102, "JetDark", sides=22)
    p.box(at(.42) + Vector((.14, 0, 0)), (.10, .24, .17), "JetDark", .03)
    for y in (-.06, .06):                                # landing lights
        p.cylinder(at(.42) + Vector((.17, y, 0)), at(.42) + Vector((.205, y, 0)), .052, "LightCool", sides=18)
    return p


def nose_piston():
    p = lib.Part("LifterNosePiston"); at = lambda d: NOSE + SLIDE * d; x, r = L.NOSE_WHEEL
    p.cylinder(at(.20), (x, 0, r), .062, "Chrome", sides=20); p.cylinder((x, -.28, r), (x, .28, r), .045, "BareMetal", sides=14)
    p.box((x, 0, r + .06), (.15, .16, .20), "BareMetal", .04)
    for s in (-1, 1):
        p.cylinder((x - .08, s * .04, r + .12), (x - .24, s * .03, .64), .016, "BareMetal", sides=10); p.cylinder((x - .24, s * .03, .64), (x - .10, s * .04, .84), .016, "BareMetal", sides=10)
        L.tyre(p, x, s * .19, r, .19)
    return p


def nose_door():
    p = lib.Part("LifterNoseDoor"); xs = lib.spaced(NOSE_BAY[0] + .008, NOSE_BAY[1] - .008, .17)
    js = [.02, .5, 1, 1.5, 1.98]; H = L.HEAD
    low = [[H.at(s, j) for j in js] for s in xs]; high = [[v + Vector((0, 0, .024)) for v in r] for r in low]
    flat(p, low, high, "LifterSkin", "JetDark")
    for s in xs[1::3]:
        p.box(H.at(s, 1) + Vector((0, 0, .035)), (.04, .30, .025), "BareMetal", .005)
    return p


def flat(p, low, high, outside, inside):
    """A thin shell between two grids of points: low is the outer face."""
    out = sum((sum(r, Vector()) / len(r) for r in low), Vector()) / len(low); into = sum((sum(r, Vector()) / len(r) for r in high), Vector()) / len(high)
    middle, far = (out + into) / 2, (into - out).normalized() * 50
    for grid, mat, towards in ((low, outside, middle - far), (high, inside, middle + far)):
        for a, b in zip(grid, grid[1:]):
            for k in range(len(a) - 1):
                L.quad(p, [a[k], b[k], b[k + 1], a[k + 1]], mat, towards)
    rim = lambda g: [r[0] for r in g] + g[-1][1:] + [r[-1] for r in g[-2::-1]] + g[0][-2:0:-1]
    a, b = rim(low), rim(high)
    for k in range(len(a)):
        m = (k + 1) % len(a); f = L.quad(p, [a[k], a[m], b[m], b[k]], outside, middle); f.normal_flip()


# --- ramp and hold

def liner(s, j, out=-.09):
    """Point of the lining at station s: the skin moved inwards, with a level floor and roof, clear of the wing carry-through."""
    v = L.TORSO.at(s, j, out); y, z = v.y, min(HOLD_ROOF, v.z)
    if s > RAMP_S[1] - 1e-6:
        z = max(HOLD_FLOOR, z)
    room = 1.17 - .13 * min(1, max(0, (z - 2.45) / .3))
    return Vector((v.x, math.copysign(min(abs(y), room), y), z))


RAMP_PIVOT = Vector((-3.10, 0, 1.21))


def ramp():
    p = lib.Part("LifterRamp"); T = L.TORSO
    xs, js = lib.spaced(RAMP_S[0] + .015, RAMP_S[1] - .015, .17), [-3.96, -3.5, -3, -2, -1, 0, 1, 2, 3, 3.5, 3.96]
    low = [[T.at(s, j) for j in js] for s in xs]
    # the walking surface: level across, a hand above the skin
    high = [[Vector((v.x, v.y * .975, r[5].z + .135)) for v in r] for r in low]
    flat(p, low, high, "LifterSkin", "Carbon")
    slope = math.atan2(high[0][5].z - high[-1][5].z, high[-1][5].x - high[0][5].x); lie = Matrix.Rotation(slope, 3, "Y")
    for k in range(2, len(xs) - 1, 1):                   # cleats and tie-down rails
        for y in (-.52, -.18, .18, .52):
            p.box(high[k][5] + Vector((0, y * min(1, abs(high[k][0].y) / .8), .008)), (.035, .24, .020), "BareMetal", .004, lie)
    for s in (-1, 1):
        a, b = high[0][0 if s < 0 else -1], high[-1][0 if s < 0 else -1]
        p.cylinder(a + Vector((.05, -s * .03, .03)), b + Vector((-.05, -s * .03, .03)), .028, "BareMetal", sides=10)
        for k in range(3, len(xs) - 2, 4):               # edge lights
            q = high[k][0 if s < 0 else -1]; p.box(q + Vector((0, -s * .07, .012)), (.07, .025, .018), "LightCool", .004, lie)
        p.box(high[6][5] + Vector((0, s * .60, .05)), (.16, .09, .09), "BareMetal", .02, lie)
    lip = [high[0][k] for k in range(len(js))]           # toe that touches the deck
    for a, b in zip(lip, lip[1:]):
        p.cylinder(a - Vector((0, 0, .05)), b - Vector((0, 0, .05)), .045, "PaintAmber", sides=8, caps=False)
    return p


def hold(p):
    T, n = L.TORSO, L.TORSO.half; j0 = RAMP_J; middle = Vector((-1.5, 0, 2.4))
    aft, fore = lib.spaced(RAMP_S[0], RAMP_S[1], .29), lib.spaced(RAMP_S[1], HOLD[1], .30)
    for xs, js in ((aft, list(range(j0, 2 * n - j0 + 1))), (fore, list(range(2 * n + 1)))):
        for s0, s1 in zip(xs, xs[1:]):
            for a, b in zip(js, js[1:]):
                q = [liner(s0 + (1e-5 if s0 == xs[0] else 0), a), liner(s1 - (1e-4 if xs is aft and s1 == xs[-1] else 0), a), liner(s1 - (1e-4 if xs is aft and s1 == xs[-1] else 0), b), liner(s0 + (1e-5 if s0 == xs[0] else 0), b)]
                c = sum(q, Vector()) / 4
                if (q[0] - q[2]).length < 1e-4:
                    continue
                L.quad(p, q, "JetDark" if xs is fore and c.z < HOLD_FLOOR + .01 else "Carbon", Vector((c.x, 0, 2.3)))
    for xs in (aft,):                                    # sill between the skin and the lining along the ramp
        for s0, s1 in zip(xs, xs[1:]):
            for j in (j0, 2 * n - j0):
                L.quad(p, [T.at(s0, j), T.at(s1, j), liner(s1 - 1e-4, j), liner(s0 + 1e-5, j)], "BareMetal", Vector(((s0 + s1) / 2, 0, 1.0)))
    ring = [liner(HOLD[1], j) for j in range(2 * n)]     # front bulkhead with a door
    for a, b in zip(ring, ring[1:] + ring[:1]):
        L.quad(p, [a, b, Vector((HOLD[1], 0, 2.4))], "Carbon", middle) if (a - b).length > 1e-4 else None
    p.box((HOLD[1] - .03, 0, 2.18), (.05, .74, 1.56), "JetDark", .02); p.box((HOLD[1] - .07, .28, 2.15), (.04, .05, .22), "BareMetal", .01)
    p.box((HOLD[1] - .05, 0, 3.08), (.04, .44, .14), "ScreenGreen", .01)
    ends = [liner(RAMP_S[0] + 1e-5, j) for j in range(j0, 2 * n - j0 + 1)]                   # tail end above the ramp
    for a, b in zip(ends, ends[1:]):
        if (a - b).length > 1e-4:
            L.quad(p, [a, b, Vector((RAMP_S[0], 0, 3.0))], "Carbon", middle)
    foot = [T.at(RAMP_S[1], j) for j in range(-j0, j0 + 1)]                                  # step at the foot of the ramp
    for a, b in zip(foot, foot[1:]):
        L.quad(p, [a, b, Vector((b.x, b.y, HOLD_FLOOR)), Vector((a.x, a.y, HOLD_FLOOR))], "BareMetal", (-9, 0, 1.2))
    for s in [-6.0, -5.2, -4.4, -3.6] + [-2.7 + .85 * k for k in range(6)]:                  # frames
        js = list(range(j0 + 1, 2 * n - j0)) if s < RAMP_S[1] else list(range(6, 2 * n - 5))
        w, depth, c = .035, .055, Vector((s, 0, 2.35))
        at = lambda x, j, d: liner(s, j) + Vector((x, 0, 0)) + (c - liner(s, j)).normalized() * d
        for a, b in zip(js, js[1:]):
            if (liner(s, a) - liner(s, b)).length < 1e-4:
                continue
            L.quad(p, [at(-w, a, depth), at(w, a, depth), at(w, b, depth), at(-w, b, depth)], "JetDark", c)
            for e in (-1, 1):
                L.quad(p, [at(e * w, a, 0), at(e * w, a, depth), at(e * w, b, depth), at(e * w, b, 0)], "JetDark", c + Vector((e * 9, 0, 0)))
    for s in (-1, 1):
        p.box((-.45, s * .92, 1.80), (4.6, .36, .05), "Rubber", .015); p.box((-.45, s * 1.075, 2.18), (4.6, .04, .62), "Rubber", .015)                  # benches
        for k in range(9):
            x = -2.6 + k * .54
            p.cylinder((x, s * .78, 1.36), (x, s * .78, 1.79), .014, "BareMetal", sides=8)
            for e in (-.10, .10):
                p.box((x + .27 + e, s * 1.05, 2.18), (.045, .02, .56), "PaintAmber", .003)
        p.cylinder((-3.0, s * .80, 1.785), (2.0, s * .80, 1.785), .018, "BareMetal", sides=8)
        for lo, hi in ((-2.9, 2.1), (-5.6, -3.3)):       # light strips, handrails, cable runs
            for x0, x1 in zip(lib.spaced(lo, hi, .62), lib.spaced(lo, hi, .62)[1:]):
                w = min(.74, abs(liner(x0, 14).y) - .16); p.box(((x0 + x1) / 2, s * w, HOLD_ROOF - .025), (x1 - x0 - .10, .05, .03), "LightWarm", .006)
        p.cylinder((-2.9, s * .56, HOLD_ROOF - .12), (2.1, s * .56, HOLD_ROOF - .12), .014, "BareMetal", sides=8)
        for k, m in enumerate(("Rubber", "Rubber", "BareMetal")):
            p.cylinder((-2.9, s * (.90 + .035 * k), HOLD_ROOF - .05), (2.2, s * (.90 + .035 * k), HOLD_ROOF - .05), .013, m, sides=8)
        p.box((RAMP_S[1] + .55, s * 1.06, 2.55), (.24, .06, .34), "JetDark", .02); p.box((RAMP_S[1] + .55, s * 1.025, 2.62), (.10, .02, .06), "LightRed" if s > 0 else "LightGreen", .004)
        p.box((-.4, s * .34, HOLD_FLOOR + .008), (5.2, .05, .018), "BareMetal", .004)
    p.box((1.55, 0, HOLD_FLOOR + .36), (.92, .86, .70), "StoreGrey", .05); p.box((1.55, 0, HOLD_FLOOR + .73), (.80, .74, .05), "JetDark", .02)
    for y in (-.25, .25):
        p.box((1.55, y, HOLD_FLOOR + .37), (.94, .05, .74), "PaintAmber", .006)
    p.box((.50, .12, HOLD_FLOOR + .24), (.70, .52, .46), "DroneOlive", .04); p.box((.50, .12, HOLD_FLOOR + .49), (.72, .10, .04), "BareMetal", .01)


# --- cockpit controls of the left pilot: the hand stays on the stick

HAND = Vector((5.52, L.EYE[1] - .24, 2.80)) + L.SHIFT
ELBOW = Vector((5.16, L.EYE[1] - .33, 2.87)) + L.SHIFT
STICK = Vector((HAND.x + .07, HAND.y, 2.40 + L.SHIFT.z))


def stick():
    p = lib.Part("LifterStick"); x, y = STICK.x, STICK.y
    p.cylinder(STICK, (x, y, HAND.z + .03), .017, "JetDark", sides=12)
    p.lathe((x, y, STICK.z + .02), [(.010, .12), (.045, .10), (.040, .07), (.070, .05), (.066, .02), (.095, 0)], "Rubber", 24)
    p.box((x, y, HAND.z + .055), (.045, .040, .11), "JetDark", .015, Matrix.Rotation(-.18, 3, "Y")); p.box((x - .012, y, HAND.z + .118), (.05, .055, .030), "JetDark", .010, Matrix.Rotation(-.18, 3, "Y"))
    p.cylinder((x - .035, y - .012, HAND.z + .118), (x - .046, y - .012, HAND.z + .120), .008, "PaintRed", sides=10); p.cylinder((x - .035, y + .014, HAND.z + .122), (x - .044, y + .014, HAND.z + .124), .007, "BareMetal", sides=10)
    p.box((x - .035, y - .005, HAND.z + .010), (.10, .085, .095), "Rubber", .028)                                                                                # glove closed round the grip
    for k in range(4):
        q = Vector((x + .020, y + .020, HAND.z + .045 - k * .024)); p.cylinder(q + Vector((-.02, -.055, 0)), q, .0125, "Rubber", sides=8); p.cylinder(q, q + Vector((-.030, .022, 0)), .012, "Rubber", .010, 8)
    p.cylinder((x - .05, y + .030, HAND.z + .055), (x - .012, y + .036, HAND.z + .100), .013, "Rubber", .010, 8)
    return p


def forearm():
    p = lib.Part("LifterForearm"); long = (HAND - ELBOW).length
    p.cylinder((0, 0, 0), (long - .02, 0, 0), .056, "FlightSuit", .038, 18); p.cylinder((long - .06, 0, 0), (long + .02, 0, 0), .043, "Rubber", .040, 16)
    p.lathe((0, 0, 0), [(.01, .060), (.043, .043), (.058, 0), (.043, -.043), (.01, -.060)], "FlightSuit", 16)
    return p


def sleeve(name, long, r):
    p = lib.Part(name); p.cylinder((-.03, 0, 0), (long, 0, 0), r, "BareMetal", sides=16); p.cylinder((long - .05, 0, 0), (long, 0, 0), r * 1.18, "JetDark", sides=16)
    p.cylinder((0, -r * 1.3, 0), (0, r * 1.3, 0), r * .9, "BareMetal", sides=12)
    return p


def rod(name, long, r):
    p = lib.Part(name); p.cylinder((0, 0, 0), (long, 0, 0), r, "Chrome", sides=14); p.cylinder((0, -r * 1.7, 0), (0, r * 1.7, 0), r * 1.5, "BareMetal", sides=12)
    return p


def table():
    """Joints, rams and the parts that go with them: name -> Part.
    A control surface is positive with its trailing edge down, a rudder with it to port."""
    wing, fin, level = foils(); joints, rams, parts = [], [], {}
    def pair(name, make, pivot, axis, channel, turn=0.0, slide=(0, 0, 0), parent=None, own=True, together=False):
        """own: port and starboard have a channel each. together: both turn to the same side, not to mirrored ones."""
        for side, p in sides(make):
            s = 1 if side == "L" else -1; at = Vector((pivot[0], s * pivot[1], pivot[2]))
            joints.append(Joint(name + side, parent and parent + side, at, axis if s > 0 else mirrored(axis), channel + (side if own else ""), -s * turn if together else turn, (slide[0], s * slide[1], slide[2]))); parts[name + side] = p
    def one(name, make, pivot, axis, channel, turn=0.0, slide=(0, 0, 0), parent=None):
        joints.append(Joint(name, parent, pivot, axis, channel, turn, slide)); parts[name] = make()
    pair("Wing", L.tip, (0, L.FOLD_Y, L.FOLD_Z), (1, 0, 0), "Fold", L.FOLD_DEG, own=False)
    pair("Aileron", panel(wing, AILERON), *wing.hinge(AILERON), "Aileron", -22, parent="Wing")
    for name, flap in zip(("FlapInner", "FlapOuter"), FLAPS):
        pair(name, panel(wing, flap), *wing.hinge(flap), "Flap", -30)
    pair("Rudder", panel(fin, RUDDER), *fin.hinge(RUDDER), "Rudder", 24, together=True)
    pair("Elevator", panel(level, ELEVATOR), *level.hinge(ELEVATOR), "Elevator", -24)
    pair("MainLeg", main_leg, LEG, (0, 1, 0), "MainLeg", 90, own=False)
    pair("MainPiston", main_piston, AXLE, (0, 0, -1), "Oleo", slide=(0, 0, -STROKE), parent="MainLeg", own=False)
    pair("Bogie", bogie, AXLE, (0, 1, 0), "Bogie", -90, parent="MainPiston", own=False)
    pair("MainDoorInner", main_door(False), (LEG.x, BAY_Y[0], BAY_Z[0]), (1, 0, 0), "MainDoors", -94, own=False)
    pair("MainDoorOuter", main_door(True), (LEG.x, BAY_Y[1], BAY_Z[0]), (1, 0, 0), "MainDoors", 94, own=False)
    one("NoseLeg", nose_leg, NOSE, (0, 1, 0), "NoseLeg", 98)
    one("NosePiston", nose_piston, (L.NOSE_WHEEL[0], 0, L.NOSE_WHEEL[1]), SLIDE, "Oleo", slide=Vector(SLIDE).normalized() * STROKE * .8, parent="NoseLeg")
    a, b = L.HEAD.at(NOSE_BAY[0], 2), L.HEAD.at(NOSE_BAY[1], 2)
    pair("NoseDoor", nose_door, (a + b) / 2, b - a, "NoseDoors", 96, own=False)
    one("Ramp", ramp, RAMP_PIVOT, (0, 1, 0), "Ramp", -RAMP_OPEN)
    one("Stick", stick, STICK, (0, 1, 0), "Stick", 9)
    for s, side in ((1, "L"), (-1, "R")):
        rams.append(Ram("MainRam" + side, (LEG.x + .92, s * LEG.y, 1.98), "MainLeg" + side, (LEG.x + .16, s * LEG.y, 1.12), "GearSleeve", "GearRod"))
        rams.append(Ram("RampRam" + side, (-3.90, s * 1.02, 2.72), "Ramp", (-5.0, s * .68, L.TORSO.at(-5.0, 0).z + .19), "RampSleeve", "RampRod"))
    rams.append(Ram("Forearm", ELBOW, "Stick", HAND, "Forearm", None))
    parts.update(GearSleeve=sleeve("LifterGearSleeve", .78, .050), GearRod=rod("LifterGearRod", .92, .028), RampSleeve=sleeve("LifterRampSleeve", 1.24, .042), RampRod=rod("LifterRampRod", 1.30, .024), Forearm=forearm())
    return joints, rams, parts
