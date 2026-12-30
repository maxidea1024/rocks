"""How far each turret of the sky carrier may turn and how low its barrels may point.

The solid is what stands round a turret: the hull, the parked aircraft and the reach of the turrets next to it. Points on its surface are tested
against the house and the barrels at every heading, in the space of the turret (engine axes, metres, +Z away from the hull). make_carrier_layout.py
writes the result to SkyCarrierLayout.h.
"""
import json
import math
import pathlib
import struct

import numpy as np

EXPORT = pathlib.Path(__file__).resolve().parent / "Export"
TRUNNION = np.array((3.4, 2.15))                          # along the barrels and up (stage_airframe.TRUNNION)
BARREL, BARREL_SIDE, BARREL_THICK = 13.9, 1.85, .60       # from the trunnion to the muzzle, half the width of the pair, half its height
HOUSE = np.array([(5.1, 1.5), (3.0, 3.75), (-2.6, 3.95), (-4.9, 2.4), (-4.9, -2.4), (-2.6, -3.95), (3.0, -3.75), (5.1, -1.5)])
HOUSE_FOOT, HOUSE_TOP = 1.0, 3.7
CLEAR = .25                                               # metres kept free round the moving parts
BINS = 72                                                 # headings from -180 degrees, five degrees apart
LOWEST = -2.0                                             # degrees
NODES = 37                                                # elevations written, ten degrees apart
WIDEST = 110.0                                            # a turret does not turn further from its rest than this
STEEPEST = 34.0                                           # a heading that needs more elevation than this is closed


def mesh_points(name, middles, reach, spacing=.12):
    """Points on the triangles of an exported mesh within reach of any middle. Blender axes, metres."""
    data = (EXPORT / f"{name}.glb").read_bytes()
    size = struct.unpack("<I", data[12:16])[0]
    doc, blob = json.loads(data[20:20 + size]), data[28 + size:]

    def read(index):
        a = doc["accessors"][index]
        v = doc["bufferViews"][a["bufferView"]]
        kind, width = {5126: (np.float32, 3), 5125: (np.uint32, 1), 5123: (np.uint16, 1)}[a["componentType"]]
        start, step = v.get("byteOffset", 0) + a.get("byteOffset", 0), v.get("byteStride", 0)
        if step and step != np.dtype(kind).itemsize * width:
            raw = np.frombuffer(blob, np.uint8, step * a["count"], start).reshape(-1, step)[:, :np.dtype(kind).itemsize * width]
            return np.frombuffer(raw.tobytes(), kind).reshape(-1, width)
        return np.frombuffer(blob, kind, a["count"] * width, start).reshape(-1, width)

    out = []
    for primitive in (p for m in doc["meshes"] for p in m["primitives"]):
        g = read(primitive["attributes"]["POSITION"]).astype(np.float64)
        tri = np.stack((g[:, 0], -g[:, 2], g[:, 1]), 1)[read(primitive["indices"]).reshape(-1, 3).astype(np.int64)]
        low, high = tri.min(1), tri.max(1)
        near = np.zeros(len(tri), bool)
        for middle in middles:
            near |= (np.maximum(np.maximum(low - middle, middle - high), 0) ** 2).sum(1) < reach ** 2
        tri = tri[near]
        steps = np.ceil(np.maximum(np.linalg.norm(tri[:, 1] - tri[:, 0], axis=1), np.linalg.norm(tri[:, 2] - tri[:, 0], axis=1)) / spacing).astype(int).clip(1, 400)
        for n in np.unique(steps):
            u, v = (a.ravel() for a in np.meshgrid(np.arange(n + 1) / n, np.arange(n + 1) / n))
            keep = u + v <= 1 + 1e-9
            u, v = u[keep][None, :, None], v[keep][None, :, None]
            for part in np.array_split(tri[steps == n], max(1, (steps == n).sum() * keep.sum() // 4_000_000)):
                p = (part[:, None, 0] * (1 - u - v) + part[:, None, 1] * u + part[:, None, 2] * v).reshape(-1, 3)
                inside = np.zeros(len(p), bool)
                for middle in middles:
                    inside |= ((p - middle) ** 2).sum(1) < reach ** 2
                out.append(p[inside])
    p = np.concatenate(out) if out else np.zeros((0, 3))
    _, first = np.unique(np.round(p / (spacing * .5)).astype(np.int64), axis=0, return_index=True)
    return p[first]


def reach_of(size):
    return (TRUNNION[0] + BARREL) * size + CLEAR


def walls(turrets, index):
    """Where another turret of the same side of the hull can reach, the two share the space: a wall stands between them."""
    x, y, z, up, size, _ = turrets[index]
    out = []
    for other, (ox, oy, oz, oup, osize, _) in enumerate(turrets):
        gap = math.hypot(ox - x, oy - y)
        mine, theirs = reach_of(size), reach_of(osize)
        if other == index or oup != up or gap >= mine + theirs:
            continue
        along = np.array(((ox - x) / gap, (oy - y) / gap))
        at = np.array((x, y)) + along * max(gap * mine / (mine + theirs), 0)
        s, h = np.meshgrid(np.arange(-mine, mine, .15), np.arange(0, 1.2 * mine, .15))
        out.append(np.stack((at[0] - along[1] * s.ravel(), at[1] + along[0] * s.ravel(), z + up * h.ravel()), 1))
    return out


def limits(turrets, aircraft):
    """For each turret: how far it turns to either side of its rest in degrees and the lowest elevation at each heading from its rest.
    aircraft: (mesh, x, y, z, heading in radians) in Blender axes."""
    middles = [np.array(t[:3]) for t in turrets]
    farthest = max(reach_of(t[4]) for t in turrets)
    solid = [mesh_points("SM_SkyCarrier", middles, farthest)]
    for name in sorted({a[0] for a in aircraft}):
        body = mesh_points(name, [np.zeros(3)], 60, .15)
        for _, x, y, z, heading in (a for a in aircraft if a[0] == name):
            c, s = math.cos(heading), math.sin(heading)
            solid.append(np.stack((body[:, 0] * c - body[:, 1] * s + x, body[:, 0] * s + body[:, 1] * c + y, body[:, 2] + z), 1))
    solid = np.concatenate(solid)
    rows = []
    for index, (x, y, z, up, size, heading) in enumerate(turrets):
        near = np.concatenate([solid[((solid - (x, y, z)) ** 2).sum(1) < reach_of(size) ** 2]] + walls(turrets, index)) - (x, y, z)
        local = np.stack((near[:, 0], -near[:, 1] * up, near[:, 2] * up), 1)
        ring = np.hypot(local[:, 0], local[:, 1])
        local = local[(local[:, 2] > size * HOUSE_FOOT + .02) | (ring > 4.7 * size)]        # its own collar turns under it
        rest = -math.degrees(heading) * up
        lowest = np.empty(BINS)
        blocked_by_house = np.zeros(BINS, bool)
        for k in range(BINS):
            turn = math.radians(rest - 180 + k * 360 / BINS)
            along, side, rise = local[:, 0] * math.cos(turn) + local[:, 1] * math.sin(turn), local[:, 1] * math.cos(turn) - local[:, 0] * math.sin(turn), local[:, 2]
            level = (rise > HOUSE_FOOT * size + .05) & (rise < HOUSE_TOP * size)
            inside = level.copy()
            for a, b in zip(HOUSE, np.roll(HOUSE, -1, 0)):                                   # counterclockwise seen from above
                a, b = a * size, b * size
                e = (b - a) / np.linalg.norm(b - a)
                inside &= (side - a[1]) * e[0] - (along - a[0]) * e[1] > -CLEAR * .4
            blocked_by_house[k] = inside.any()
            dx, dz = along - TRUNNION[0] * size, rise - TRUNNION[1] * size
            d = np.hypot(dx, dz)
            hit = (np.abs(side) < BARREL_SIDE * size + CLEAR) & (dx > 0) & (d < BARREL * size + CLEAR) & (d > .5 * size)
            need = np.degrees(np.arctan2(dz, dx) + np.arcsin(np.minimum(1, (BARREL_THICK * size + CLEAR) / np.maximum(d, 1e-6))))[hit]
            lowest[k] = need.max() if len(need) else -90
        lowest[blocked_by_house] = 180
        fold = BINS // (NODES - 1)
        nodes = np.array([max(lowest[(k * fold + d) % BINS] for d in range(-fold, fold + 1)) for k in range(NODES)])  # safe in between
        middle, ends = NODES // 2, []
        if nodes[middle] > STEEPEST:
            raise RuntimeError(f"turret {index} at {x}, {y} rests against something: it needs {nodes[middle]:.0f} degrees")
        for step in (-1, 1):
            k = middle
            while 0 < k < NODES - 1 and nodes[k + step] <= STEEPEST and abs(k + step - middle) * 360 / (NODES - 1) <= WIDEST:
                k += step
            ends.append((k - middle) * 360 / (NODES - 1))
        rows.append((*ends, [float(math.ceil(v)) for v in nodes.clip(LOWEST, 90)]))
    return rows

