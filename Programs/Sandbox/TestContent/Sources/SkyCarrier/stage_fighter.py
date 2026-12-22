"""Carrier fighter: 16.4 m long, 11.6 m span, cranked wing, canted fins, flat twin nozzles."""
import math

import bmesh

import carrier_lib as lib
from mathutils import Matrix, Vector

# x, half width at the chine, chine z, top z, bottom z
BODY = [(8.4, .04, 1.95, 1.98, 1.92), (7.4, .42, 1.95, 2.22, 1.72), (6.0, .78, 1.98, 2.52, 1.50), (4.4, 1.02, 2.02, 2.78, 1.36),
        (2.6, 1.55, 2.06, 2.92, 1.24), (0.5, 2.05, 2.08, 2.96, 1.16), (-2.5, 2.15, 2.06, 2.84, 1.16), (-5.0, 1.95, 2.02, 2.60, 1.30),
        (-6.9, 1.55, 1.98, 2.34, 1.58)]


def smooth(points, steps=5):
    """Catmull-Rom through the points, end points included."""
    out, q = [], [points[0]] + points + [points[-1]]
    for a, b, c, d in zip(q, q[1:], q[2:], q[3:]):
        for k in range(steps):
            u = k / steps
            out.append(tuple(.5 * (2 * B + (C - A) * u + (2 * A - 5 * B + 4 * C - D) * u * u + (3 * B - A - 3 * C + D) * u ** 3) for A, B, C, D in zip(a, b, c, d)))
    return out + [points[-1]]


def body(x):
    """BODY sampled smoothly along the fuselage."""
    table = BODY[::-1]
    i = min(max(0, sum(r[0] <= x for r in table) - 1), len(table) - 2)
    q = [table[max(0, i - 1)], table[i], table[i + 1], table[min(len(table) - 1, i + 2)]]
    u, out = (x - q[1][0]) / (q[2][0] - q[1][0]), []
    for A, B, C, D in list(zip(*q))[1:]:
        out.append(.5 * (2 * B + (C - A) * u + (2 * A - 5 * B + 4 * C - D) * u * u + (3 * B - A - 3 * C + D) * u ** 3))
    return out


def ring(x):
    w, c, t, b = body(x)
    top = smooth([(0, t), (w * .30, t - (t - c) * .08), (w * .62, t - (t - c) * .38), (w, c)])
    low = smooth([(w, c), (w * .78, c - (c - b) * .62), (w * .45, b), (0, b)])
    half = top + low[1:]
    return [(x, y, z) for y, z in half] + [(x, -y, z) for y, z in half[-2:0:-1]]


def skin_z(x, y):
    """Height of the upper fuselage skin."""
    row = ring(x)[:16]
    y = abs(y)
    for (_, y0, z0), (_, y1, z1) in zip(row, row[1:]):
        if y0 <= y <= y1:
            return z0 + (z1 - z0) * (y - y0) / max(1e-6, y1 - y0)
    return row[-1][2]


# x, half width at the sill, height of the glass above the sill
CANOPY = [(6.45, .03, .01), (6.1, .25, .17), (5.6, .40, .37), (5.0, .49, .56), (4.4, .52, .64), (3.8, .51, .60), (3.1, .43, .42), (2.5, .28, .20), (2.05, .05, .02)]


def cockpit(p):
    """An open tub with seat, pilot and panel under a tinted bubble canopy."""
    rows = smooth(CANOPY, 8)
    shape = lambda x: lib.lerp_table(sorted(rows), x)
    for f in [f for f in p.bm.faces if f.normal.z > .3]:            # open the fuselage below the glass
        c = f.calc_center_median()
        if 2.75 < c.x < 5.85 and abs(c.y) < shape(c.x)[0] * .90 and abs(c.z - skin_z(c.x, c.y)) < .06:
            p.bm.faces.remove(f)
    def rim(x, h):
        w = shape(x)[0] * .93
        return [(x, w, skin_z(x, w) + .01 if h is None else h), (x, -w, skin_z(x, w) + .01 if h is None else h)]
    xs = lib.spaced(2.7, 5.9, .2)
    left, right, floor = [rim(x, None)[0] for x in xs], [rim(x, None)[1] for x in xs], 1.72
    for a, b in zip(left, left[1:]):                                 # tub walls face the pilot
        p.poly([a, b, (b[0], b[1] * .85, floor), (a[0], a[1] * .85, floor)], "Cockpit")
    for a, b in zip(right, right[1:]):
        p.poly([b, a, (a[0], a[1] * .85, floor), (b[0], b[1] * .85, floor)], "Cockpit")
    p.poly([(xs[0], -.4, floor), (xs[-1], -.4, floor), (xs[-1], .4, floor), (xs[0], .4, floor)], "Cockpit")
    for e, x in ((1, xs[0]), (-1, xs[-1])):
        q = [(x, -shape(x)[0] * .93, floor), (x, shape(x)[0] * .93, floor), (x, shape(x)[0] * .93, skin_z(x, .3)), (x, -shape(x)[0] * .93, skin_z(x, .3))]
        p.poly(q if e > 0 else q[::-1], "Cockpit")
    lean = Matrix.Rotation(-.34, 3, "Y")                              # ejection seat, reclined
    p.box((3.92, 0, 2.42), (.20, .52, 1.10), "Cockpit", .05, lean); p.box((4.22, 0, 1.98), (.62, .52, .18), "Cockpit", .05)
    p.box((3.70, 0, 2.94), (.20, .34, .26), "JetDark", .05, lean)
    for y in (-.20, .20):
        p.box((4.05, y, 2.45), (.05, .07, .80), "PaintAmber", .01, lean)
    p.box((4.10, 0, 2.38), (.26, .42, .58), "FlightSuit", .10, lean)  # pilot
    p.lathe((3.98, 0, 2.86), [(.01, .165)] + [(.155 * math.sin(t), .165 * math.cos(t)) for t in (math.pi * j / 12 for j in range(1, 12))] + [(.01, -.165)], "Helmet", 28)
    p.lathe((4.012, 0, 2.875), [(.148 * math.sin(t), .148 * math.cos(t)) for t in (math.pi * j / 14 for j in range(5, 10))], "Glass", 28)   # visor
    p.box((4.13, 0, 2.765), (.10, .12, .11), "Rubber", .035); p.cylinder((4.17, .02, 2.74), (4.26, .10, 2.45), .022, "Rubber", sides=10)
    p.box((3.82, 0, 2.50), (.10, .60, 1.05), "Rubber", .03, lean); p.box((4.24, 0, 2.46), (.05, .05, .42), "Rubber", .01, lean)
    for y in (-.25, .25):
        p.cylinder((4.12, y, 2.54), (4.52, y * 1.15, 2.22), .065, "FlightSuit", .05, 12)
        p.cylinder((4.30, y * .5, 2.06), (4.86, y * .6, 2.10), .09, "FlightSuit", .07, 12)
    p.box((5.18, 0, 2.36), (.42, .74, .34), "Cockpit", .06); p.box((5.06, 0, 2.60), (.62, .62, .10), "Cockpit", .04, Matrix.Rotation(.12, 3, "Y"))
    for y in (-.22, 0, .22):
        p.box((4.965, y, 2.38), (.02, .17, .17), "ScreenGreen" if y == 0 else "Glass", .004)
    p.box((4.98, 0, 2.74), (.02, .20, .18), "CanopyGlass", 0, Matrix.Rotation(-.5, 3, "Y"))
    def arc(x, grow=0.0):
        w, h = shape(x)
        base, out = skin_z(x, w), []
        for i in range(25):
            t = math.pi * i / 24
            out.append((x, (w + grow) * math.copysign(abs(math.cos(t)) ** .86, math.cos(t)), base - .02 + (h + .02 + grow) * math.sin(t) ** .92))
        return out
    glass = [q[0] for q in rows]
    hoops = [arc(x) for x in glass]
    for a, b in zip(hoops, hoops[1:]):
        for i in range(24):
            f = p.poly([a[i], a[i + 1], b[i + 1], b[i]], "CanopyGlass")
            f.normal_update()
            if f.normal.dot(f.calc_center_median() - lib.Vector((f.calc_center_median().x, 0, 2.3))) < 0:
                f.normal_flip()
    glazed = {v for f in p.bm.faces if f.material_index == p.slot("CanopyGlass") for v in f.verts}
    bmesh.ops.remove_doubles(p.bm, verts=list(glazed), dist=1e-4)     # one continuous, smoothly shaded shell
    def tube(points, r):
        for a, b in zip(points, points[1:]):
            p.cylinder(a, b, r, "JetDark", sides=10)
    for s in (0, -1):
        tube([h[s] for h in hoops[1:-1]], .020)
    tube(arc(5.32, .005), .034); tube(arc(3.35, .005), .030)


def fighter():
    p = lib.Part("SM_CarrierFighter")
    xs = lib.spaced(-6.9, 8.4, 0.17)
    p.loft([ring(x) for x in xs], lambda c, n, i: "JetSkin")
    def surface(rows, thick, place=None):
        """An aerofoil surface through (span y, leading edge x, trailing edge x, z), with a rounded nose."""
        shape = smooth([(0, 0), (.015, .34), (.06, .64), (.16, .90), (.32, 1), (.52, .82), (.76, .42), (1, .02)], 3)
        shape += [(u, -v * .62) for u, v in shape[-2:0:-1]]
        rings = []
        for i in range(len(rows) - 1):
            n = max(2, round(abs(rows[i + 1][0] - rows[i][0]) / .16))
            for k in range(n + (i == len(rows) - 2)):
                y, le, te, z = (a + (b - a) * k / n for a, b in zip(rows[i], rows[i + 1]))
                h = thick * (1 - .74 * (y - rows[0][0]) / (rows[-1][0] - rows[0][0]))
                ring = [Vector((le + (te - le) * u, y, z + v * h / 2)) for u, v in shape]
                rings.append([place @ q for q in ring] if place else ring)
        p.loft(rings, lambda c, n, i: "JetSkin")
    surface([(1.2, 3.55, -5.15, 2.05), (1.5, 3.0, -5.0, 2.05), (4.0, -1.2, -3.7, 2.03), (5.8, -2.9, -4.1, 2.0)], .52)
    surface([(1.1, -4.4, -7.5, 1.99), (1.3, -4.7, -7.4, 1.99), (3.0, -6.6, -7.7, 1.96)], .22)
    surface([(0, -3.6, -6.5, 0), (2.5, -5.6, -6.7, 0)], .24, Matrix.Translation((0, 1.35, 2.22)) @ Matrix.Rotation(1.10, 4, "X"))
    p.box((-5.05, 1.36, 2.30), (2.9, .30, .22), "JetSkin", .09, Matrix.Rotation(1.10 - math.pi / 2, 3, "X"))   # fin root fairing
    # engine nacelles rise out of the aft back and run into the nozzles
    rings = []
    for x in lib.spaced(-6.95, .6, .15):
        t = min(1, (.6 - x) / 2.6); t = t * t * (3 - 2 * t); w, top = .30 + .30 * t, skin_z(x, .74) - .30 + (.50 - .05 * max(0, -x - 5)) * t
        rings.append([(x, .74 + w * math.cos(a), top - .30 + .30 * math.copysign(abs(math.sin(a)) ** .8, math.sin(a))) for a in (math.tau * j / 28 for j in range(28))])
    p.loft(rings, lambda c, n, i: "JetSkin")
    def duct(x, y0, y1, z0, z1, rake):              # raked intake: outer skin, lip, dark throat
        return [(x + rake, y0, z1), (x, y0, z0), (x - rake * .4, y1, z0 + .10), (x + rake * .6, y1, z1 - .04)]
    outer = [duct(-2.2, 1.0, 1.62, 1.62, 2.02, 0), duct(-0.4, 1.0, 2.10, 1.20, 2.10, 0), duct(1.6, 1.12, 2.06, 1.24, 2.14, .1), duct(3.3, 1.12, 1.98, 1.30, 2.16, .55)]
    inner = [duct(3.3, 1.18, 1.92, 1.36, 2.10, .55), duct(1.4, 1.22, 1.80, 1.42, 2.04, .1)]
    p.loft(outer, lambda c, n, i: "JetSkin", caps=False)
    p.loft([outer[-1], inner[0]], lambda c, n, i: "JetDark", caps=False)
    p.loft(inner, lambda c, n, i: "Rubber", caps=False)
    p.poly(outer[0][::-1], "JetSkin"); p.poly(inner[1], "Rubber")
    for x, y, l, w in ((-3.0, .55, 1.5, .5), (-1.0, .55, 1.1, .35), (.6, .75, .7, .4)):   # dorsal grilles
        p.box((x, y, lib.lerp_table(BODY[::-1], x)[2] - .012), (l, w, .07), "JetDark", .02)
    for e in (1, -1):                                    # flat nozzle: overlapping petals, side walls, actuators
        for k in range(4):                               # each petal ends in a point
            y, w = .355 + k * .257, .125
            rows = ((-6.55, 1, .335), (-7.55, 1, .245), (-7.98, .08, .205))
            rings = [[(x, y - w * f, 1.955 + e * h), (x, y + w * f, 1.955 + e * h), (x, y + w * f, 1.955 + e * (h - .05)), (x, y - w * f, 1.955 + e * (h - .05))] for x, f, h in rows]
            p.loft(rings if e > 0 else [r[::-1] for r in rings], lambda c, n, i: "HotMetal")
            p.box((-6.62, y, 1.955 + e * .345), (.34, .11, .06), "BareMetal", .015)
        p.box((-7.10, .74 + e * .545, 1.955), (1.15, .06, .56), "HotMetal", .02)
    p.box((-6.93, .74, 1.955), (.04, 1.0, .42), "Rubber")
    for r, m in ((.17, "HotMetal"), (.13, "JetBurner"), (.06, "BareMetal")):
        for y in (.50, .98):
            p.cylinder((-6.95, y, 1.955), (-6.97 - (.17 - r), y, 1.955), r, m, sides=24)
    p.cylinder((-1.7, 1.55, 1.3), (-1.9, 1.75, .42), .09, "BareMetal", sides=10)
    p.cylinder((-1.9, 1.62, .42), (-1.9, 1.92, .42), .42, "Rubber", sides=28)
    p.cylinder((-1.9, 1.60, .42), (-1.9, 1.94, .42), .24, "WheelHub", sides=28)
    for k in range(8):
        a = math.tau * k / 8
        p.cylinder((-1.9 + .15 * math.cos(a), 1.93, .42 + .15 * math.sin(a)), (-1.9 + .15 * math.cos(a), 1.945, .42 + .15 * math.sin(a)), .030, "Rubber", sides=10)
    p.cylinder((-1.9, 1.93, .42), (-1.9, 1.965, .42), .07, "BareMetal", sides=16); p.box((-1.15, 1.66, 1.02), (.05, .62, .52), "JetSkin", .01)
    p.box((-1.8, 1.25, .95), (1.3, .04, .75), "JetSkin")
    p.box((-3.35, 5.80, 2.00), (.22, .035, .045), "LightRed")
    for y, x in ((2.35, -3.95), (3.35, -3.70), (4.60, -3.55)):   # hinge fairings below the flaps
        p.box((x, y, 1.90), (.95, .11, .15), "JetSkin", .04, taper=(1.15, 1))
    for y, x in ((2.75, -.55), (3.75, -1.45)):           # pylons and stores
        p.box((x, y, 1.77), (1.45, .10, .34), "JetSkin", .03, taper=(1.12, 1)); p.box((x, y, 1.575), (1.75, .15, .09), "JetDark", .03)
        p.cylinder((x - 1.35, y, 1.41), (x + 1.10, y, 1.41), .092, "StoreGrey", sides=24)
        p.cylinder((x + 1.10, y, 1.41), (x + 1.42, y, 1.41), .092, "JetDark", .055, 24); p.cylinder((x + 1.42, y, 1.41), (x + 1.55, y, 1.41), .055, "Glass", .012, 24)
        p.cylinder((x + .55, y, 1.41), (x + .61, y, 1.41), .095, "PaintAmber", sides=24); p.cylinder((x - 1.40, y, 1.41), (x - 1.35, y, 1.41), .066, "Rubber", sides=20)
        for k in range(4):
            turn = Matrix.Rotation(math.pi / 4 + k * math.pi / 2, 3, "X")
            for q, c, h in ((-1.12, .34, .22), (.12, .30, .15)):
                p.box(Vector((x + q, y, 1.41)) + turn @ Vector((0, 0, .09 + h / 2)), (c, .012, h), "JetDark", 0, turn, (.5, 1), (-c * .22, 0))
    for k in range(5):                                   # static wicks
        p.cylinder((-4.05 + k * .02, 4.3 + k * .32, 2.01), (-4.30 + k * .02, 4.3 + k * .32, 2.01), .007, "Rubber", sides=5)
    for k in range(7):                                   # cooling gills
        x = -3.9 - k * .16
        p.box((x, .62, skin_z(x, .62) + .012), (.085, .52, .035), "JetDark", .01, Matrix.Rotation(.45, 3, "Y"))
    p.cylinder((2.75, .98, 2.47), (3.75, .92, 2.385), .075, "JetDark", .05, 18); p.cylinder((3.70, .922, 2.389), (3.80, .916, 2.381), .036, "Rubber", sides=14)   # gun
    p.cylinder((6.85, .50, 1.98), (7.30, .56, 1.98), .016, "BareMetal", .008, 8)
    p.cylinder((-1.55, 1.50, 1.35), (-2.35, 1.42, 1.62), .05, "BareMetal", sides=10); p.cylinder((-1.86, 1.62, .62), (-1.62, 1.64, .98), .032, "BareMetal", sides=8)
    p.mirror_y()
    for x, h in ((1.75, .26), (-2.1, .30)):              # blade aerials, dorsal spine, probe, taxi light
        p.box((x, 0, skin_z(x, 0) + h / 2 - .02), (.26, .022, h), "JetDark", .006, taper=(.55, 1), shift=(-.07, 0))
    rings = []                                           # dorsal spine fades in behind the canopy and out between the engines
    for x in lib.spaced(-5.4, 2.0, .2):
        t = math.sin(math.pi * (x + 5.4) / 7.4) ** .5 if -5.4 < x < 2.0 else 0
        rings.append([(x, .26 * math.cos(a), skin_z(x, 0) - .10 + .22 * t * math.copysign(abs(math.sin(a)) ** .7, math.sin(a))) for a in (math.tau * (j + .5) / 24 for j in range(24))])
    p.loft(rings, lambda c, n, i: "JetSkin", caps=False)
    p.box((-3.3, 0, 1.16), (.34, .02, .24), "JetDark", .006); p.cylinder((8.38, 0, 1.95), (9.05, 0, 1.95), .020, "BareMetal", .007, 10)
    p.box((5.02, .10, 1.05), (.05, .10, .10), "LightCool", .01)
    p.cylinder((5.1, 0, 1.4), (5.3, 0, .34), .08, "BareMetal", sides=10)
    for y in (-.17, .17):
        p.cylinder((5.3, y - .07, .34), (5.3, y + .07, .34), .27, "Rubber", sides=28)
        p.cylinder((5.3, y - .085, .34), (5.3, y + .085, .34), .15, "WheelHub", sides=20)
    for y in (-.36, .36):
        p.box((5.15, y, 1.12), (1.15, .035, .50), "JetSkin", .01, Matrix.Rotation(math.copysign(.18, -y), 3, "X"))
    cockpit(p)
    return p


# preview only: x, y, heading in degrees. Two on the launch rails, herringbone rows inboard of the lift fans, one below the bridge
PARKED = [(6, 11, 0), (6, -11, 0), (-20, 19.5, -60), (-6, 19, -60), (12, 19.5, -60), (-22, -19.5, 60), (-6, -19.5, 60), (12, -19.5, 60), (-52, 0, 0)]


def project(ob):
    """Dedicated UVs: each skin face takes the view it faces, in the layout painted by make_fighter_textures.py."""
    import make_fighter_textures as sheet
    me, layer = ob.data, ob.data.uv_layers[0].data
    skin = [i for i, m in enumerate(me.materials) if m.name == "JetSkin"]
    for f in me.polygons:
        if f.material_index in skin:
            n = f.normal
            view = ("top" if n.z > 0 else "bottom") if abs(n.z) > .55 else ("left" if n.y > 0 else "right")
            for li in f.loop_indices:
                layer[li].uv = sheet.uv(view, *me.vertices[me.loops[li].vertex_index].co)


def steps():
    import math, bpy
    ob = fighter().build("CarrierFighter", smooth_deg=38)
    project(ob)
    from stage_drones import weather
    weather(ob, .85, -5.4)
    ob.location = (0, 0, 400)
    yield
    group = bpy.data.collections.get("Preview") or bpy.data.collections.new("Preview")
    if group.name not in bpy.context.scene.collection.children:
        bpy.context.scene.collection.children.link(group)
    for o in list(group.objects):
        bpy.data.objects.remove(o)
    for x, y, a in PARKED:
        o = bpy.data.objects.new("ParkedFighter", ob.data)
        o.location, o.rotation_euler = (x, y, 0.0), (0, 0, math.radians(a))
        group.objects.link(o)
        yield
