"""Carrier fighter: 16.4 m long, 11.6 m span, cranked wing, canted fins, flat twin nozzles."""
import carrier_lib as lib
from mathutils import Matrix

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


def plate(p, outline, z, thick, mat, place=None):
    """A thin lifting surface: full thickness inside, sharp edge around the outline."""
    n = len(outline)
    cx, cy = sum(q[0] for q in outline) / n, sum(q[1] for q in outline) / n
    place = place or Matrix()
    def verts(scale, dz):
        return [p.bm.verts.new(place @ lib.Vector((cx + (x - cx) * scale, cy + (y - cy) * scale, z + dz))) for x, y in outline]
    rim, top, low = verts(1, 0), verts(.80, thick / 2), verts(.80, -thick / 2)
    faces = [p.bm.faces.new(top), p.bm.faces.new(low[::-1])]
    for i in range(n):
        j = (i + 1) % n
        faces += [p.bm.faces.new((rim[i], rim[j], top[j], top[i])), p.bm.faces.new((rim[j], rim[i], low[i], low[j]))]
    for f in faces:
        f.material_index = p.slot(mat)


def fighter():
    p = lib.Part("SM_CarrierFighter")
    xs = lib.spaced(-6.9, 8.4, 0.17)
    p.loft([ring(x) for x in xs], lambda c, n, i: "JetDark" if c.x > 7.3 else "JetSkin")
    wing = [(3.0, 1.5), (-1.2, 4.0), (-2.9, 5.8), (-4.1, 5.8), (-3.7, 3.6), (-5.0, 1.5)]
    tail = [(-4.7, 1.3), (-6.6, 3.0), (-7.7, 3.0), (-7.4, 1.2)]
    fin = [(-3.7, 0), (-5.6, 2.5), (-6.7, 2.5), (-6.5, 0)]
    plate(p, wing[::-1], 2.05, .26, "JetSkin")
    plate(p, tail[::-1], 2.0, .14, "JetSkin")
    plate(p, fin, 0, .14, "JetSkin", Matrix.Translation((0, 1.35, 2.25)) @ Matrix.Rotation(1.10, 4, "X"))
    def duct(x, y0, y1, z0, z1, rake):              # raked intake: outer skin, lip, dark throat
        return [(x + rake, y0, z1), (x, y0, z0), (x - rake * .4, y1, z0 + .10), (x + rake * .6, y1, z1 - .04)]
    outer = [duct(-0.4, 1.0, 2.10, 1.20, 2.10, 0), duct(1.6, 1.12, 2.06, 1.24, 2.14, .1), duct(3.3, 1.12, 1.98, 1.30, 2.16, .55)]
    inner = [duct(3.3, 1.18, 1.92, 1.36, 2.10, .55), duct(1.4, 1.22, 1.80, 1.42, 2.04, .1)]
    p.loft(outer, lambda c, n, i: "JetSkin", caps=False)
    p.loft([outer[-1], inner[0]], lambda c, n, i: "JetDark", caps=False)
    p.loft(inner, lambda c, n, i: "Rubber", caps=False)
    p.poly(inner[1], "Rubber")
    for x, y, l, w in ((-3.0, .55, 1.5, .5), (-1.0, .55, 1.1, .35), (.6, .75, .7, .4)):   # dorsal grilles
        p.box((x, y, lib.lerp_table(BODY[::-1], x)[2] - .05), (l, w, .10), "JetDark", .02)
    p.box((-7.15, .74, 1.96), (1.2, 1.16, .60), "BareMetal", .05, taper=(.8, .92))
    p.box((-7.78, .74, 1.95), (.06, .94, .36), "JetBurner")
    p.cylinder((-1.7, 1.55, 1.3), (-1.9, 1.75, .42), .09, "BareMetal", sides=10)
    p.cylinder((-1.9, 1.62, .42), (-1.9, 1.92, .42), .42, "Rubber", sides=28)
    p.cylinder((-1.9, 1.60, .42), (-1.9, 1.94, .42), .22, "PaintWhite", sides=20)
    p.box((-1.8, 1.25, .95), (1.3, .04, .75), "JetSkin")
    p.box((-3.95, 5.72, 2.06), (.24, .10, .08), "LightRed")
    p.mirror_y()
    p.cylinder((5.1, 0, 1.4), (5.3, 0, .34), .08, "BareMetal", sides=10)
    for y in (-.17, .17):
        p.cylinder((5.3, y - .07, .34), (5.3, y + .07, .34), .27, "Rubber", sides=28)
        p.cylinder((5.3, y - .085, .34), (5.3, y + .085, .34), .14, "PaintWhite", sides=18)
    canopy = smooth([(6.3, .05, 2.44, .03), (5.7, .36, 2.50, .30), (4.9, .50, 2.62, .56), (4.0, .52, 2.72, .60), (3.1, .42, 2.82, .40), (2.2, .12, 2.88, .08)], 7)
    def hoop(q, grow=0.0):
        x, w, z, h = q
        half = smooth([(0, z + h + grow), (w * .55, z + h * .82 + grow), (w + grow, z + h * .3), (w + grow, z - .12)], 5)
        return [(x, y, v) for y, v in half] + [(x, -y, v) for y, v in half[:0:-1]]
    p.loft([hoop(q) for q in canopy[::-1]], lambda c, n, i: "Glass", caps=False)
    for x0, x1 in ((5.32, 5.42), (3.05, 3.20)):          # windscreen bow and aft frame
        rows = [q for q in canopy if x0 - .2 < q[0] < x1 + .2]
        q = min(canopy, key=lambda r: abs(r[0] - x0))
        p.loft([hoop((x0, *q[1:]), .025), hoop((x1, *q[1:]), .025)], lambda c, n, i: "JetDark", caps=False)
    return p


# x, y, heading in degrees: parked rows, one on each launch rail, one under the portal
PARKED = [(-58, 29, -35), (-46.5, 40, -90), (-12, 40, -150), (-33, 40.5, -90), (-58, -29, 35), (-44, -40, 90), (-28, -40, 90),
          (-10, -40, 145), (34, 38, -110), (36, -38, 110), (7, 6.6, 0), (7, -6.6, 0), (-92, 1, 0), (44, 27, -160)]


def steps():
    import math, bpy
    ob = fighter().build("CarrierFighter", smooth_deg=38)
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
