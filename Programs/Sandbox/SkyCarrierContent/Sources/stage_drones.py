"""Unmanned aircraft of the sky carrier. Both are original designs; spinning parts are separate meshes.

SM_ReconDrone   long-endurance armed reconnaissance drone: 15 m span, twin booms, inverted V tail, pusher propeller
SM_StrikeDrone  heavy quad drone: 3.5 m across, armoured body, four ducted rotors, gun and missile pods
"""
import math
import carrier_lib as lib
from mathutils import Matrix, Vector

RECON_PROPELLER = (-4.22, 0.0, 1.34)                      # shaft position; the propeller turns about x
STRIKE_ROTORS = [(s * .98, t * 1.12, .86) for s in (1, -1) for t in (1, -1)]
STRIKE_RADIUS = .56


def foil(p, sections, mat, tip=True):
    """Lofts an aerofoil through sections (leading edge point, chord, thickness, up vector)."""
    shape = [(0, 0), (.03, .42), (.12, .78), (.30, 1), (.55, .78), (.80, .36), (1, .02), (.80, -.10), (.55, -.30), (.30, -.44), (.12, -.38), (.03, -.24)]
    rings = [[Vector(at) + Vector((-u * chord, 0, 0)) + Vector(up).normalized() * (v * thick / 2) for u, v in shape] for at, chord, thick, up in sections]
    p.loft(rings, lambda c, n, i: mat, caps=tip)


def egg(x, w, zc, up, down, n=32):
    """Fuselage section: a rounded box, fuller above than below."""
    out = []
    for i in range(n):
        t = math.tau * i / n; c, s = math.cos(t), math.sin(t)
        out.append((x, w * math.copysign(abs(c) ** .80, c), zc + (up if s > 0 else down) * math.copysign(abs(s) ** .86, s)))
    return out


def curve(rows, step):
    from stage_fighter import smooth
    n = max(2, round(abs(rows[0][0] - rows[1][0]) / step))
    return smooth(rows, n)


def wheel(p, x, y, z, r, w):
    p.cylinder((x, y - w / 2, z), (x, y + w / 2, z), r, "Rubber", sides=28)
    p.cylinder((x, y - w / 2 - .012, z), (x, y + w / 2 + .012, z), r * .55, "BareMetal", sides=20)


def missile(p, x, y, z, length, r):
    p.cylinder((x - length / 2, y, z), (x + length * .36, y, z), r, "StoreGrey", sides=18)
    p.cylinder((x + length * .36, y, z), (x + length * .46, y, z), r, "Glass", r * .55, 18); p.cylinder((x + length * .46, y, z), (x + length * .5, y, z), r * .55, "Glass", r * .12, 18)
    p.cylinder((x + length * .12, y, z), (x + length * .15, y, z), r * 1.02, "PaintAmber", sides=18)
    for k in range(4):
        turn = Matrix.Rotation(math.pi / 4 + k * math.pi / 2, 3, "X")
        for q, c in ((-.40, .16), (.02, .10)):
            p.box(Vector((x + length * q, y, z)) + turn @ Vector((0, 0, r * 1.9)), (length * c, .012, r * 2.0), "DroneDark", 0, turn, (.55, 1), (-length * c * .2, 0))


def recon():
    p = lib.Part("SM_ReconDrone")
    body = [(4.30, .05, 1.42, .05, .05), (4.10, .27, 1.44, .26, .20), (3.55, .44, 1.46, .46, .32), (2.70, .52, 1.45, .56, .38), (1.60, .52, 1.42, .50, .40),
            (.20, .49, 1.38, .40, .40), (-1.40, .45, 1.36, .40, .38), (-2.80, .40, 1.35, .40, .34), (-3.70, .32, 1.34, .32, .28), (-4.05, .22, 1.34, .22, .20)]
    p.loft([egg(*q) for q in curve(body, .14)][::-1], lambda c, n, i: "DroneSkin")
    for s in (1, -1):
        up = (0, -s * .035, 1)
        sections = []
        for t in lib.spaced(0, 1, .05):
            y, chord = .30 + 7.2 * t, 1.30 - .74 * t ** 1.15
            sections.append(((.95 - .34 * t, s * y, 1.52 + .26 * t), chord, chord * (.17 - .05 * t), up))
        foil(p, sections if s > 0 else sections[::-1], "DroneSkin")
        boot = [(at if i else (at[0], at[1] + s * .55, at[2]), chord) for i, (at, chord, thick, up_) in enumerate(sections)]
        for (a, ca), (b, cb) in zip(boot[2:], boot[3:]):                     # black de-icing boot along the leading edge
            p.cylinder(Vector(a) + Vector((-.020, 0, .012)), Vector(b) + Vector((-.020, 0, .012)), .034 * ca + .012, "Rubber", .034 * cb + .012, 12)
        foil(p, [((.60 - .30 * t, s * (7.5 + .10 * t), 1.78 + .62 * t), .56 - .26 * t, .05, (0, -s, .1)) for t in ((0, .5, 1) if s < 0 else (1, .5, 0))], "DroneDark")
        for a, b in ((1.3, 3.2), (3.35, 5.2), (5.35, 7.1)):                 # hinge gaps and actuator fairings
            t0, t1 = (a - .3) / 7.2, (b - .3) / 7.2
            q = [(.95 - .34 * t - (1.30 - .74 * t ** 1.15) * .74, s * (.30 + 7.2 * t), 1.545 + .26 * t + (1.30 - .74 * t) * .034) for t in (t0, t1)]
            p.cylinder(q[0], q[1], .012, "Rubber", sides=6)
            m = (Vector(q[0]) + Vector(q[1])) / 2
            p.box((m.x + .05, m.y, m.z - .15), (.42, .07, .10), "DroneDark", .02)
        boom = [(.55, .06, 1.52, .06, .06), (.30, .13, 1.52, .13, .13), (-1.0, .13, 1.52, .13, .13), (-3.6, .10, 1.52, .10, .10), (-5.55, .08, 1.54, .08, .08), (-5.75, .03, 1.54, .03, .03)]
        p.loft([[(x, y + s * 1.95, z) for x, y, z in egg(*q, n=18)] for q in curve(boom, .30)][::-1], lambda c, n, i: "DroneSkin")
        tail = [((-4.72 - .10 * t, s * (1.95 - 1.92 * t), 1.58 + 1.28 * t), .86 - .22 * t, .085, (0, s * .55, .83)) for t in lib.spaced(0, 1, .1)]
        foil(p, tail[::-1] if s > 0 else tail, "DroneSkin")
        for y, n in ((2.75, 2), (4.1, 1)):                                   # pylons and weapons
            z = 1.50 + .26 * (y - .3) / 7.2
            p.box((.28, s * y, z - .15), (.72, .07, .24), "DroneDark", .02, taper=(1.15, 1))
            if n == 2:
                p.box((.28, s * y, z - .29), (.60, .34, .06), "DroneDark", .015)
            for e in ((-.14, .14) if n == 2 else (0,)):
                missile(p, .30, s * y + e, z - .42 if n == 2 else z - .36, 1.55, .085)
        p.cylinder((-.60, s * .30, 1.05), (-.75, s * .98, .30), .045, "BareMetal", .035, 12); wheel(p, -.75, s * 1.04, .27, .27, .13)
        p.box((.15, s * 7.62, 1.80), (.12, .05, .05), "LightRed" if s > 0 else "LightGreen", .01)
        p.box((-1.7, s * .455, 1.42), (.62, .03, .22), "Rubber", .005)
        for k in range(5):
            p.box((-1.94 + k * .12, s * .47, 1.42), (.02, .03, .22), "DroneDark", 0, Matrix.Rotation(s * .4, 3, "Z"))
    p.cylinder((2.95, 0, 1.15), (3.05, 0, .27), .04, "BareMetal", sides=12); wheel(p, 3.05, 0, .24, .24, .11)
    p.cylinder((3.52, 0, 1.20), (3.52, 0, 1.02), .21, "DroneDark", sides=28)   # stabilised sensor ball
    p.lathe((3.52, 0, .86), [(.012, .22)] + [(.22 * math.sin(t), .22 * math.cos(t)) for t in (math.pi * j / 16 for j in range(1, 16))] + [(.012, -.22)], "DroneDark", 32)
    for y, z, r in ((-.075, .90, .075), (.085, .92, .055), (.03, .79, .04)):
        p.cylinder((3.66, y, z), (3.745, y, z), r, "Glass", sides=20); p.cylinder((3.66, y, z), (3.735, y, z), r * 1.22, "BareMetal", sides=20)
    p.box((-1.9, 0, 1.80), (1.30, .46, .30), "DroneSkin", .10, taper=(.72, .62), shift=(-.10, 0)); p.box((-1.27, 0, 1.80), (.06, .30, .17), "Rubber", .02)
    for x, z, h in ((1.1, 1.90, .30), (.2, 1.78, .22), (-.6, 1.76, .34)):
        p.box((x, 0, z + h / 2 - .03), (.20, .018, h), "DroneDark", .004, taper=(.55, 1), shift=(-.05, 0))
    p.cylinder((4.28, 0, 1.42), (4.75, 0, 1.42), .014, "BareMetal", .006, 8)
    p.cylinder((-4.0, 0, 1.34), (-4.16, 0, 1.34), .16, "DroneDark", sides=24)
    p.box((-5.35, 0, 2.90), (.42, .10, .10), "DroneDark", .03); p.box((-5.58, 0, 2.90), (.06, .07, .07), "LightRed", .01)
    return p


def propeller():
    """Three swept blades about the x axis, origin on the shaft."""
    p, R = lib.Part("SM_ReconDrone_Propeller"), 1.18
    for k in range(3):
        rings = []
        for t in lib.spaced(0, 1, .08):
            r, pitch, chord = .10 + (R - .10) * t, math.radians(62 - 40 * t), .10 + .16 * math.sin(math.pi * min(1, t * .9 + .12))
            a = math.tau * k / 3 - .12 * t * t
            radial, tangent = Vector((0, math.cos(a), math.sin(a))), Vector((0, -math.sin(a), math.cos(a)))
            along, across = tangent * math.cos(pitch) + Vector((math.sin(pitch), 0, 0)), Vector((math.cos(pitch), 0, 0)) - tangent * math.sin(pitch)
            rings.append([radial * r + along * (u * chord) + across * (v * .03 * (1.2 - t)) for u, v in ((.5, 0), (.2, .5), (-.2, .4), (-.5, 0), (-.2, -.2), (.2, -.3))])
        p.loft(rings, lambda c, n, i: "PaintAmber" if math.hypot(c.y, c.z) > R * .91 else "Rubber")
    p.cylinder((.10, 0, 0), (-.08, 0, 0), .155, "DroneDark", sides=28); p.cylinder((-.08, 0, 0), (-.34, 0, 0), .155, "DroneDark", .02, 28)
    return p


def strike():
    p = lib.Part("SM_StrikeDrone")
    def hull(z, k, dx=0):
        return [(1.02 * k + dx, .20 * k, z), (.62 * k + dx, .43 * k, z), (-.60 * k + dx, .46 * k, z), (-.98 * k + dx, .26 * k, z), (-.98 * k + dx, -.26 * k, z), (-.60 * k + dx, -.46 * k, z), (.62 * k + dx, -.43 * k, z), (1.02 * k + dx, -.20 * k, z)]
    p.loft([hull(.56, .62, .05), hull(.68, .96), hull(.86, 1.0), hull(1.02, .80, -.05), hull(1.09, .50, -.10)], lambda c, n, i: "DroneOlive")
    p.box((-.10, 0, 1.11), (.70, .36, .06), "DroneDark", .02); p.box((-.72, 0, 1.04), (.26, .30, .12), "DroneDark", .03)
    for k in range(6):
        p.box((-.34 + k * .085, 0, 1.15), (.022, .30, .03), "BareMetal", 0)
    p.box((.86, 0, .80), (.22, .30, .16), "Glass", .05, Matrix.Rotation(.35, 3, "Y")); p.box((.985, 0, .885), (.03, .16, .022), "LightRed", .004)
    for s in (1, -1):
        for q, x in ((1, .62), (1, .05), (1, -.52)):                          # bolted side armour
            p.box((x, s * .475, .80), (.50, .05, .22), "DroneDark" if x < .5 else "DroneOlive", .02, Matrix.Rotation(s * .02, 3, "Z"))
            for e in (-.19, .19):
                p.cylinder((x + e, s * .495, .86), (x + e, s * .515, .86), .014, "BareMetal", sides=8)
        p.cylinder((-.55, s * .36, .60), (-.60, s * .52, .06), .026, "DroneDark", sides=12); p.cylinder((.48, s * .36, .60), (.53, s * .52, .06), .026, "DroneDark", sides=12)
        p.cylinder((-.90, s * .53, .032), (.80, s * .53, .032), .032, "DroneDark", sides=14); p.cylinder((.80, s * .53, .032), (.97, s * .53, .122), .032, "DroneDark", sides=14)
        p.box((-.02, s * .335, .50), (.62, .20, .20), "DroneDark", .03)       # four-tube missile pod
        for a in (-.048, .048):
            for b in (-.048, .048):
                p.cylinder((.27, s * .335 + a, .50 + b), (.305, s * .335 + a, .50 + b), .040, "BareMetal", sides=14); p.cylinder((.28, s * .335 + a, .50 + b), (.309, s * .335 + a, .50 + b), .031, "Rubber", sides=14)
    p.cylinder((.34, 0, .60), (.34, 0, .46), .13, "DroneDark", sides=24)      # chin gun on a ring mount
    p.box((.34, 0, .39), (.34, .20, .17), "DroneOlive", .04); p.cylinder((.48, 0, .39), (.98, 0, .38), .026, "BareMetal", .020, 14); p.cylinder((.90, 0, .38), (1.02, 0, .38), .036, "DroneDark", sides=14)
    p.box((.22, .15, .40), (.18, .12, .15), "DroneDark", .02); p.cylinder((.50, -.075, .43), (.52, -.075, .43), .032, "Glass", sides=14)
    for x, y, z in STRIKE_ROTORS:
        a = Vector((x * .42, y * .30, .84)); b = Vector((x, y, z)); u = (b - a).normalized(); e = b - u * (STRIKE_RADIUS + .02)
        m = (a + e) / 2; yaw = Matrix.Rotation(math.atan2(u.y, u.x), 3, "Z")
        p.box(m, ((e - a).length + .10, .17, .12), "DroneOlive", .03, yaw); p.box(m + Vector((0, 0, .07)), ((e - a).length * .8, .07, .05), "DroneDark", .015, yaw)
        R = STRIKE_RADIUS
        p.lathe((x, y, z), [(R + .012, .10), (R + .05, .135), (R + .095, .10), (R + .10, -.02), (R + .06, -.13), (R + .02, -.14), (R + .012, -.10)], "DroneOlive", 56, True)
        p.lathe((x, y, z), [(R + .103, .055), (R + .108, .05), (R + .108, .025), (R + .102, .02)], "PaintAmber", 56)
        for k in range(3):
            turn = Matrix.Rotation(math.tau * k / 3 + .5, 3, "Z")
            p.box(Vector((x, y, z - .085)) + turn @ Vector((R / 2, 0, 0)), (R, .035, .05), "DroneDark", .01, turn)
        p.cylinder((x, y, z - .12), (x, y, z + .0), .085, "DroneDark", sides=24)
        p.box(Vector((x, y, z - .02)) + Vector((x, y, 0)).normalized() * (R + .11), (.05, .05, .03), "LightRed" if x < 0 else "LightCool", .006)
    for x, y, l, w in ((.42, 0, .34, .52), (.02, .285, .36, .13), (.02, -.285, .36, .13), (-.42, .27, .40, .15), (-.42, -.27, .40, .15)):   # bolted top armour
        p.box((x, y, 1.085 - .12 * (x > .3) - .03 * (abs(y) > .2)), (l, w, .045), "DroneOlive", .012, Matrix.Rotation(.33 if x > .3 else 0, 3, "Y"))
        for e in (-1, 1):
            for f in (-1, 1):
                p.cylinder((x + e * (l / 2 - .03), y + f * (w / 2 - .03), 1.09 - .12 * (x > .3) - .03 * (abs(y) > .2) - e * .045 * (x > .3)), (x + e * (l / 2 - .03), y + f * (w / 2 - .03), 1.118 - .12 * (x > .3) - .03 * (abs(y) > .2) - e * .045 * (x > .3)), .010, "BareMetal", sides=6)
    for s in (1, -1):
        for k in range(5):                                                    # cooling louvres
            p.box((-.80 + k * .055, s * .375, .93), (.020, .10, .13), "Rubber", 0, Matrix.Rotation(s * .5, 3, "Z"))
        p.box((.80, s * .30, .74), (.22, .07, .16), "DroneDark", .02, Matrix.Rotation(-s * .52, 3, "Z"))
        p.cylinder((.93, s * .245, .755), (.955, s * .235, .755), .040, "Glass", sides=18); p.cylinder((.92, s * .25, .755), (.948, s * .238, .755), .050, "BareMetal", sides=18)
        for x in (.36, -.36):                                                 # power cables into the rotor arms
            q = [Vector((x, s * .40, .93)), Vector((x * 1.25, s * .52, .99)), Vector((x * 1.6, s * .62, .945))]
            p.cylinder(q[0], q[1], .016, "Rubber", sides=8); p.cylinder(q[1], q[2], .016, "Rubber", sides=8)
    for y in (-.13, .13):
        p.cylinder((-.80, y, 1.05), (-.92, y, 1.48), .010, "Rubber", .005, 8)
    return p


def rotor():
    p, R = lib.Part("SM_StrikeDrone_Rotor"), STRIKE_RADIUS * .975
    for k in range(5):
        rings = []
        for t in lib.spaced(0, 1, .1):
            r, pitch, chord = .06 + (R - .06) * t, math.radians(36 - 22 * t), .10 + .035 * math.sin(math.pi * t)
            a = math.tau * k / 5 + .22 * t * t
            radial, tangent = Vector((math.cos(a), math.sin(a), 0)), Vector((-math.sin(a), math.cos(a), 0))
            along, across = tangent * math.cos(pitch) + Vector((0, 0, math.sin(pitch))), Vector((0, 0, math.cos(pitch))) - tangent * math.sin(pitch)
            rings.append([radial * r + along * (u * chord) + across * (v * .012) for u, v in ((.5, 0), (.2, .5), (-.2, .4), (-.5, 0), (-.2, -.3), (.2, -.4))])
        p.loft(rings, lambda c, n, i: "Rubber")
    p.cylinder((0, 0, 0), (0, 0, .055), .082, "BareMetal", sides=24); p.cylinder((0, 0, .055), (0, 0, .085), .082, "DroneDark", .03, 24)
    return p


def weather(ob, reach, soot_x=None):
    """Crevice grime from rays, plus soot behind the engine."""
    from mathutils import noise
    from mathutils.bvhtree import BVHTree
    me = ob.data
    tree = BVHTree.FromPolygons([v.co for v in me.vertices], [f.vertices for f in me.polygons])
    fan = [Vector((math.sin(t) * math.cos(a), math.sin(t) * math.sin(a), math.cos(t))) for t, a in ((.35, .3), (.75, 1.4), (.75, 3.5), (.75, 5.6), (1.15, .4), (1.15, 2.5), (1.15, 4.6))]
    out = [1.0] * (4 * len(me.vertices))
    for i, v in enumerate(me.vertices):
        q = v.normal.to_track_quat("Z", "Y"); hit = 0.0
        for f in fan:
            d = tree.ray_cast(v.co + v.normal * reach * .01, q @ f, reach)[3]
            hit += 0 if d is None else 1 - d / reach * .7
        c = v.co
        d = .70 * hit / len(fan) + .22 * max(0, noise.noise(Vector((c.x * 1.1, c.y * 5, c.z * 5))))
        if soot_x is not None:
            d += .5 * min(1, max(0, (soot_x - c.x) / 1.6)) * (abs(c.y) < .6)
        d = min(.8, d)
        out[4 * i:4 * i + 3] = 1 - d * .86, 1 - d * .92, 1 - d * .98
    me.color_attributes["Grime"].data.foreach_set("color", out)


ASSETS = ("SM_ReconDrone", "SM_ReconDrone_Propeller", "SM_StrikeDrone", "SM_StrikeDrone_Rotor")
# preview only: x, y, z, heading in degrees
RECON_AT = [(34, -18.5, 0, 82), (30, 18.8, 0, -98), (58, -52, 20, 6)]
STRIKE_AT = [(-34, 9.6, 0, -20), (-39, 11.8, 0, 15), (-34.5, 14.4, 0, -5), (26, -40, 7, 12), (33, -46, 10, 8), (20, -47, 9, 16)]


def steps():
    import bpy
    made = {}
    for make, args in ((recon, (.6, -1.6)), (propeller, None), (strike, (.22, None)), (rotor, None)):
        ob = make().build("Drones", smooth_deg=22 if make is strike else 36)
        if args:
            weather(ob, *args)
        ob.location = (0, 0, 420)
        made[ob.name] = ob
        yield
    group = bpy.data.collections.get("PreviewDrones") or bpy.data.collections.new("PreviewDrones")
    if group.name not in bpy.context.scene.collection.children:
        bpy.context.scene.collection.children.link(group)
    for o in list(group.objects):
        bpy.data.objects.remove(o)
    def put(name, at, turn, parent=None):
        o = bpy.data.objects.new("PreviewDrone", made[name].data)
        o.location, o.rotation_euler, o.parent = at, turn, parent
        group.objects.link(o)
        return o
    for x, y, z, a in RECON_AT:
        body = put("SM_ReconDrone", (x, y, z), (0, 0, math.radians(a)))
        put("SM_ReconDrone_Propeller", RECON_PROPELLER, (.4, 0, 0), body)
    for i, (x, y, z, a) in enumerate(STRIKE_AT):
        body = put("SM_StrikeDrone", (x, y, z), (0, .10 if z else 0, math.radians(a)))
        for k, at in enumerate(STRIKE_ROTORS):
            put("SM_StrikeDrone_Rotor", at, (0, 0, i + k * .7), body)
    yield
