"""Looks for holes and flicker in the courtyard as it stands: faces that show their back, faces of two pieces in one plane
and places that the sun reaches through a wall.

Usage: blender -b --factory-startup -P check_sponza.py     (about a minute; the exit code is 1 when something is found)
The engine draws and bakes one side of a face. A wall that shows its back is not seen, and light goes through it. Cycles
draws both sides, so its pictures do not show this.
"""
import collections
import math
import pathlib
import random
import sys

import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import sponza_layout as plan  # noqa: E402
import sponza_parts as parts  # noqa: E402

RAYS = 25000                                            # for each region
FEW = 10                                                # rays that slip between the leaves of a capital
PLANE = 6e-4                                            # metres between two faces that count as one plane
BEHIND_THE_FLOOR = {("WallLower", "WallUpperDoor"), ("WallLowerDoor", "WallUpperDoor")}   # the sill of an upper door
SUN_RAYS = 300000                                       # points of the open places that are tried against the sun
SUN_FEW = 2                                             # rays that slip through an edge
PROBES = [Vector(v).normalized() for v in ((.1, .2, 1), (1, .1, .2), (-1, .2, .1), (.2, 1, .1), (.1, -1, .2))]

bpy.ops.wm.read_factory_settings(use_empty=True)
for _ in parts.pieces():
    pass
shapes = {ob.name: ([v.co.copy() for v in ob.data.vertices], [tuple(f.vertices) for f in ob.data.polygons]) for ob in bpy.data.collections["Sponza"].objects}
places = plan.layout(); points, faces, owner = [], [], []
for k, (name, at, yaw, _, _) in enumerate(places):
    m = Matrix.Translation(at) @ Matrix.Rotation(math.radians(yaw), 4, "Z"); first = len(points)
    points += [m @ v for v in shapes[name][0]]; faces += [tuple(first + i for i in f) for f in shapes[name][1]]; owner += [k] * len(shapes[name][1])
tree = BVHTree.FromPolygons(points, faces)


def title(face):
    return places[owner[face]][0].removeprefix("SM_Sponza_")


def shows_back(at, way):
    _, normal, face, _ = tree.ray_cast(at, way)
    return face is not None and normal.dot(way) > 1e-4


def backs():
    """Rays from the open places. A point inside a pot or a ball sees backs on nearly every side and does not count."""
    x, y, d, rng, found = plan.HALF_X, plan.HALF_Y, plan.DEPTH, random.Random(1), collections.Counter(); where = {}
    regions = {"court": ((.8 - x, x - .8), (.8 - y, y - .8), (.5, 11)), "above": ((-22, 22), (-14, 14), (15, 18)),
               "arcade north": ((.4 - x - d, x + d - .4), (y + .8, y + d - .4), (.3, 2.6)), "arcade east": ((x + .8, x + d - .4), (-y, y), (.3, 2.6)),
               "gallery north": ((.4 - x - d, x + d - .4), (y + .6, y + d - .4), (5.4, 8.2)), "gallery east": ((x + .6, x + d - .4), (-y, y), (5.4, 8.2))}
    for region, box in regions.items():
        for _ in range(RAYS):
            at = Vector([rng.uniform(*side) for side in box]); up = rng.uniform(-1, 1); turn = rng.uniform(0, math.tau); flat = math.sqrt(1 - up * up)
            way = Vector((flat * math.cos(turn), flat * math.sin(turn), up))
            if shows_back(at, way) and sum(shows_back(at, probe) for probe in PROBES) < 3:
                hit, _, face, _ = tree.ray_cast(at, way); key = region, title(face); found[key] += 1; where.setdefault(key, tuple(round(v, 2) for v in hit))
    return [(f"{piece} shows its back from {region}", n, where[region, piece]) for (region, piece), n in found.most_common() if n > FEW]


def is_sunlit(at, sun):
    """Whether the baker lets the sun reach a point: its shadow rays stop only at faces whose front looks at the light."""
    for _ in range(200):
        hit, normal, face, _ = tree.ray_cast(at, sun)
        if face is None:
            return True
        if normal.dot(sun) > 0:
            return False
        at = hit + sun * 1e-4
    return False


def leaks():
    """Points that see the sun although something stands between them and it."""
    e, a = math.radians(plan.SUN["elevation"]), math.radians(plan.SUN["azimuth"]); rng = random.Random(2)
    sun = Vector((-math.cos(e) * math.cos(a), -math.cos(e) * math.sin(a), math.sin(e))); found, where = collections.Counter(), {}
    x, y = plan.HALF_X + plan.DEPTH - .1, plan.HALF_Y + plan.DEPTH - .1
    for _ in range(SUN_RAYS):
        eye = Vector((rng.uniform(-x, x), rng.uniform(-y, y), rng.choice((1.6, plan.FLOOR + 1.6)))); up = rng.uniform(-1, 1); turn = rng.uniform(0, math.tau); flat = math.sqrt(1 - up * up)
        way = Vector((flat * math.cos(turn), flat * math.sin(turn), up)); hit, normal, face, _ = tree.ray_cast(eye, way)
        if face is None or normal.dot(way) > 0 or normal.dot(sun) <= 0:
            continue
        # A face can reach into a wall: its hidden part is baked too and shows at the edge.
        for at in [hit, *(hit.lerp(points[j], .98) for j in faces[face])]:
            at = at + normal * .002; _, _, wall, _ = tree.ray_cast(at, sun)
            if wall is not None and is_sunlit(at, sun):
                key = title(face), title(wall); found[key] += 1; where.setdefault(key, tuple(round(v, 2) for v in at))
    return [(f"the sun reaches {on} through {wall}", n, where[on, wall]) for (on, wall), n in found.most_common() if n > SUN_FEW]


def is_covered(at, normal, face):
    """True inside another piece, and where one lies on the face or closely over it."""
    return shows_back(at + normal * .001, normal) or any(owner[f] != owner[face] and (n.dot(normal) < -.99 or (at + normal * .02 - p).dot(n) * (at - p).dot(n) < 0) for p, n, f, _ in tree.find_nearest_range(at, .02))


def planes():
    found = collections.Counter(); where = {}
    for i, corners in enumerate(faces):
        a, b, c = (points[j] for j in corners[:3]); normal = (b - a).cross(c - a)
        if normal.length < 6e-4:
            continue
        normal.normalize(); middle = sum((points[j] for j in corners), Vector()) / len(corners)
        for at in [middle, *(middle.lerp(points[j], .7) for j in corners[:4])]:
            other = next((f for _, n, f, _ in tree.find_nearest_range(at, PLANE) if owner[f] != owner[i] and n.dot(normal) > .999), None)
            if other is not None and not is_covered(at, normal, i):
                key = tuple(sorted((title(i), title(other))))
                if key not in BEHIND_THE_FLOOR:
                    found[key] += 1; where.setdefault(key, tuple(round(v, 2) for v in at))
    return [(f"{a} and {b} share a plane", n, where[a, b]) for (a, b), n in found.most_common()]


def folded():
    """Pieces whose texture map folds over on itself inside one lightmap chart. The engine finds the charts from this map: faces
    that meet with the same coordinates belong together, also through a face that has no area in the map. Such a chart holds
    both windings, and two places of the surface share every texel."""
    found = []
    for ob in bpy.data.collections["Sponza"].objects:
        mesh = ob.data; uv = mesh.uv_layers[0].data; parent = list(range(len(mesh.polygons))); areas, edges = [], {}

        def root(i):
            while parent[i] != i:
                parent[i] = parent[parent[i]]; i = parent[i]
            return i

        for f in mesh.polygons:
            ring = [uv[k].uv for k in f.loop_indices]; area = sum(p.x * q.y - p.y * q.x for p, q in zip(ring, ring[1:] + ring[:1])) / 2
            areas.append(area if abs(area) > 1e-9 else 0.0); n = len(ring)
            for k in range(n):
                a, b = (f.loop_indices[k], f.loop_indices[(k + 1) % n]); va, vb = mesh.loops[a].vertex_index, mesh.loops[b].vertex_index
                if va > vb:
                    va, vb, a, b = vb, va, b, a
                for other, c, d in edges.setdefault((va, vb), []):
                    if areas[other] * areas[-1] >= 0 and (uv[a].uv - uv[c].uv).length < 1e-3 and (uv[b].uv - uv[d].uv).length < 1e-3:
                        parent[root(other)] = root(f.index)
                edges[va, vb].append((f.index, a, b))
        signs = collections.defaultdict(set); first = {}
        for i, area in enumerate(areas):
            if area:
                signs[root(i)].add(area > 0); first.setdefault(root(i), i)
        bad = [i for i, sides in signs.items() if len(sides) == 2]
        if bad:
            found.append((f"{ob.name.removeprefix('SM_Sponza_')} folds its texture map in one chart", len(bad), tuple(round(v, 2) for v in mesh.polygons[first[bad[0]]].center)))
    return found


problems = backs() + planes() + leaks() + folded()
for text, count, at in problems:
    print(f"check_sponza.py: {text}: {count}, first at {at}")
print(f"check_sponza.py: {len(places)} pieces, {len(faces)} faces, {len(problems)} problems")
sys.exit(1 if problems else 0)
