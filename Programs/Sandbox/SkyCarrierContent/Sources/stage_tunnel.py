"""Lit flight tunnel of the sky carrier demo: straight modules the scene strings along tunnel_path.py.

Every module starts at the origin and runs along +X. Neighbours meet at an angle of a few degrees, so a wide collar covers
each joint and everything that runs through is a little longer than the module.
"""
import math, random
import bmesh, bpy
from mathutils import Matrix, Vector, noise

import carrier_lib as lib
import tunnel_path as path

SIDES, CLEAR = 12, 17.0                                 # flat sides, clear radius in metres
LENGTH = path.SPEED * path.BEAT / path.STATIONS_PER_BEAT
BAY = LENGTH / 2                                        # a module holds two bays of plates with a rib between them
STEP = math.tau / SIDES
FLOOR = -13.6                                           # height of the deck
COLLAR = 2.7                                            # width of the collar over a joint
RIB = .9                                                # width of the rib between the bays
LAMPS = {"Amber": "LampAmber", "White": "LampWhite", "Red": "LampRed"}
FAN_AT = 27.0                                           # lift fans stand this far to both sides


def frame(a):
    """Axes at the angle a from the top: along the tunnel, round it, outwards."""
    out = Vector((0, math.sin(a), math.cos(a))); along = Vector((1, 0, 0))
    return Matrix((along, out.cross(along), out)).transposed()


def slab(p, a, x, r, size, mat, bevel=.05, off=0.0):
    """Box on the wall: a angle, x and r of its middle, size along, round and through the wall, off metres to the side."""
    m = frame(a); p.box(m @ Vector((x, off, r)), size, mat, bevel, m)


def ring(p, profile, mat, sides=48, across=None, turns=12):
    """Revolves (x, r) points about the tunnel. Listed so that the wall faces the way x grows when r shrinks."""
    rows = [[p.bm.verts.new((x, r * math.sin(a), r * math.cos(a))) for a in (math.tau * (i + .5) / sides for i in range(sides))] for x, r in profile]
    slot = p.slot(mat)
    for k, (a, b) in enumerate(zip(rows, rows[1:])):
        for i in range(sides):
            j = (i + 1) % sides; f = p.bm.faces.new((a[i], a[j], b[j], b[i])); f.material_index = slot
            if across:
                u0, u1 = i * turns / sides, (i + 1) * turns / sides
                p.unwrapped[f] = {a[i]: (u0, 1 - across[k]), a[j]: (u1, 1 - across[k]), b[j]: (u1, 1 - across[k + 1]), b[i]: (u0, 1 - across[k + 1])}


def pipe(p, a, r, off, size, mat="TunnelPipe"):
    m = frame(a); y = lambda x: m @ Vector((x, off, r))
    p.cylinder(y(-.5), y(LENGTH + .5), size, mat, sides=12, caps=False)
    for x in (2.6, BAY / 2 + .4, BAY - 2.4, BAY + 2.6, BAY * 1.5 + .4, LENGTH - 2.4):
        slab(p, a, x, r + size * .3, (.22, size * 3.2, size * 2.7), "TunnelRib", .03, off)


def deck(p):
    """Deck, catwalks with railings on both sides, and the service trench."""
    wide = 2 * math.sqrt(CLEAR ** 2 - FLOOR ** 2) + 1.6
    p.box((LENGTH / 2, 0, FLOOR - .5), (LENGTH + .8, wide, 1.0), "TunnelDeck", .04)
    for y in (-3.1, 3.1):
        p.box((LENGTH / 2, y, FLOOR + .06), (LENGTH + .8, .5, .22), "TunnelAmber", .05)
    for k in range(6):
        p.box((LENGTH * (k + .5) / 6, 0, FLOOR + .05), (LENGTH / 6 - .3, 4.6, .16), "TunnelRib", .05)
        for j in range(9):
            p.box((LENGTH * (k + .5) / 6 - 1.5 + j * .375, 0, FLOOR + .16), (.10, 4.0, .10), "TunnelPipe", .02)
    for s in (-1, 1):
        y, z = s * 12.1, -9.2
        p.box((LENGTH / 2, y, z), (LENGTH + .6, 1.9, .16), "TunnelDeck", .03)
        p.box((LENGTH / 2, y - s * .95, z - .06), (LENGTH + .6, .14, .42), "TunnelRib", .03)
        for x in lib.spaced(.7, LENGTH - .7, 1.45):
            p.box((x, y - s * .95, z + .62), (.07, .07, 1.2), "TunnelAmber", .012)
        for up, thick in ((1.2, .045), (.65, .03), (.22, .03)):
            p.cylinder((-.4, y - s * .95, z + up), (LENGTH + .4, y - s * .95, z + up), thick, "TunnelAmber", sides=8, caps=False)
        for x in (2.2, BAY - 2.4, BAY + 2.2, LENGTH - 2.4):
            m = Matrix.Rotation(s * .85, 3, "X"); p.box((x, y + s * .55, z - 1.15), (.24, .24, 2.9), "TunnelRib", .04, m)


def louvres(p, a, x, off, rng):
    slab(p, a, x, CLEAR + .02, (2.6, 3.2, .34), "TunnelRib", .05, off)
    for k in range(9):
        m = frame(a) @ Matrix.Rotation(.6, 3, "Y"); p.box(frame(a) @ Vector((x - 1.08 + k * .27, off, CLEAR - .18)), (.05, 2.8, .26), "TunnelPipe", .012, m)


def boxes(p, a, x, off, rng):
    for _ in range(7):
        w, d, h = rng.uniform(.5, 1.5), rng.uniform(.5, 1.6), rng.uniform(.22, .75)
        slab(p, a, x + rng.uniform(-1.1, 1.1), CLEAR - h / 2 + .1, (w, d, h), rng.choice(("TunnelRib", "TunnelRib", "TunnelPanel", "TunnelPipe")), .06, off + rng.uniform(-1.3, 1.3))
    slab(p, a, x, CLEAR - .42, (.5, .34, .5), "TunnelAmber", .04, off + 1.7)


def outside(p, sides, rng):
    for i in sides:
        a = i * STEP; at = -.3
        for part in [w / 2 for _ in range(2) for w in ((.36, .64), (.55, .45), (.48, .52))[rng.randrange(3)]]:
            long = (LENGTH + .6) * part
            slab(p, a, at + long / 2, CLEAR + 1.55, (long - .12, 9.35, rng.choice((.72, .86, 1.0))), rng.choice(("HullLight", "HullLight", "HullDark")), .10); at += long
        if rng.random() < .55:
            slab(p, a, LENGTH * rng.uniform(.35, .65), CLEAR + 2.2, (rng.uniform(2, 4), rng.uniform(1.6, 3.4), .7), "HullDark", .12, rng.uniform(-2, 2))
    for i in (1.5, 4.5, 7.5, 10.5):                     # keels along the four quarters
        slab(p, i * STEP, LENGTH / 2, CLEAR + 2.5, (LENGTH + .8, 1.7, 1.5), "HullDark", .16)


def rib(p, mat="TunnelRib"):
    """Slim ring between the two bays of a module."""
    h, inner = RIB / 2, CLEAR - .45
    ring(p, [(BAY + h, CLEAR + 1.2), (BAY + h, inner + .15), (BAY + h - .15, inner), (BAY - h + .15, inner), (BAY - h, inner + .15), (BAY - h, CLEAR + 1.2)], mat)


def wall(name, seed):
    """Closed module: plated walls, service runs, deck and armour."""
    p, rng = lib.Part(name), random.Random(seed)
    for i in range(SIDES):
        a = i * STEP
        slab(p, a, LENGTH / 2, CLEAR + .72, (LENGTH + .5, 9.5, .9), "TunnelWall", 0)
        if i in (5, 6, 7):                              # under the deck
            continue
        plates = []
        for start, end in ((COLLAR / 2 + .05, BAY - RIB / 2 - .05), (BAY + RIB / 2 + .05, LENGTH - COLLAR / 2 - .05)):
            free = end - start
            for part in ((.5, .5), (.34, .66), (.66, .34))[rng.randrange(3)]:
                plates.append((start + free * part / 2, free * part)); start += free * part
        for middle, long in plates:
            kind = rng.random()
            if kind < .16 and long > 3:
                louvres(p, a, middle, rng.uniform(-1.6, 1.6), rng)
            elif kind < .32:
                boxes(p, a, middle, rng.uniform(-1.4, 1.4), rng)
            else:
                split = rng.choice((0, 0, 1.4, -1.4)); mat = rng.choice(("TunnelPanel", "TunnelPanel", "TunnelWall"))
                for lo, hi in ((-4.15, split), (split, 4.15)) if split else ((-4.15, 4.15),):
                    slab(p, a, middle, CLEAR + .10, (long - .16, hi - lo - .16, rng.uniform(.38, .56)), mat, .07, (lo + hi) / 2)
                if rng.random() < .3:
                    slab(p, a, middle, CLEAR - .14, (long * .5, 1.5, .18), "TunnelRib", .05, rng.uniform(-2, 2))
    rib(p)
    for i, runs in ((2.5, ((-.7, .24), (0, .16), (.55, .20), (1.0, .10))), (9.5, ((-.6, .30), (.2, .18), (.75, .12))), (.5, ((-.4, .14), (0, .14), (.4, .14)))):
        for off, size in runs:
            pipe(p, i * STEP, CLEAR - .15, off, size)
    deck(p); outside(p, range(SIDES), rng)
    return p


def lattice(name):
    """Open module: deck, longerons and braces. The sun falls through and flickers."""
    p, rng = lib.Part(name), random.Random(9)
    for i in (5, 6, 7):
        slab(p, i * STEP, LENGTH / 2, CLEAR + .72, (LENGTH + .5, 9.5, .9), "HullDark", 0)
    for i in range(SIDES):
        a = (i + .5) * STEP
        slab(p, a, LENGTH / 2, CLEAR + 1.1, (LENGTH + .8, 1.1, 1.1), "HullDark", .12)
        if i in (4, 5, 6, 7):
            continue
        b = i * STEP; m = frame(b); half = 4.5; lean = math.atan2(2 * half, BAY - COLLAR); long = math.hypot(2 * half, BAY - COLLAR)
        for k, middle in enumerate((BAY / 2, BAY * 1.5)):
            p.box(m @ Vector((middle, 0, CLEAR + 1.1)), (long, .46, .46), "HullLight", .07, m @ Matrix.Rotation(lean if (i + k) % 2 else -lean, 3, "Z"))
            if i in (2, 9, 0):
                slab(p, b, middle, CLEAR + .9, (BAY - COLLAR - .3, 3.6, .5), "HullLight", .08, rng.uniform(-1.5, 1.5))
    rib(p, "HullDark")
    for off, size in ((-.6, .24), (0, .16), (.5, .12)):
        pipe(p, 2.5 * STEP, CLEAR + .1, off, size)
    deck(p)
    return p


def collar(name, lamp=None):
    """Ring over a joint. With a lamp it carries light bars on every side above the deck."""
    p = lib.Part(name); h = COLLAR / 2; inner = CLEAR - .95
    ring(p, [(h, CLEAR + .4), (h, inner + .35), (h - .30, inner)], "TunnelRib")
    ring(p, [(h - .30, inner), (-h + .30, inner)], "TunnelRim", across=[0, 1], turns=14)
    ring(p, [(-h + .30, inner), (-h, inner + .35), (-h, CLEAR + .4)], "TunnelRib")
    ring(p, [(-h - .25, CLEAR + 1.0), (-h - .25, CLEAR + 2.5), (-h + .15, CLEAR + 2.95), (h - .15, CLEAR + 2.95), (h + .25, CLEAR + 2.5), (h + .25, CLEAR + 1.0)], "HullDark")
    for k in range(48):
        a = math.tau * k / 48; m = frame(a)
        for x in (h, -h):
            p.cylinder(m @ Vector((x - .03, 0, CLEAR - .28)), m @ Vector((x + .10 * (1 if x > 0 else -1), 0, CLEAR - .28)), .10, "TunnelPipe", sides=6)
    for i in range(SIDES):
        a = i * STEP
        slab(p, a, 0, CLEAR + 3.0, (COLLAR * .62, 3.0, .5), "HullLight", .10)
        if i in (5, 6, 7):
            continue
        if lamp:
            slab(p, a, 0, inner - .10, (.95, 6.7, .34), "TunnelRib", .06)
            slab(p, a, 0, inner - .25, (.40, 6.1, .12), lamp, .02)
            for off in (-3.2, 3.2):
                slab(p, a, 0, inner - .24, (1.05, .34, .36), "TunnelAmber", .05, off)
        elif i % 2:
            slab(p, a, 0, inner - .10, (1.3, 2.2, .40), "TunnelRib", .08)
    if lamp:                                            # foot lights along the deck edge
        for s in (-1, 1):
            p.box((0, s * 9.4, FLOOR + .14), (1.7, .5, .28), "TunnelRib", .05); p.box((0, s * 9.4, FLOOR + .30), (1.4, .22, .06), lamp, .01)
    return p


def mouth(name):
    """Flared gate at both ends of a tube, facing -X."""
    p = lib.Part(name); steps = ((0, CLEAR - .5), (-1.2, CLEAR - .3), (-4.6, CLEAR + 3.4), (-5.4, CLEAR + 4.2), (-5.0, CLEAR + 5.6), (-1.5, CLEAR + 5.2), (.8, CLEAR + 3.2))
    ring(p, steps[:2], "TunnelRib"); ring(p, steps[1:3], "DuctRim", across=[0, 1], turns=14); ring(p, steps[2:], "HullDark")
    for i in range(SIDES):
        a = (i + .5) * STEP; m = frame(a)
        p.box(m @ Vector((-2.6, 0, CLEAR + 5.6)), (6.4, 4.6, 1.2), "HullLight", .18, m @ Matrix.Rotation(-.12, 3, "Y"), taper=(.86, .8))
        p.box(m @ Vector((-5.7, 0, CLEAR + 4.7)), (.8, 3.0, .9), "HullAccent", .10, m)
        p.box(m @ Vector((-6.15, 0, CLEAR + 4.7)), (.12, 2.2, .26), "LightRed" if i % 2 else "LightCool", .02, m)
        for off in (-1.7, 1.7):
            p.cylinder(m @ Vector((-4.2, off, CLEAR + 3.6)), m @ Vector((.9, off, CLEAR + 1.5)), .16, "Chrome", sides=10)
    return p


def lift(name):
    """Pair of lift fan ducts that holds the tube up. The fans themselves are parts of the scene."""
    p = lib.Part(name)
    for s in (-1, 1):
        at = (0, s * FAN_AT, 0)
        p.lathe(at, [(7.15, -2.0), (7.05, .9), (7.5, 1.55)], "DuctRim", 72, across=[1, .35, 0], turns=8)
        p.lathe(at, [(7.5, 1.55), (8.4, 1.45), (8.9, .8), (8.9, -1.5), (8.2, -2.2), (7.15, -2.0)], "HullDark", 72)
        for k in range(12):
            a = math.tau * (k + .5) / 12; m = Matrix.Rotation(a, 3, "Z")
            p.box(Vector(at) + m @ Vector((8.95, 0, -.35)), (.5, 3.4, 1.9), "HullLight" if k % 3 else "HullAccent", .10, m)
        for k in range(6):                              # stator blades under the lower fan
            m = Matrix.Rotation(math.tau * k / 6, 3, "Z"); p.box(Vector(at) + m @ Vector((4.1, 0, -1.75)), (6.2, .16, .55), "Mech", .03, m @ Matrix.Rotation(.3, 3, "X"))
        p.cylinder((0, s * FAN_AT, -2.1), (0, s * FAN_AT, -1.2), 1.7, "Mech", r1=1.9, sides=32)
        for x in (-3.2, 3.2):
            p.box((x, s * 19.4, .1), (1.5, 6.6, 2.2), "HullDark", .2); p.box((x, s * 19.6, 1.35), (.9, 5.8, .5), "HullLight", .1)
    return p


def make():
    parts = {"SM_Tunnel_WallA": wall("SM_Tunnel_WallA", 3), "SM_Tunnel_WallB": wall("SM_Tunnel_WallB", 14), "SM_Tunnel_Open": lattice("SM_Tunnel_Open"),
             "SM_Tunnel_Collar": collar("SM_Tunnel_Collar"), "SM_Tunnel_Mouth": mouth("SM_Tunnel_Mouth"), "SM_Tunnel_Lift": lift("SM_Tunnel_Lift")}
    parts |= {f"SM_Tunnel_Lamp{look}": collar(f"SM_Tunnel_Lamp{look}", slot) for look, slot in LAMPS.items()}
    return parts


def weather(ob):
    """Dirt: more on the deck, beside the collars and in patches."""
    colours = ob.data.color_attributes["Grime"]; verts = ob.data.vertices
    for loop in ob.data.loops:
        p = verts[loop.vertex_index].co; patch = noise.fractal(p * .33, 1.0, 2.0, 4) * .5 + .5
        near = math.exp(-min(p.x % LENGTH, LENGTH - p.x % LENGTH) / 1.4); low = max(0.0, min(1.0, (-p.z - 6) / 10))
        g = 1 - .55 * patch * (.45 + .55 * max(near, low)); c = colours.data[loop.index]; c.color = (g, g * .985, g * .96, c.color[3])


def steps():
    for part in make().values():
        weather(part.build("Tunnel")); yield
