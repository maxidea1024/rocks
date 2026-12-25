"""Working detail of the sky carrier: catwalks, tunnel frames, duct services, deck gear; then mesh refinement and grime.

Grime is computed from the finished shape, not painted by hand: rays find the crevices, soot follows the exhaust,
rubber lies on the runways. It is stored as a vertex colour that multiplies the base colour.
"""
import math, random
import numpy as np
import carrier_lib as lib
import stage_airframe as ship
from mathutils import Matrix, Vector


def catwalks():
    """Walkways hung under the deck edge along both prongs and the inner wings."""
    p, rng = lib.Part("SM_SkyCarrier_Catwalks"), random.Random(5)
    for s in (1, -1):
        for (y0, x0, *_), (y1, x1, *_) in zip(ship.PLAN[3:6], ship.PLAN[4:7]):
            a, b = Vector((x0, s * y0, -1.9)), Vector((x1, s * y1, -1.9))
            u = (b - a).normalized(); out = Vector((-u.y, u.x, 0)); out = out if out.y * s > 0 else -out
            turn, length = Matrix.Rotation(math.atan2(u.y, u.x), 3, "Z"), (b - a).length
            n = round(length / 2.0)
            for i in range(n):
                m = a + u * (length * (i + .5) / n) + out * 2.0
                p.box(m, (length / n - .04, 1.5, .08), "Mech", .02, turn)
                p.box(m + out * .72 - Vector((0, 0, .1)), (length / n, .10, .24), "HullDark", .02, turn)
                p.box(m - out * .5 - Vector((0, 0, .55)), (.14, 2.0, .16), "HullDark", .03, turn @ Matrix.Rotation(-s * .55 * (1 if out.dot(turn @ Vector((0, 1, 0))) * s > 0 else -1), 3, "X"))
                q = m + out * .72
                p.cylinder(q, q + Vector((0, 0, 1.1)), .03, "PaintWhite", sides=6, caps=False)
                for h in (.4, .75, 1.1):
                    p.cylinder(q - u * (length / n / 2) + Vector((0, 0, h)), q + u * (length / n / 2) + Vector((0, 0, h)), .022, "PaintWhite", sides=6, caps=False)
                k = i % 9
                if k in (2, 3):                              # life raft canisters
                    c = m - out * .25 + Vector((0, 0, .45))
                    p.cylinder(c - u * .62, c + u * .62, .33, "PaintWhite", sides=20)
                    for e in (-.3, .3):
                        p.cylinder(c + u * (e - .04), c + u * (e + .04), .345, "Rubber", sides=20)
                elif k == 5:                                 # fire station: cabinet, reel, valve
                    p.box(m - out * .5 + Vector((0, 0, .75)), (.8, .35, 1.1), "PaintRed", .04, turn)
                    c = m - out * .35 + u * .75 + Vector((0, 0, .75))
                    p.cylinder(c - out * .12, c + out * .12, .34, "PaintRed", sides=20); p.cylinder(c - out * .14, c + out * .14, .22, "Rubber", sides=16)
                elif k == 7:
                    p.box(m - out * .5 + Vector((0, 0, .5)), (1.2, .4, .8), rng.choice(("HullDark", "HullLight")), .05, turn)
                    p.box(m - out * .28 + Vector((0, 0, .72)), (.2, .06, .1), "LightWarm", .01, turn)
    return p


def tunnel():
    """Frames, conduits and lamps on the facing walls between the two prongs."""
    p = lib.Part("SM_SkyCarrier_Tunnel")
    for s in (1, -1):
        wall = lambda x: s * (5.5 + 2.0 * min(1, max(0, (x - 60) / 46)))
        yaw = Matrix.Rotation(s * math.atan2(2.0, 46), 3, "Z")
        for i, x in enumerate(lib.spaced(63, 103, 2.5)):
            low = ship.under(x, 7.5) + .5
            y, h = wall(x) - s * .18, -1.0 - low
            if h < 1.5:
                continue
            p.box((x, y, (low - 1.0) / 2), (.45, .5, h), "HullDark", .08, yaw)
            for z in (-1.4, (low - 1) / 2, low + .4):
                p.box((x, y - s * .1, z), (.8, .5, .6), "HullLight", .08, yaw)
            if i < 16:
                x2 = x + 1.25
                p.box((x2, wall(x2) - s * .06, -3.2), (1.7, .16, 1.5), "HullLight", .05, yaw)
                p.box((x2, wall(x2) - s * .16, -2.2), (1.2, .1, .12), "LightWarm" if i % 3 else "LightCool", .02, yaw)
                if low < -7:
                    for k in range(5):
                        p.box((x2, wall(x2) - s * .14, -5.4 - k * .22), (1.5, .22, .07), "Mech", 0, yaw)
        for z, r in ((-4.4, .16), (-4.75, .09), (-6.9, .22), (-7.35, .12)):
            for a, b in zip(lib.spaced(63, 98, 2.5), lib.spaced(63, 98, 2.5)[1:]):
                if ship.under(b, 7.5) < z - .8:
                    p.cylinder((a, wall(a) - s * .42, z), (b, wall(b) - s * .42, z), r, "BareMetal" if r < .15 else "HullDark", sides=12, caps=False)
    return p


def duct_services():
    """What keeps the fans running: guard grilles, ring mains, actuators, ladders, warning plates."""
    p = lib.Part("SM_SkyCarrier_DuctServices")
    for (x, y), (z0, z1, size) in ship.duct.levels.items():
        r = min(ship.FANS, key=lambda f: math.dist((f[0], f[1]), (x, abs(y))))[2]
        k, top = r / 7.2, ship.upper(abs(y))
        low = min(ship.under(x + a * r, abs(y) + b * r) for a in (-1, 0, 1) for b in (-1, 0, 1) if a * b == 0)
        at = (x, y, 0)
        for q in (.46, .64, .82):                            # guard grille rings and bars over the intake
            p.lathe(at, [(r * q - .05, top + .02), (r * q - .05, top + .16), (r * q + .05, top + .16), (r * q + .05, top + .02)], "HullDark", 72, True)
        for i in range(24):
            a = math.tau * (i + .5) / 24; c, sn = math.cos(a), math.sin(a)
            p.cylinder((x + c * r * .28, y + sn * r * .28, top - .02), (x + c * (r + .45 * k), y + sn * (r + .45 * k), top + .42 * k), .045 * max(k, .6), "BareMetal", sides=6)
        for z, rr in ((low - .15 * k, .16 * k), (low + .28 * k, .10 * k)):   # ring mains round the shroud
            ring = [(r + 2.55 * k + rr * math.cos(t), z + rr * math.sin(t)) for t in (math.tau * -j / 8 for j in range(8))]
            p.lathe(at, ring, "BareMetal" if rr < .12 * k else "HullDark", 96, True)
        for i in range(8):                                   # louvre actuators
            a = math.tau * (i + .25) / 8; turn = Matrix.Rotation(a, 3, "Z"); c = turn @ Vector((r + 2.62 * k, 0, 0)); v = Vector((x + c.x, y + c.y, 0))
            p.cylinder(v + Vector((0, 0, low - .2 * k)), v + Vector((0, 0, low - 1.3 * k)), .20 * k, "HullDark", sides=16)
            p.cylinder(v + Vector((0, 0, low - 1.3 * k)), v + Vector((0, 0, low - 2.4 * k)), .10 * k, "PaintWhite", sides=12)
            p.box(v + Vector((0, 0, low - 2.45 * k)), (.5 * k, .6 * k, .3 * k), "BareMetal", .06 * k, turn)
            p.box(v + Vector((0, 0, low + .1)), (.6 * k, .8 * k, .5 * k), "HullLight", .08 * k, turn)
        if k > .5:                                           # access ladder down the shroud
            turn = Matrix.Rotation(-math.pi / 2 if y < 0 else math.pi / 2, 3, "Z"); c = turn @ Vector((r + 2.75 * k, 0, 0)); v = Vector((x + c.x, y + c.y, 0))
            for e in (-.24, .24):
                q = v + turn @ Vector((0, e, 0))
                p.cylinder(q + Vector((0, 0, low + .3)), q + Vector((0, 0, low - 2.9 * k)), .035, "PaintAmber", sides=8)
            for j in range(int(3.1 * k / .3)):
                q = v + Vector((0, 0, low + .2 - j * .3))
                p.cylinder(q + turn @ Vector((0, -.24, 0)), q + turn @ Vector((0, .24, 0)), .02, "PaintAmber", sides=6)
    return p


def equipment():
    """Aerials, sensors, ladders and small gear on the bridge, fins, deck and belly."""
    p, rng = lib.Part("SM_SkyCarrier_Equipment"), random.Random(19)
    for s in (1, -1):
        for j in range(58):                                  # rungs up the leading face of each fin
            t = .03 + j * .0161
            x, y, z, c = -60 - 21 * t + (25 - 13.5 * t) * .30, s * (22.5 + 6 * t), 27 * t - .4, 1.25 - .75 * t
            p.cylinder((x, y - s * (c * .62 + .10), z), (x + .5, y - s * (c * .55 + .10), z), .025, "PaintAmber", sides=6)
        for x in lib.spaced(-50, 50, 5.0):                   # deck-edge lockers, bollards, hose reels
            y = s * 25.6
            kind = rng.random()
            if not ship.clear_of_guns(x, y):
                rng.choice((0, 1, 2)) if kind < .4 else None              # the other places keep what they had
            elif kind < .4:
                p.box((x, y, .45), (1.6, .7, .9), rng.choice(("HullDark", "HullLight", "HullAccent")), .06); p.box((x, y - s * .37, .5), (.3, .05, .12), "BareMetal", .01)
            elif kind < .7:
                p.cylinder((x - .3, y, .55), (x + .3, y, .55), .5, "PaintRed", sides=24); p.cylinder((x - .34, y, .55), (x + .34, y, .55), .3, "Rubber", sides=18)
                p.box((x, y, .1), (.9, .7, .2), "HullDark", .03)
            else:
                for e in (-.4, .4):
                    p.cylinder((x + e, y, 0), (x + e, y, .6), .16, "HullDark", sides=16); p.cylinder((x + e, y, .6), (x + e, y, .7), .22, "HullDark", sides=16)
        for x, y, w in ((-30, 9.5, 3.2), (30, 6.8, 2.4), (-70, 12, 3.6), (18, 21.5, 3.0)):   # flush deck hatches
            p.box((x, s * y, .02), (w, w * .8, .06), "HullDark", .02)
            for a in (-1, 1):
                for b in (-1, 1):
                    p.box((x + a * w * .4, s * y + b * w * .3, .06), (.3, .12, .04), "BareMetal", .01)
        for i, x in enumerate(lib.spaced(-70, 48, 7.4)):     # belly: a few aerials and lamps, the armour stays clean
            for y in (17.2, 22.6):
                z = ship.under(x, y) - .70
                kind = rng.random()
                if (i + (y > 20)) % 4:
                    continue
                if kind < .35:
                    p.box((x, s * y, z - .55), (.9, .07, 1.2), "HullDark", .02, taper=(1.5, 1), shift=(.25, 0))
                elif kind < .6:
                    p.cylinder((x, s * y, z + .1), (x, s * y, z - .25), .55, "HullDark", .50, 24)
                    p.lathe((x, s * y, z - .25), [(.46 * math.cos(t), -.46 * math.sin(t)) for t in (math.pi / 2 * j / 6 for j in range(6))] + [(.01, -.46)], "Glass", 24)
                elif kind < .8:
                    p.cylinder((x, s * y, z + .1), (x - .35, s * y, z - .8), .07, "BareMetal", sides=10)
                else:
                    p.box((x, s * y, z - .05), (1.1, .8, .16), "HullLight", .05); p.box((x, s * y, z - .15), (.5, .3, .08), "LightWarm", .02)
    for y in lib.spaced(-20, 20, 4.0):                       # bridge roof: whip aerials, domes, floodlights
        k = abs(y) / 25; x, h = -66 - 5 * k - 2, 14.2 + (5.2 - 2.2 * k) * .95
        if round(y) % 8 == 0:
            p.cylinder((x, y, h), (x - .3, y, h + 4.5), .05, "PaintWhite", .015, 8); p.cylinder((x, y, h), (x, y, h + .5), .14, "HullDark", sides=12)
        else:
            p.cylinder((x, y, h - .2), (x, y, h + .5), .5, "HullDark", sides=20)
            p.lathe((x, y, h + .5), [(.01, .62)] + [(.62 * math.sin(t), .62 * math.cos(t)) for t in (math.pi / 2 * j / 7 for j in range(1, 8))], "PaintWhite", 28)
        p.box((x + 7.0, y + 1.3, 13.0), (.5, .7, .4), "HullDark", .05); p.box((x + 7.27, y + 1.3, 13.0), (.04, .55, .28), "LightWarm")
    return p


BELLY = {"HullLight": "BellyPlate", "HullDark": "BellyBand", "HullAccent": "BellyBand"}


def paint_belly(objects):
    """The hull below the deck edge wears one dark coat: two close tones, no light patches between the plates."""
    for o in objects:
        mesh = o.data
        names = [m.name for m in mesh.materials]
        swap = {i: BELLY[n] for i, n in enumerate(names) if n in BELLY}
        below = [f for f in mesh.polygons if f.material_index in swap and all(mesh.vertices[v].co.z < -.9 for v in f.vertices)]
        for name in dict.fromkeys(swap[f.material_index] for f in below):
            mesh.materials.append(lib.material(name))
        at = {m.name: i for i, m in enumerate(mesh.materials)}
        for f in below:
            f.material_index = at[swap[f.material_index]]


def refine(ob):
    """Splits long edges so that vertex grime has enough resolution (0.9 m on the deck, 1.7 m elsewhere)."""
    import bmesh
    bm = bmesh.new(); bm.from_mesh(ob.data)
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    for _ in range(7):
        def long(e):
            a, b = e.verts[0].co, e.verts[1].co
            fine = a.z > -.2 and b.z > -.2 and abs(a.y) < 26.2 and abs(b.y) < 26.2
            return (a - b).length > (.95 if fine else 5.0 if ob.name.endswith("Edges") else 1.7)
        edges = [e for e in bm.edges if long(e)]
        if not edges:
            break
        bmesh.ops.subdivide_edges(bm, edges=edges, cuts=1, use_grid_fill=False)
        bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])
    bm.to_mesh(ob.data); bm.free()
    print("refined", ob.name, len(ob.data.polygons))


def grime(objects, place=Vector()):
    """Generator: fills the Grime colour of every object in chunks, so the window stays responsive. place is where a part
    modelled at the origin sits on the ship."""
    from mathutils import noise
    from mathutils.bvhtree import BVHTree
    verts, polys = [], []
    for o in objects:
        base = len(verts)
        verts += [v.co[:] for v in o.data.vertices]
        polys += [[base + i for i in f.vertices] for f in o.data.polygons]
    tree = BVHTree.FromPolygons(verts, polys, epsilon=0.0)
    yield
    rng = random.Random(2)
    fan = [Vector((math.sin(t) * math.cos(a), math.sin(t) * math.sin(a), math.cos(t))) for t, a in ((.35, .3), (.75, 1.4), (.75, 3.5), (.75, 5.6), (1.15, .4), (1.15, 2.5), (1.15, 4.6))]
    n0, reach = 0, 3.2
    for o in objects:
        colours = [1.0] * (4 * len(o.data.vertices))
        for i, v in enumerate(o.data.vertices):
            c, n = v.co, v.normal
            q = n.to_track_quat("Z", "Y"); start = c + n * .03; hit = 0.0
            for f in fan:
                d = tree.ray_cast(start, q @ f, reach)[3]
                if d is not None:
                    hit += 1 - d / reach * .7
            x, y, z = c + place; ay = abs(y)
            d = .62 * (hit / len(fan)) ** 1.05
            d += .24 * max(0, noise.noise(Vector((x * .035, y * .9, z * .35)))) + .16 * max(0, noise.noise(Vector((x * .16, y * .16, z * .16 + 9))))
            d += .62 * min(1, max(0, (-80 - x) / 16)) * (.55 + .45 * noise.noise(Vector((x * .1, y * .7, z * .7))))
            if n.z > .7 and z > -.3 and ay < 26:             # rubber on the runway and launch lanes, blast marks
                wander = .45 * noise.noise(Vector((x * .02, 4 if y > 0 else 8, 0)))
                lane = max(math.exp(-((ay - 1.75 + wander) / .42) ** 2) * min(1, max(0, (46 - x) / 30)), .8 * math.exp(-((abs(ay - 11) - 1.6 + wander * .5) / .38) ** 2) * (x > -6))
                d += .55 * lane * (.55 + .6 * abs(noise.noise(Vector((x * .30, y * 2.2, 1)))))
                if -26 < x < -7 and abs(ay - 11) < 5.5:
                    d += .55 * (1 - abs(ay - 11) / 5.5) * (1 - (-7 - x) / 19)
            g = ship.fan_gap(x, y)
            if g < 4:
                d += .26 * (1 - max(0, g) / 4) * (.6 + .5 * noise.noise(Vector((math.atan2(y, x) * 40, x, y))))
            d = min(.86, max(0, d))
            colours[4 * i:4 * i + 3] = 1 - d * .86, 1 - d * .92, 1 - d * .98
            n0 += 1
            if n0 % 25000 == 0:
                yield
        layer = o.data.color_attributes["Grime"].data    # per corner: the alpha holds the edge wear of Part.build
        corners, worn = np.empty(len(o.data.loops), np.int32), np.empty(4 * len(layer), np.float32)
        o.data.loops.foreach_get("vertex_index", corners); layer.foreach_get("color", worn)
        out = np.asarray(colours, np.float32).reshape(-1, 4)[corners]
        out[:, 3] = worn[3::4]
        layer.foreach_set("color", out.ravel())
        o.data.update()
    print("grime vertices", n0)


def steps():
    import bpy
    for make in (catwalks, tunnel, duct_services, equipment):
        make().build(smooth_deg=35)
        yield
    objects = list(bpy.data.collections["SkyCarrier"].objects)
    paint_belly(objects)
    for o in objects:
        if o.name.rsplit("_", 1)[1] in ("Airframe", "Armour", "Bridge", "Edges"):
            refine(o); yield
    yield from grime(objects)
    for o in bpy.data.collections["Turrets"].objects:
        yield from grime([o], Vector((0, 30, -60)))
