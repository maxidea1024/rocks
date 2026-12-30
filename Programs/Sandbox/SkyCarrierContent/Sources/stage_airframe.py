"""Airframe of the sky carrier: a fork-nosed flying wing, 100 m span, 204 m long.

Lift comes from ten ducted fans sunk through the airframe: four per wing, graded along the sweep, and one in each
prong to trim the nose. Every duct holds two counter-rotating rotors, which are separate meshes so a scene can spin
them. Six flat nozzles at the stern drive the ship. The bridge is a
tailplane between two swept fins. It is a warship: sloped armour covers the belly, machinery stays inside, and
twin rail guns, launch cells and point defence cover both hemispheres.
"""
import math, random
import carrier_lib as lib
from mathutils import Matrix, Vector

RAIL_Y, RAIL_WIDTH, RAIL_TOP = 11, 1.5, .07              # launch rails: centre line, width, height over the deck
# y, leading edge x, trailing edge x, top z, depth
PLAN = [(0, 56, -86, 0, 17), (5.5, 60, -88, 0, 17), (7.5, 106, -89, 0, 16.5), (14.5, 112, -92, 0, 15), (19, 94, -90, 0, 12.5),
        (26, 54, -84, 0, 9), (36, 22, -74, -.5, 6.2), (46, -8, -66, -1.3, 3.4), (50, -26, -64, -1.8, 1.6)]
CHORD = [(0, .14), (.05, .34), (.16, .72), (.34, 1), (.70, 1), (.88, .74), (1, .42)]


def under(x, y):
    """Height of the lower skin."""
    le, te, top, depth = lib.lerp_table(PLAN, abs(y))
    t = min(1, max(0, (le - x) / (le - te)))
    return top - depth * lib.lerp_table(CHORD, t)[0]


DRIVE_Y = (4.2, 11.6, 19.0)


def main_nozzles():
    """Where the flames of the main drive start, starboard side: inside the lips of each flat nozzle."""
    return [(lib.lerp_table(PLAN, y)[1] - 9.0, y, -5.0) for y in DRIVE_Y]


def upper(y):
    return lib.lerp_table(PLAN, abs(y))[2]


# x, y, duct radius; mirrored to the other side
FANS = [(5.0, 32.5, 4.8), (-15.5, 34.6, 7.2), (-39.5, 35.4, 7.2), (-60.5, 34.6, 4.8), (84.0, 11.0, 2.7)]
ROTOR_RADIUS = 7.0                                       # the rotor meshes are modelled at this size and scaled per duct


def fan_gap(x, y):
    """Distance from a point to the nearest duct wall."""
    return min(math.dist((x, abs(y)), (fx, fy)) - r for fx, fy, r in FANS)


def airframe():
    p = lib.Part("SM_SkyCarrier_Airframe")
    n, rows = 84, []
    ys = [0, 3.0, 5.5, 5.9, 6.3, 6.7, 7.1, 7.5, 9.3, 11.0, 14.5, 16.7, 19, 21.3, 23.7, 26, 28.5, 31, 33.5, 36, 38.5, 41, 43.5, 46, 48, 50]
    for y in [-v for v in ys[:0:-1]] + ys:
        le, te, top, _ = lib.lerp_table(PLAN, abs(y))
        xs = [le + (te - le) * i / n for i in range(n + 1)]
        rows.append(([(x, y, top) for x in xs] + [(x, y, under(x, y)) for x in reversed(xs)])[::-1])
    p.loft(rows, lambda c, q, i: "Deck" if q.z > .7 and abs(c.y) < 26 else "HullDark" if q.z > .7 or abs(q.x) > .8 else "HullLight")
    return p


def cut_ducts(ob):
    """Opens the ten ducts through the closed airframe."""
    import bpy
    cutter = lib.Part("DuctCutter")
    for x, y, r in FANS:
        for s in (1, -1):
            cutter.cylinder((x, s * y, -30), (x, s * y, 5), r + .35, "HullDark", sides=64)
    tool = cutter.build()
    m = ob.modifiers.new("Ducts", "BOOLEAN")
    m.operation, m.object, m.solver = "DIFFERENCE", tool, "EXACT"
    mesh = bpy.data.meshes.new_from_object(ob.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    ob.modifiers.clear()
    old, ob.data = ob.data, mesh
    bpy.data.meshes.remove(old); bpy.data.meshes.remove(tool.data)
    mesh.name = ob.name
    print("ducts cut", len(mesh.polygons))


def edges():
    """Rounded armoured leading edge and drooped wing tips."""
    p = lib.Part("SM_SkyCarrier_Edges")
    for s in (1, -1):
        for a, b in zip(PLAN[3:-1], PLAN[4:-1] + [(49.55, -24, -64, -1.75, 1.8)]):
            p.cylinder((a[1] + .1, s * a[0], a[3] - a[4] * .08), (b[1] + .1, s * b[0], b[3] - b[4] * .08), a[4] * .085 + .25, "HullDark", b[4] * .085 + .25, 24)
        lean = Matrix.Rotation(s * .16, 3, "X")
        p.box((-47, s * 47.85, -6.2), (30, 1.3, 10), "HullLight", .35, lean, (1.25, 1), (4, 0))
        p.box((-47, s * 48.5, -10.6), (15, 1.5, .4), "LightCool", .1)
    return p


def duct_shape(x, y, r):
    """Scale, top, lower skin and exit height of a duct."""
    k = r / 7.2
    low = min(under(x + a * r, abs(y) + b * r) for a in (-1, 0, 1) for b in (-1, 0, 1) if a * b == 0)
    return k, upper(abs(y)), low, low - 3.6 * k


def rotor_levels(x, y, r):
    """Heights and scales of the upper and the lower rotor. The lower one turns below the stators, in plain view."""
    k, top, _, exit_z = duct_shape(x, y, r)
    return top - 1.9 * k, exit_z + .80 * k, r / ROTOR_RADIUS * .985, r / ROTOR_RADIUS * .94


# Rim of a duct, in metres of the largest one: distance out from the wall, height over the deck, texture V (3.2 m).
RIM = [(0, -.60, 0), (.07, -.10, .20), (.20, .18, .38), (.38, .40, .54), (.47, .47, .605),
       (.49, .545, .62), (.52, .565, .64), (.78, .575, .885), (.81, .555, .90),
       (.82, .495, .905), (1.40, .475, 1.51),
       (1.41, .545, 1.52), (1.44, .565, 1.545), (1.68, .545, 1.775), (1.71, .52, 1.80),
       (1.72, .46, 1.81), (1.90, .06, 2.32), (1.92, 0, 2.36), (1.94, -1.5, 3.2)]


def rim(p, x, y, r, k, top):
    """Everything bolted to the rim: clamps, hydraulic lines, latches, junction boxes, handles, lamps, vent cowls."""
    p.lathe((x, y, 0), [(r + a * k, top + z * k) for a, z, _ in RIM], "DuctRim", 144, across=[v / 3.2 for *_, v in RIM])
    rng = random.Random(round(x * 31 + y * 7))

    def frame(a):
        """turn, and a place on the rim: out from the wall, along the rim, over the deck."""
        turn = Matrix.Rotation(a, 3, "Z")
        return turn, lambda out, along, z: Vector((x, y, top + z * k)) + turn @ Vector((r + out * k, along * k, 0))

    def bolt(q, size, up=Vector((0, 0, 1))):
        p.cylinder(q - up * size * .3, q + up * size * .22, size * 1.5, "BareMetal", size * 1.4, 12)
        p.cylinder(q + up * size * .2, q + up * size * 1.05, size, "BareMetal", size * .93, 6)

    beams = [math.tau * i / 3 + math.pi / 2 for i in range(3)]
    clear = lambda a, w=.13: min(abs((a - b + math.pi) % math.tau - math.pi) for b in beams) > w
    def pipe(out, z, radius, mat):
        ring = [(r + out * k + radius * k * math.cos(t), top + z * k + radius * k * math.sin(t)) for t in (math.tau * -j / 8 for j in range(8))]
        p.lathe((x, y, 0), ring, mat, 144, True)
    pipe(1.33, .56, .034, "BareMetal"); pipe(1.245, .545, .022, "PaintRed"); pipe(1.185, .54, .016, "Rubber")
    for i in range(48):                                  # pipe saddles
        a = math.tau * (i + .5) / 48
        if clear(a, .10):
            turn, on = frame(a)
            p.box(on(1.26, 0, .545), (.27 * k, .05 * k, .115 * k), "HullDark", .014 * k, turn)
            bolt(on(1.115, 0, .50), .016 * k)
    for i in range(24):                                  # C clamps that hold the armour ring down
        a = math.tau * (i + .25) / 24
        if not clear(a, .13):
            continue
        turn, on = frame(a)
        p.box(on(1.60, 0, .625), (.40 * k, .20 * k, .12 * k), "HullLight" if i % 4 else "PaintAmber", .025 * k, turn)
        p.box(on(1.83, 0, .36), (.11 * k, .20 * k, .60 * k), "HullLight" if i % 4 else "PaintAmber", .025 * k, turn @ Matrix.Rotation(-.40, 3, "Y"))
        for e in (-.055, .055):
            bolt(on(1.56, e, .69), .024 * k)
        out = turn @ Vector((.92, 0, .39))
        bolt(on(1.90, 0, .40), .030 * k, out)
    for i in range(12):
        a = math.tau * (i + .62) / 12
        if not clear(a, .16):
            continue
        turn, on = frame(a)
        kind = i % 4
        if kind == 0:                                    # over-centre latch: base, hinge, lever, hook
            p.box(on(1.02, 0, .515), (.26 * k, .46 * k, .05 * k), "HullDark", .012 * k, turn)
            for e in (-.15, .15):
                p.box(on(1.02, e, .575), (.14 * k, .03 * k, .11 * k), "BareMetal", .008 * k, turn)
            p.cylinder(on(1.02, -.18, .60), on(1.02, .18, .60), .024 * k, "BareMetal", sides=10)
            p.box(on(.90, 0, .615), (.30 * k, .07 * k, .035 * k), "PaintRed", .01 * k, turn)
            p.box(on(.70, 0, .61), (.10 * k, .16 * k, .05 * k), "BareMetal", .012 * k, turn)
            for e in (-.19, .19):
                bolt(on(1.10, e, .54), .015 * k)
        elif kind == 1:                                  # junction box with its conduits
            p.box(on(1.00, 0, .60), (.30 * k, .52 * k, .22 * k), "HullLight", .03 * k, turn)
            p.box(on(1.00, 0, .715), (.24 * k, .44 * k, .02 * k), "HullDark", .008 * k, turn)
            for e in (-.19, .19):
                for f in (-.09, .09):
                    bolt(on(1.0 + f, e, .725), .011 * k)
            for e in (-.12, 0, .12):
                knee = on(.86, .30 + abs(e) * .3, .52 + .02)
                p.cylinder(on(.95 + e * .5, .26, .56), on(.95 + e * .5, .62, .535), .018 * k, "Rubber", sides=8)
                p.cylinder(on(.95 + e * .5, .26, .56), on(.95 + e * .5, .30, .56), .027 * k, "BareMetal", sides=8)
            p.box(on(1.0, -.265, .62), (.05 * k, .015 * k, .05 * k), "LightGreen", 0, turn)
        elif kind == 2:                                  # service hatch: raised cover, hinges, grab handle
            p.box(on(1.0, 0, .515), (.34 * k, .74 * k, .045 * k), "HullLight", .015 * k, turn)
            for e in (-.24, .24):
                p.cylinder(on(.835, e - .05, .54), on(.835, e + .05, .54), .022 * k, "BareMetal", sides=10)
            for e in (-.11, .11):
                p.cylinder(on(1.08, e, .53), on(1.08, e, .63), .012 * k, "PaintAmber", sides=8)
            p.cylinder(on(1.08, -.122, .63), on(1.08, .122, .63), .012 * k, "PaintAmber", sides=8)
            for e in (-.33, .33):
                for f in (-.13, .13):
                    bolt(on(1.0 + f, e, .54), .012 * k)
        else:                                            # hydraulic valve block with a hand wheel
            p.box(on(1.02, 0, .56), (.22 * k, .34 * k, .14 * k), "BareMetal", .02 * k, turn)
            p.cylinder(on(1.02, 0, .62), on(1.02, 0, .74), .020 * k, "BareMetal", sides=10)
            wheel = [(.075 * k + .012 * k * math.cos(t), .012 * k * math.sin(t)) for t in (math.tau * -j / 6 for j in range(6))]
            p.lathe(on(1.02, 0, .74), wheel, "PaintRed", 24, True)
            for e in range(3):
                q = Vector((math.cos(e * math.tau / 3), math.sin(e * math.tau / 3), 0)) * .075 * k
                p.cylinder(on(1.02, 0, .74), on(1.02, 0, .74) + q, .008 * k, "PaintRed", sides=6)
            for e in (-.10, .10):
                p.cylinder(on(1.10, e, .56), on(1.32, e, .56), .018 * k, "BareMetal", sides=8)
    for i in range(12):                                  # guide lamps, vent cowls and lifting eyes on the shoulder
        a = math.tau * (i + .12) / 12
        if not clear(a, .15):
            continue
        turn, on = frame(a)
        p.box(on(.65, 0, .60), (.13 * k, .20 * k, .07 * k), "HullDark", .02 * k, turn)
        p.box(on(.60, 0, .625), (.06 * k, .13 * k, .05 * k), "LightCool" if i % 3 else "LightWarm", .012 * k, turn)
        turn, on = frame(a + math.tau / 24)
        lean = turn @ Matrix.Rotation(1.15, 3, "Y")
        if i % 2:
            p.box(on(1.86, 0, .26), (.34 * k, .50 * k, .12 * k), "HullDark", .035 * k, lean)
            for e in (-.15, -.05, .05, .15):
                p.box(on(1.925, e, .285), (.24 * k, .035 * k, .03 * k), "Rubber", 0, lean)
        else:
            p.box(on(1.84, 0, .28), (.30 * k, .26 * k, .05 * k), "BareMetal", .015 * k, lean)
            eye = [(.055 * k + .017 * k * math.cos(t), .017 * k * math.sin(t)) for t in (math.tau * -j / 6 for j in range(6))]
            p.lathe(on(1.95, 0, .33), eye, "PaintAmber", 20, True)


def guard(p, x, y, r, k, top, hub):
    """Bearing housing over the rotor and the three armoured beams that carry it."""
    at = (x, y, 0)
    cap = [(.01, .66, 0), (.28, .655, .22), (.30, .60, .28), (.52, .575, .62), (.54, .62, .64), (.68, .605, .885), (.70, .56, .90), (.86, .42, 1.50),
           (.87, .47, 1.52), (.955, .33, 1.76), (.965, .27, 1.80), (1.0, -.05, 2.32), (1.0, -.08, 2.36), (1.0, -.95, 3.2)]
    p.lathe(at, [(hub * a, top + z * k) for a, z, _ in cap], "DuctRim", 72, across=[v / 3.2 for *_, v in cap], turns=2)
    p.lathe(at, [(hub, top - .95 * k), (.02, top - .95 * k)], "HullDark", 48)
    p.cylinder((x, y, top + .60 * k), (x, y, top + .78 * k), .20 * k, "BareMetal", .16 * k, 24)
    p.cylinder((x, y, top + .78 * k), (x, y, top + .84 * k), .09 * k, "LightRed", .06 * k, 16)
    for i in range(12):
        a = math.tau * i / 12
        q = Vector((x + hub * .44 * math.cos(a), y + hub * .44 * math.sin(a), top + .585 * k))
        p.cylinder(q, q + Vector((0, 0, .035 * k)), .055 * k, "BareMetal", sides=12)
        p.cylinder(q + Vector((0, 0, .03 * k)), q + Vector((0, 0, .09 * k)), .036 * k, "BareMetal", sides=6)
    for i in range(3):
        turn = Matrix.Rotation(math.tau * i / 3 + math.pi / 2, 3, "Z")
        on = lambda out, along, z: Vector((x, y, top + z * k)) + turn @ Vector((out, along * k, 0))
        end, length = r + .55 * k, r + .55 * k - hub
        p.box(on((hub + end) / 2, 0, -.15), (length, .50 * k, .95 * k), "HullLight", .10 * k, turn)
        for e in (-1, 1):                                # flanges, side plates with bolts, a hydraulic line and a cable tray
            p.box(on((hub + end) / 2, e * .27, .24), (length, .07 * k, .10 * k), "HullDark", .015 * k, turn)
            p.box(on((hub + end) / 2, e * .27, -.55), (length, .07 * k, .10 * k), "HullDark", .015 * k, turn)
            n = 6
            for j in range(n):
                m = hub + length * (j + .5) / n
                p.box(on(m, e * .262, -.155), (length / n * .84, .04 * k, .50 * k), "HullLight" if (i + j) % 3 else "HullDark", .015 * k, turn)
                for a in (-.36, .36):
                    for b in (-.34, .03):
                        q = on(m + a * length / n, e * .28, b); out = turn @ Vector((0, e, 0))
                        p.cylinder(q, q + out * .035 * k, .026 * k, "BareMetal", sides=6)
            m = on(hub, e * .12, .37); q = on(end, e * .12, .37)
            p.cylinder(m, q, (.036 if e > 0 else .024) * k, "BareMetal" if e > 0 else "Rubber", sides=10, caps=False)
        for j in range(5):
            m = hub + length * (j + .5) / 5
            p.box(on(m, 0, .36), (.07 * k, .36 * k, .12 * k), "HullDark", .015 * k, turn)
            p.box(on(m + length * .1, 0, .335), (length * .13, .14 * k, .02 * k), "PaintAmber" if j % 2 else "HullDark", 0, turn)
        # shoe of the beam on the rim: block, cover plate, bolts, ribs and a tie rod to the deck
        p.box(on(r + 1.02 * k, 0, .62), (1.62 * k, 1.05 * k, .58 * k), "HullLight", .11 * k, turn, taper=(.86, .84))
        p.box(on(r + 1.02 * k, 0, .92), (1.10 * k, .66 * k, .06 * k), "HullDark", .02 * k, turn)
        p.box(on(r + 1.02 * k, 0, .955), (.50 * k, .30 * k, .04 * k), "PaintAmber", .01 * k, turn)
        for a in (-.46, -.15, .15, .46):
            for b in (-.26, .26):
                q = on(r + (1.02 + a) * k, b, .95)
                p.cylinder(q, q + Vector((0, 0, .05 * k)), .038 * k, "BareMetal", sides=6)
        for e in (-1, 1):
            for a in (.55, 1.0, 1.45):
                p.box(on(r + a * k, e * .56, .56), (.07 * k, .20 * k, .36 * k), "HullDark", .015 * k, turn)
            p.cylinder(on(r + 1.72 * k, e * .34, .62), on(r + 2.45 * k, e * .34, .02), .055 * k, "BareMetal", sides=12)
            p.box(on(r + 2.45 * k, e * .34, .03), (.34 * k, .26 * k, .10 * k), "HullDark", .025 * k, turn)
        p.box(on(r + 1.86 * k, 0, .62), (.05 * k, .34 * k, .12 * k), "LightWarm", .01 * k, turn)


def duct(p, x, y, r):
    """Fan duct: bell-mouth intake, armoured faceted shroud, guard beams above, swept stators below."""
    k, top, low, exit_z = duct_shape(x, y, r)
    at = (x, y, 0)
    p.lathe(at, [(r * .97, exit_z), (r * .95, exit_z + 1.6 * k), (r, exit_z + 3.2 * k), (r, top - .6 * k)], "BareMetal", 144)
    rim(p, x, y, r, k, top)
    for h in (.25, .55, .80):                            # wear bands and guide lights inside the duct
        z = exit_z + (top - exit_z) * h
        p.lathe(at, [(r - .02, z), (r - .10 * k, z + .05), (r - .10 * k, z + .30 * k), (r - .02, z + .36 * k)], "HullDark", 96)
    p.lathe(at, [(r * .966 - .02, exit_z + .06 * k), (r * .966 - .05, exit_z + .26 * k)], "LightCool", 96)
    sides = 16                                           # faceted armour ring below the wing
    p.lathe(at, [(r + 1.7 * k, top - .5), (r + 2.3 * k, low + 1.2), (r + 2.3 * k, low - 1.2 * k), (r + 1.5 * k, exit_z), (r + .75 * k, exit_z - .38 * k), (r * .97, exit_z)], "HullLight", sides * 6)
    for i in range(sides):
        a = math.tau * (i + .5) / sides
        turn = Matrix.Rotation(a, 3, "Z")
        c = turn @ Vector((r + 2.02 * k, 0, 0))
        w = math.tau * (r + 2.3 * k) / sides
        p.box((x + c.x, y + c.y, low - 1.45 * k), (.62 * k, w * .90, 2.7 * k), "HullLight" if i % 4 else "HullDark", .16 * k, turn @ Matrix.Rotation(.20, 3, "Y"))
        for e in (-.36, .36):
            q = turn @ Vector((r + 2.42 * k, e * w, 0))
            p.cylinder((x + q.x, y + q.y, low - .75 * k), (x + q.x * 1.0, y + q.y, low - 1.05 * k), .13 * k, "BareMetal", sides=8)
    hub = r * .27
    guard(p, x, y, r, k, top, hub)
    for i in range(11):                                  # stators carry the lower bearing
        a = math.tau * i / 11
        turn = Matrix.Rotation(a, 3, "Z")
        c = turn @ Vector(((hub + r) / 2, 0, 0))
        p.box((x + c.x, y + c.y, exit_z + 1.9 * k), (r - hub, .16 * k, 1.5 * k), "BareMetal", .05 * k, turn @ Matrix.Rotation(.22, 3, "X"))
    p.lathe(at, [(hub * .9, exit_z + 2.9 * k), (hub, exit_z + 2.6 * k), (hub, exit_z + 1.25 * k), (.02, exit_z + 1.2 * k)], "HullDark", 48)
    duct.levels[(x, y)] = rotor_levels(x, y, r)[:3]


duct.levels = {}


def rotor(name, blades, hand):
    """One fan stage, origin on the shaft. hand is the direction of rotation seen from above."""
    p, R, hub = lib.Part(name), ROTOR_RADIUS, ROTOR_RADIUS * .28
    for i in range(blades):
        rings = []
        for t in lib.spaced(0, 1, .07):
            r = hub * .96 + (R - hub * .96) * t
            pitch = math.radians(46 - 26 * t)
            sweep = hand * (.10 * math.sin(t * math.pi) - .20 * t * t)
            chord = 1.65 + .55 * t + .35 * math.sin(t * math.pi)
            thick = .20 - .14 * t
            a = math.tau * i / blades + sweep
            radial, tangent = Vector((math.cos(a), math.sin(a), 0)), Vector((-math.sin(a), math.cos(a), 0)) * hand
            along, across = tangent * math.cos(pitch) + Vector((0, 0, math.sin(pitch))) , -tangent * math.sin(pitch) + Vector((0, 0, math.cos(pitch)))
            foil = [(.5, 0), (.36, .42), (.10, .55), (-.22, .34), (-.5, .03), (-.22, -.18), (.10, -.30), (.36, -.30)]
            rings.append([radial * r + along * (u * chord) + across * (v * thick) for u, v in foil])
        faces = p.loft(rings if hand < 0 else [q[::-1] for q in rings], lambda c, n, k: "PaintAmber" if math.hypot(c.x, c.y) > R * .955 else "BladeMetal")
    p.lathe((0, 0, 0), [(.02, .95), (hub * .45, .86), (hub * .80, .60), (hub, .20), (hub, -.70), (hub * .9, -.85), (.02, -.85)], "HullDark", 64)
    p.lathe((0, 0, 0), [(hub + .02, .12), (hub + .05, .02), (hub + .02, -.08)], "BareMetal", 64)
    return p


def lift():
    p = lib.Part("SM_SkyCarrier_Lift")
    for s in (1, -1):
        for x, y, r in FANS:
            duct(p, x, s * y, r)
        for (x0, y0, r0), (x1, y1, r1) in zip(FANS[:3], FANS[1:4]):      # load frames that tie the ducts together
            a, b = Vector((x0, s * y0, 0)), Vector((x1, s * y1, 0))
            u = (b - a).normalized()
            a, b = a + u * (r0 + 1.6), b - u * (r1 + 1.6)
            m, yaw = (a + b) / 2, math.atan2(u.y, u.x)
            z = under(m.x, m.y)
            for q, w, h in ((-3.2, .9, 1.7), (0, 2.2, 1.2), (3.2, .9, 1.7)):
                c = m + Matrix.Rotation(yaw, 3, "Z") @ Vector((0, q, 0))
                p.box((c.x, c.y, z - h * .35), ((b - a).length + 1.2, w, h), "HullDark", .22, Matrix.Rotation(yaw, 3, "Z"))
        for y in DRIVE_Y:                                # main drive
            x = lib.lerp_table(PLAN, y)[1]
            p.box((x + 3, s * y, -5.0), (22, 6.6, 7.4), "HullLight", .7, taper=(.9, .86))
            for q in (1, -1):
                lean = Matrix.Rotation(q * .13, 3, "Y")
                p.box((x - 11, s * y, -5 + q * 2.75), (8, 6.0, .55), "HullLight", .15, lean)
                p.box((x - 11.2, s * y, -5 + q * 2.42), (7.4, 5.5, .12), "HotMetal", .03, lean)
                p.box((x - 10, s * y + q * 3.0, -5), (6.5, .5, 5.2), "HullDark", .14)
                for k in (-1.7, 1.7):
                    p.cylinder((x - 7.6, s * y + k, -5 + q * 3.5), (x - 11.5, s * y + k, -5 + q * 3.25), .18, "BareMetal", sides=12)
            p.box((x - 8.3, s * y, -5), (.2, 5.4, 4.5), "ThrusterGlow")
            for k in range(4):
                p.box((x - 10.3, s * y, -6.6 + k * 1.07), (3.0, 5.4, .20), "HotMetal", .06)
    return p


def fin(p, s):
    """Swept, outward-leaning fin."""
    rings = []
    for t in lib.spaced(0, 1, .125):
        x, y, z, c, w = -60 - 21 * t, s * (22.5 + 6 * t), 27 * t - .4, 25 - 13.5 * t, 2.5 - 1.5 * t
        ring = [(x + c * .5, y, z), (x + c * .2, y + w * .5, z), (x - c * .3, y + w * .5, z), (x - c * .5, y, z), (x - c * .3, y - w * .5, z), (x + c * .2, y - w * .5, z)]
        rings.append(ring)
    p.loft(rings, lambda c, n, i: "HullAccent" if c.z > 22 else "HullLight")
    for t in lib.spaced(.07, .93, .0716):               # ribs, seams and a formation light strip
        x, y, z, c, w = -60 - 21 * t, s * (22.5 + 6 * t), 27 * t - .4, 25 - 13.5 * t, 2.5 - 1.5 * t
        p.box((x - c * .05, y, z), (c * .50, w + .10, .10), "HullDark", .02)
        p.box((x - c * .36, y, z + .8), (c * .10, w * .62, 1.1), "Mech", .04)
        p.box((x + c * .06, y + s * (w * .5 + .02), z + .9), (1.1, .10, .22), "LightWarm" if .3 < t < .62 else "Glass", .02)
    p.box((-62, s * 22.3, .5), (31, 5.0, 1.2), "HullDark", .35, taper=(.92, .74))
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
    p.loft(rows, lambda c, n, i: "HullDark" if i == 1 else "HullLight")
    for y in lib.spaced(-18.75, 18.75, 2.5):
        k = abs(y) / 25
        x, c, h = -66 - 5 * k, 17 - 5 * k, 5.2 - 2.2 * k
        p.cylinder((x + c * .38 + .03, y, 14.25 + h * .55), (x + c * .1 + .03, y, 14.25 + h), .13, "HullDark", sides=6)
        tilt = Matrix.Rotation(-math.atan2(c * .28, h * .45), 3, "Y")
        p.box((x + c * .24, y, 14.2 + h * .80), (.36, 2.3, h * .30), "HullLight", .10, tilt)      # armoured visor plates
        p.box((x + c * .385, y, 14.2 + h * .565), (.30, 2.0, .34), "Glass", .03, tilt)            # vision slit
        p.box((x + c * .47, y, 14.75), (.3, 2.3, .7), "HullLight", .12)
        p.box((x, y, 12.7), (.28, .28, .12), "LightCool")
    rng = random.Random(9)
    for y in lib.spaced(-23, 23, 1.15):                 # roof plant and belly services of the bridge
        k = abs(y) / 25
        x, c, h = -66 - 5 * k, 17 - 5 * k, 5.2 - 2.2 * k
        for _ in range(3):
            q = rng.uniform(-.30, .02)
            p.box((x + c * q, y, 14.2 + h * (.98 - .30 * max(0, -q))), (rng.uniform(.4, 1.8), rng.uniform(.3, 1.0), rng.uniform(.25, .8)), rng.choice(("Mech", "HullDark", "HullLight")), .04)
        p.box((x + c * rng.uniform(-.25, .2), y, 12.7), (rng.uniform(.8, 3), .7, .35), "Mech", .04)
    p.box((-70, 0, 20.4), (7, 9, 3.4), "HullDark", .5, taper=(.6, .7), shift=(-1.2, 0))
    for y in (-3, 0, 3):
        p.cylinder((-71, y, 21.8), (-73, y, 30 - abs(y)), .14, "PaintWhite", .04, 8)
    return p


def rail(p, a, b, z=0.0):
    n = max(1, round(math.dist(a, b) / 2.5))
    for i in range(n + 1):
        x, y = a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n
        p.cylinder((x, y, z), (x, y, z + 1.1), .035, "PaintWhite", sides=4, caps=False)
    for h in (.4, .75, 1.1):
        p.cylinder((*a, z + h), (*b, z + h), .025, "PaintWhite", sides=4, caps=False)


PAINT_LIFT = .004                                        # metres between the plates and the paint on them


def deck():
    p, rng = lib.Part("SM_SkyCarrier_Deck"), random.Random(12)
    def stripe(x0, x1, y, w, mat):
        """Paint has no thickness: one strip of faces just clear of the plates, short enough for the vertex grime."""
        n = max(1, round(x1 - x0))
        rows = [[p.bm.verts.new((x0 + (x1 - x0) * i / n, y + side * w / 2, PAINT_LIFT)) for side in (-1, 1)] for i in range(n + 1)]
        for a, b in zip(rows, rows[1:]):
            p.bm.faces.new((a[0], b[0], b[1], a[1])).material_index = p.slot(mat)
    for x in lib.spaced(-82, 50, 12)[:-1]:
        if abs(x + 3.5 - 40.5) > 9.5:                                   # the squadron emblem lies there (stage_emblem.py)
            stripe(x, x + 7, 0, .5, "LineWhite")
    for s in (1, -1):
        stripe(-86, 50, s * 5.4, .3, "LineWhite")
        for x in lib.spaced(-50, 84, 5)[:-1]:
            stripe(x, x + 3, s * 17.2, .4, "LineAmber")
        p.box((54, s * RAIL_Y, RAIL_TOP - .04), (112, RAIL_WIDTH, .08), "HullDark")   # launch rails run out along each prong
        p.box((54, s * 11, .06), (112, .22, .10), "BareMetal")
        p.box((-7, s * 11, 1.7), (.4, 9, 4.2), "HullDark", .1, Matrix.Rotation(-.72, 3, "Y"))
        for x in lib.spaced(-84, 108, 6):
            for y in (7.9, 14.1):
                if x > 0 or y < 8:
                    p.box((x, s * y, .03), (.16, .16, .06), "LightCool")
        for a, b in zip(PLAN[3:5], PLAN[4:6]):
            rail(p, (a[1] - 1.5, s * (a[0] - .6)), (b[1] - 1.5, s * (b[0] - .6)))
        rail(p, (58, s * 6.2), (104, s * 8.0)); rail(p, (-44, s * 26.4), (50, s * 26.4))
    rail(p, (55, -5.2), (55, 5.2))
    for _ in range(26):
        x, y = rng.uniform(-44, 44), rng.choice((-1, 1)) * rng.uniform(24.4, 25.4)
        if min(abs(x + 34), abs(x - 28)) > 5 and clear_of_guns(x, y):
            p.box((x, y, .8), (rng.choice((2.2, 3.4)), 1.3, 1.6), rng.choice(("HullAccent", "HullDark", "PaintAmber")), .08)
    return p


def slab(p, corners, surface, thick, chamfer, mat):
    """An armour slab lying on a surface: corners in x, y; thick > 0 grows along +z, < 0 along -z."""
    cx, cy = sum(q[0] for q in corners) / 4, sum(q[1] for q in corners) / 4
    outline = []                                         # clipped corners leave small notches between neighbours
    for (x0, y0), (x1, y1) in zip(corners, corners[1:] + corners[:1]):
        outline += [(x0 + (x1 - x0) * k, y0 + (y1 - y0) * k) for k in (.07, .5, .93)]
    sign = 1 if thick > 0 else -1
    def ring(h, inset):
        out = []
        for x, y in outline:
            k = max(.3, 1 - inset / math.dist((x, y), (cx, cy)))
            x, y = cx + (x - cx) * k, cy + (y - cy) * k
            out.append(p.bm.verts.new((x, y, surface(x, y) + h)))
        return out
    rings = [ring(-sign * .12, 0), ring(thick - sign * chamfer * .7, 0), ring(thick, chamfer)]
    n, hub = len(outline), p.bm.verts.new((cx, cy, surface(cx, cy) + thick))
    faces = [p.bm.faces.new((rings[2][i], rings[2][(i + 1) % n], hub)) for i in range(n)]
    for lo, hi in zip(rings, rings[1:]):
        faces += [p.bm.faces.new((lo[i], lo[(i + 1) % n], hi[(i + 1) % n], hi[i])) for i in range(n)]
    faces[0].normal_update()
    if faces[0].normal.z * sign < 0:
        for f in faces:
            f.normal_flip()
    for f in faces:
        f.material_index = p.slot(mat)
    slab.count += 1
    size = math.dist(corners[0], corners[1])
    if abs(thick) > .3 and size > 2.5:                    # bolts, a raised second plate, and an access hatch on some
        for x, y in outline:
            x, y = cx + (x - cx) * .88, cy + (y - cy) * .88
            z = surface(x, y) + thick
            p.cylinder((x, y, z - sign * .05), (x, y, z + sign * .07), .11, "HullDark", .09, 8)
        lo, hi = [], []
        for x, y in outline:
            a = (cx + (x - cx) * .74, cy + (y - cy) * .74); b = (cx + (x - cx) * .70, cy + (y - cy) * .70)
            lo.append(p.bm.verts.new((*a, surface(*a) + thick - sign * .03))); hi.append(p.bm.verts.new((*b, surface(*b) + thick + sign * .11)))
        mid = p.bm.verts.new((cx, cy, surface(cx, cy) + thick + sign * .11))
        more = [p.bm.faces.new((hi[i], hi[(i + 1) % n], mid)) for i in range(n)] + [p.bm.faces.new((lo[i], lo[(i + 1) % n], hi[(i + 1) % n], hi[i])) for i in range(n)]
        more[0].normal_update()
        inverted = more[0].normal.z * sign < 0
        for f in more:
            if inverted:
                f.normal_flip()
            f.material_index = p.slot(mat)
        if slab.count % (4 if sign > 0 else 14) == 0:    # the belly keeps few hatches
            z = surface(cx, cy) + thick + sign * .13
            p.box((cx, cy, z), (1.3, .95, .12), "HullDark", .04)
            for e in (-.36, .36):
                p.cylinder((cx - .72, cy + e, z), (cx - .56, cy + e, z), .07, "BareMetal", sides=8)
            p.box((cx + .45, cy, z + sign * .08), (.10, .34, .07), "PaintAmber", .02)


slab.count = 0


def armour():
    """One continuous, swept array of slabs follows the planform; then the keel wedge and the command casemate."""
    p = lib.Part("SM_SkyCarrier_Armour")
    def array(bands, cells, surface, thick, skip, t0=.035, t1=.955):
        for j, (y0, y1, le_fixed) in enumerate(bands):
            for s in (1, -1):
                def at(t, y):
                    le, te, _, _ = lib.lerp_table(PLAN, y)
                    le = le_fixed or le
                    return (le + (te - le) * t, s * y)
                edges = [t0 + (t1 - t0) * k / cells for k in range(cells + 1)]
                if j % 2:
                    edges = [t0] + [(a + b) / 2 for a, b in zip(edges, edges[1:])] + [t1]
                for a, b in zip(edges, edges[1:]):
                    c = [at(a + .0008, y0 + .07), at(b - .0008, y0 + .07), at(b - .0008, y1 - .07), at(a + .0008, y1 - .07)]
                    probes = [(c[i][0] + (c[(i + 1) % 4][0] - c[i][0]) * k, c[i][1] + (c[(i + 1) % 4][1] - c[i][1]) * k) for i in range(4) for k in (0, .33, .67)]
                    if not any(skip(x, abs(y)) for x, y in probes + [(sum(q[0] for q in c) / 4, sum(q[1] for q in c) / 4)]):
                        slab(p, c, surface, thick, .26 if abs(thick) > .4 else .12, "HullLight" if j % 3 else "HullDark")
    near = lambda x, y: fan_gap(x, y) < 1.9 * (.45 if x > 60 else 1)
    array([(3.4, 5.45, 56), (7.6, 11.2, None), (11.2, 14.5, None), (14.5, 19, None), (19, 24.6, None)], 15, under, -.70, near)
    array([(24.6, 28.5, None), (28.5, 32.5, None), (32.5, 36.5, None), (36.5, 40.5, None), (40.5, 44.3, None), (44.3, 48.0, None)], 24, under, -.42, near)
    array([(26.8, 30.6, None), (30.6, 34.6, None), (34.6, 38.6, None), (38.6, 43.4, None), (43.4, 48.2, None)], 24, lambda x, y: upper(y), .20,
          lambda x, y: near(x, y) or x > 6 or -66 < x and y < 43.4 or 43.4 < y and -60 < x < -21)
    # keel wedge: a V-shaped ridge that sheds hits, stepped along its length
    for k, x in enumerate(lib.spaced(-78, 50, 8)[:-1]):
        x0, x1 = x + .10, x + 7.9
        def rib(x, grow):
            t = min(1, (56 - x) / 26, (x + 90) / 26)
            z, h, w = under(x, 0), 2.7 * t + grow, 3.5
            return [(x, w, z + .3), (x, w * .86, z - h * .42), (x, .9, z - h), (x, -.9, z - h), (x, -w * .86, z - h * .42), (x, -w, z + .3)]
        grow = .16 * (k % 2)
        p.loft([rib(x0, 0), rib(x0 + .4, grow + .2), rib(x1 - .4, grow + .2), rib(x1, 0)], lambda c, n, i: "HullDark" if k % 4 == 3 else "HullLight")
    # combat information centre: a low armoured casemate with vision slits only
    for x0, half, h in ((-14, 14, 5.6), (-15, 10, 7.6)):
        z = under(x0, 0)
        def shell(k, d, w):
            l = half * k
            return [(x0 + l, w * .35, z - d), (x0 + l * .62, w, z - d), (x0 - l * .75, w, z - d), (x0 - l, w * .5, z - d),
                    (x0 - l, -w * .5, z - d), (x0 - l * .75, -w, z - d), (x0 + l * .62, -w, z - d), (x0 + l, -w * .35, z - d)]
        p.loft([shell(1.0, 0, 7.0), shell(.97, h * .45, 6.6), shell(.70, h * .92, 4.2), shell(.62, h, 3.6)], lambda c, n, i: "HullLight")
    z = under(-14, 0)
    for s in (1, -1):
        for x in lib.spaced(-22, -7, 2.5):
            p.box((x, s * 6.62, z - 2.35), (1.9, .22, .22), "Glass", .02)
            p.box((x, s * 6.78, z - 1.95), (2.2, .5, .28), "HullDark", .06)
    p.cylinder((-24, 0, z - 6), (-26, 0, z - 13), .22, "HullDark", .05, 10)
    p.box((-15, 0, z - 7.75), (.5, .5, .3), "LightRed", .06)
    return p


PEDESTAL = .95                                           # the guns at the deck edge fire over the guard rail


def clear_of_guns(x, y):
    """Loose gear stays out of the way of the barrels at the deck edge."""
    return all(math.dist((x, y), (gx, s * 24.4)) > 4.6 for gx in (40, -40) for s in (1, -1))


# The belly slopes, so a gun below it hangs on a barbette low enough for the house to turn clear of the skin.
# Twin rail guns: x, y, height, 1 on the deck or -1 under the belly, size, heading at rest. Scenes place and aim them.
TURRETS = [spot for s in (1, -1) for spot in (
    (20, s * 30.1, upper(30.1), 1, .66, s * .10), (-70, s * 27.6, upper(27.6), 1, .50, math.pi - s * .30),
    (68, s * 11.4, under(68, 11.4) - 1.0, -1, .80, s * .06), (-8, s * 21, under(-8, 21) - 2.55, -1, .78, s * 1.1),
    (-68, s * 11.4, under(-68, 11.4) - 1.15, -1, .66, math.pi - s * .25),
    *((x, s * y, under(x, y) - drop, -1, .26, s * a) for x, y, a, drop in ((40, 23.0, 1.5, 2.1), (-36, 22, 1.5, 1.55), (-62, 22, 1.1, 1.45))),
    *((x, s * y, upper(y) + PEDESTAL, 1, .28, s * .9) for x, y in ((40, 24.4), (-40, 24.4))),                      # point defence, deck edge
    (-70, s * 40.5, upper(40.5), 1, .28, s * .9))]
TRUNNION = (3.4, 0, 2.15)                                # the barrels tilt about this point of the house


def turret_ring(p, at, up, size):
    """The part of a turret that stays with the hull: armoured collar, race and its bolts."""
    x, y, z = at
    on = lambda a, b, c: (x + a * size, y + b * size, z + c * size * up)
    if up > 0 and z - upper(y) > .1:
        p.cylinder((x, y, upper(y) - .1), on(0, 0, -.5), 5.0 * size, "HullLight", 4.5 * size, 48)
        for k in range(8):
            a = (k + .5) * math.tau / 8
            p.box((x + 4.75 * size * math.cos(a), y + 4.75 * size * math.sin(a), z - PEDESTAL * .55), (.10, .34, PEDESTAL * .62), "HullDark", .02, Matrix.Rotation(a, 3, "Z"))
    if up < 0:                                          # its root is buried in the hull, whose skin slopes across it
        p.cylinder((x, y, z + 3.4), on(0, 0, -.15), 5.4 * size, "HullLight", 4.7 * size, 48)
        p.cylinder(on(0, 0, -.55), on(0, 0, -.30), 5.0 * size, "HullDark", 5.0 * size, 48)
    p.cylinder(on(0, 0, -.6), on(0, 0, .7), 4.5 * size, "HullDark", 4.2 * size, 48)
    p.cylinder(on(0, 0, .7), on(0, 0, .98), 3.9 * size, "BareMetal", 3.9 * size, 48)
    for k in range(24):
        a = k * math.tau / 24
        p.box(on(4.25 * math.cos(a), 4.25 * math.sin(a), .72), (.26 * size, .26 * size, .2 * size), "BareMetal", .03 * size, Matrix.Rotation(a, 3, "Z"))


def turret():
    """Faceted low house that turns about its origin; barrels point along +X."""
    p = lib.Part("SM_CarrierTurret")
    def house(z, k, nose):
        return [(5.0 * k + nose, 1.5 * k, z), (3.0 * k, 3.5 * k, z), (-2.6 * k, 3.7 * k, z), (-4.9 * k, 2.3 * k, z), (-4.9 * k, -2.3 * k, z), (-2.6 * k, -3.7 * k, z), (3.0 * k, -3.5 * k, z), (5.0 * k + nose, -1.5 * k, z)]
    p.loft([house(1.0, .88, 0), house(1.12, .94, 0), house(1.7, 1.0, .1), house(2.7, .86, -.5), house(3.22, .63, -.95), house(3.35, .57, -1.05)],
           lambda c, n, i: "HullDark" if c.z < 1.1 else "HullLight")
    p.box((-1.2, 0, 3.42), (2.6, 1.3, .16), "HullLight", .05); p.cylinder((-1.7, 0, 3.4), (-1.7, 0, 3.62), .48, "HullDark", .44, 28)   # hatch
    p.cylinder((-1.7, 0, 3.62), (-1.7, 0, 3.68), .38, "HullLight", .35, 28)
    p.box((-1.16, 0, 3.58), (.10, .42, .06), "PaintAmber", .02)
    for s in (1, -1):                                  # side applique, sight, vents, lifting eyes, stowage
        lean = Matrix.Rotation(-s * -.42, 3, "X")
        p.box((-.2, s * 3.55, 2.0), (4.4, .35, 1.0), "HullLight", .12, lean)
        for k in range(6):
            q = Vector((-2.1 + k * .76, s * 3.74, 2.06)); out = lean @ Vector((0, s, 0))
            for h in (-.34, .34):
                b = q + lean @ Vector((0, 0, h))
                p.cylinder(b - out * .05, b + out * .05, .055, "BareMetal", sides=6)
        p.box((.9, s * 1.5, 3.4), (1.2, .7, .5), "HullDark", .10); p.box((1.52, s * 1.5, 3.42), (.06, .45, .25), "Glass")
        for k in range(5):
            p.box((-3.0 + k * .34, s * 1.1, 3.38), (.14, 1.2, .14), "HullDark", .02)
        p.box((-4.35, s * 1.3, 2.2), (.7, 1.5, .8), "HullDark", .10)
        for k in range(3):
            p.cylinder((-2.6 + k * .5, s * 2.75, 2.70), (-2.6 + k * .5, s * 3.05, 3.20), .13, "HullDark", sides=12)
        p.cylinder((-4.2, s * 2.0, 2.7), (-4.4, s * 2.0, 5.4), .035, "HullDark", .012, 8)
        p.box((2.6, s * 1.25, 2.3), (1.1, 1.9, 1.7), "HullDark", .16)                                             # cheeks the barrels tilt between
        p.box((3.35, s * 2.28, 2.15), (1.3, .22, 1.2), "HullLight", .06)
    p.box((3.35, 0, 2.15), (1.3, .60, 1.2), "HullLight", .06)
    p.box((-.3, 2.62, 2.92), (.9, .5, .05), "PaintAmber", .01, Matrix.Rotation(-.62, 3, "X"))
    return p


def turret_guns():
    """Split-rail barrels with a lit bore, origin on the trunnion."""
    p = lib.Part("SM_CarrierTurret_Guns")
    p.cylinder((0, -2.35, 0), (0, 2.35, 0), .34, "BareMetal", sides=24)
    for s in (1, -1):
        b = lambda x, y, z, size, mat, bevel=.05: p.box((x, s * 1.25 + y, z), size, mat, bevel)
        b(1.2, 0, 0, (3.0, 1.5, 1.25), "HullDark", .20)
        for q in (1, -1):
            b(7.6, 0, q * .30, (11.6, .62, .30), "HullLight", .06)
            b(7.6, q * .36, 0, (10.4, .10, .34), "BareMetal", .02)
            p.cylinder((2.6, s * 1.25 + q * .52, .52), (7.0, s * 1.25 + q * .40, .46), .075, "BareMetal", sides=10)          # recoil cylinders
        b(7.6, 0, 0, (11.0, .16, .12), "LightCool", 0)
        for x in (3.4, 5.6, 7.8, 10.0, 12.2):
            b(x, 0, 0, (.42, .98, 1.02), "HullDark", .10)
            for q in (1, -1):
                p.cylinder((x, s * 1.25 + q * .30, .50), (x, s * 1.25 + q * .30, .56), .06, "BareMetal", sides=6)
        b(12.75, 0, 0, (.18, 1.02, 1.06), "PaintAmber", .06)
        b(13.5, 0, 0, (.7, 1.0, 1.05), "BareMetal", .14)
        for k in range(3):                                                                                                 # heat on the muzzle
            b(13.32 + k * .18, 0, 0, (.07, 1.06, 1.12), "HotMetal", .03)
    return p


def weapons():
    p = lib.Part("SM_SkyCarrier_Weapons")
    for x, y, z, up, size, _ in TURRETS:
        turret_ring(p, (x, y, z), up, size)
    for s in (1, -1):
        for i in range(13):                             # vertical launch cells in the outer wing
            for j in range(2):
                x, y = -26 - i * 2.3, s * (45.0 + j * 1.75)
                z = upper(y) + .10
                p.box((x, y, z), (2.1, 1.6, .34), "HullDark", .06)
                p.box((x, y, z + .20), (1.7, 1.22, .16), "HullLight", .05)
                p.box((x - .86, y, z + .24), (.14, .9, .16), "BareMetal", .02)
        for x in (-26 + 1.6, -26 - 12 * 2.3 - 1.6):
            p.box((x, s * 45.9, upper(45.9) + .12), (.3, 3.4, .06), "PaintAmber")
    return p


def steps():
    import bpy
    for make in (airframe, edges, lift, armour, weapons, bridge, deck):
        ob = make().build(smooth_deg=30)
        if make is airframe:
            cut_ducts(ob)
        yield
    upper_stage = rotor("SM_LiftFan_Upper", 19, 1).build("LiftFans", smooth_deg=40)
    lower_stage = rotor("SM_LiftFan_Lower", 15, -1).build("LiftFans", smooth_deg=40)
    for o in (upper_stage, lower_stage):
        o.location = (0, 0, 400)
    house, guns = turret().build("Turrets", smooth_deg=30), turret_guns().build("Turrets", smooth_deg=30)
    for o in (house, guns):
        o.location = (0, 0, 440)
    group = bpy.data.collections.get("PreviewFans") or bpy.data.collections.new("PreviewFans")
    if group.name not in bpy.context.scene.collection.children:
        bpy.context.scene.collection.children.link(group)
    for o in list(group.objects):
        bpy.data.objects.remove(o)
    for i, ((x, y), (z0, z1, size)) in enumerate(duct.levels.items()):
        for z, stage in ((z0, upper_stage), (z1, lower_stage)):
            o = bpy.data.objects.new("PreviewFan", stage.data)
            o.location, o.scale, o.rotation_euler = (x, y, z), (size,) * 3, (0, 0, i * .37)
            group.objects.link(o)
    for x, y, z, up, size, heading in TURRETS:
        frame = Matrix.Translation((x, y, z)) @ Matrix.Rotation(heading, 4, "Z") @ Matrix.Rotation(0 if up > 0 else math.pi, 4, "X") @ Matrix.Scale(size, 4)
        for mesh, local in ((house.data, Matrix()), (guns.data, Matrix.Translation(TRUNNION) @ Matrix.Rotation(-.12, 4, "Y"))):
            o = bpy.data.objects.new("PreviewTurret", mesh)
            o.matrix_world = frame @ local
            group.objects.link(o)
    yield
