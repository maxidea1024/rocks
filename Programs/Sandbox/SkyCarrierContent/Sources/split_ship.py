"""Cuts the exported carrier into the meshes the demo draws: Export/SM_SkyCarrier_Part<NN>.glb and SM_SkyCarrier_Grilles.glb.

A distance field has the same number of voxels for a mesh of any size, and a mesh gets at most twelve cards. For one mesh of 218 metres that
is a voxel of 1.7 metres and hardly a card for what is on the deck. A part of 27 metres has voxels of about 20 centimetres and cards of its
own.

The guard grilles over the lift fans are a mesh of their own. Their bars are thinner than a voxel of any distance field and grow together to
a lid there: no light would reach the fans. The scene draws the grilles but keeps them out of the indirect light.

Triangles are cut along the planes of the grid, so that no part is larger than its cell. Both triangles at an edge get the very same point:
it is always found from the end on the lower side. stage_export.py calls this after it wrote the carrier; run it alone to cut a file that was
exported before:
    python split_ship.py
"""
import ast
import json
import struct
from pathlib import Path

import numpy as np

from split_glass import OUT, read

SOURCE = "SM_SkyCarrier"
PART = SOURCE + "_Part"
GRILLES = SOURCE + "_Grilles"
# Planes in metres along the axes of the file (x to the bow, y up, z to starboard), away from the seams of the model.
CUTS = ((-78.43, -51.13, -23.83, 3.47, 30.77, 58.07, 85.37), (-11.87, 7.93), (-25.03, 0.07, 25.03))
ON_PLANE = 1e-5
COMPONENTS = {5121: ("u1", 255.0), 5123: ("<u2", 65535.0), 5125: ("<u4", 1.0), 5126: ("<f4", 1.0)}
WIDTHS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def load(document, blob, index):
    accessor = document["accessors"][index]
    view = document["bufferViews"][accessor["bufferView"]]
    kind, width = COMPONENTS[accessor["componentType"]][0], WIDTHS[accessor["type"]]
    if "byteStride" in view:
        raise RuntimeError("interleaved vertex data is not expected from the exporter")
    start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    data = np.frombuffer(blob, kind, accessor["count"] * width, start)
    return data.reshape(-1, width) if width > 1 else data


def cut(vertices, triangles, axis, at):
    """The same surface with every triangle that crosses the plane replaced by triangles that end at it."""
    side = vertices["POSITION"][:, axis] - at
    side = np.where(np.abs(side) < ON_PLANE, 0.0, side)
    corners = side[triangles]
    crossing = (corners.min(1) < 0) & (corners.max(1) > 0)
    if not crossing.any():
        return vertices, triangles
    t, s = triangles[crossing], np.sign(corners[crossing])
    # The corner to turn to the front: the one on the plane, otherwise the one that is alone on its side.
    touches = (s == 0).any(1)
    front = np.where(touches, (s == 0).argmax(1), (s == -np.sign(s.sum(1))[:, None]).argmax(1))
    t = np.take_along_axis(t, (front[:, None] + np.arange(3)) % 3, 1)
    a, b, c = t.T
    ends = np.concatenate([np.stack([b, c], 1)[touches], np.stack([a, b], 1)[~touches], np.stack([a, c], 1)[~touches]])
    ends = np.where((side[ends[:, :1]] < 0), ends, ends[:, ::-1])                    # from the lower side to the upper one
    edges, back = np.unique(ends, axis=0, return_inverse=True)
    low, high = edges.T
    share = (side[low] / (side[low] - side[high]))[:, None]
    count, made = len(side), {}
    for name, values in vertices.items():
        between = values[low] + share * (values[high] - values[low])
        if name == "POSITION":
            between[:, axis] = at
        elif name == "TANGENT":
            between[:, 3] = values[low][:, 3]                                       # the handedness is no quantity to mix
        made[name] = np.concatenate([values, between])
    new = count + back.reshape(-1)
    one, first = touches.sum(), (~touches).sum()
    middle, ab, ac = new[:one], new[one:one + first], new[one + first:]
    ta, tb, tc = a[touches], b[touches], c[touches]
    a, b, c = a[~touches], b[~touches], c[~touches]
    pieces = [(ta, tb, middle), (ta, middle, tc), (a, ab, ac), (ab, b, c), (ab, c, ac)]
    return made, np.concatenate([triangles[~crossing], *(np.stack(p, 1) for p in pieces)])


def write(path, document, name, primitives):
    materials = sorted({m for m, _, _ in primitives})
    accessors, views, body, out = [], [], bytearray(), []

    def add(data, component, kind, target, **extra):
        body.extend(b"\0" * (-len(body) % 4))
        views.append({"buffer": 0, "byteOffset": len(body), "byteLength": data.nbytes, "target": target})
        body.extend(data.tobytes())
        accessors.append({"bufferView": len(views) - 1, "componentType": component, "count": len(data), "type": kind, **extra})
        return len(accessors) - 1

    for material, vertices, triangles in primitives:
        used, order = np.unique(triangles, return_inverse=True)
        attributes = {}
        for key, values in vertices.items():
            v = values[used]
            if key in ("NORMAL", "TANGENT"):
                v[:, :3] /= np.maximum(np.linalg.norm(v[:, :3], axis=1, keepdims=True), 1e-12)
            extra = {}
            if key == "COLOR_0":
                v, component, extra = np.rint(v * 65535).astype("<u2"), 5123, {"normalized": True}
            else:
                v, component = v.astype("<f4"), 5126
            if key == "POSITION":
                extra = {"min": v.min(0).tolist(), "max": v.max(0).tolist()}
            attributes[key] = add(v, component, f"VEC{v.shape[1]}", 34962, **extra)
        out.append({"attributes": attributes, "indices": add(order.astype("<u4").reshape(-1), 5125, "SCALAR", 34963),
                    "material": materials.index(material)})
    body.extend(b"\0" * (-len(body) % 4))
    made = {**document, "nodes": [{"mesh": 0, "name": name}], "materials": [document["materials"][m] for m in materials],
            "meshes": [{"name": name, "primitives": out}], "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(body)}]}
    text = json.dumps(made, separators=(",", ":")).encode("utf-8")
    text += b" " * (-len(text) % 4)
    path.write_bytes(b"".join((struct.pack("<III", 0x46546C67, 2, 28 + len(text) + len(body)), struct.pack("<II", len(text), 0x4E4F534A), text,
                               struct.pack("<II", len(body), 0x004E4942), bytes(body))))


def ducts():
    """(x, y, radius) of the lift ducts on the starboard side, from the source of the hull. That module needs Blender."""
    tree = ast.parse((Path(__file__).parent / "stage_airframe.py").read_text(encoding="utf-8"))
    return next(ast.literal_eval(n.value) for n in tree.body if isinstance(n, ast.Assign) and getattr(n.targets[0], "id", "") == "FANS")


def loose_parts(triangles, count):
    """The number of the loose part of every vertex: the smallest vertex in it."""
    label = np.arange(count)
    edges = np.concatenate([triangles[:, :2], triangles[:, 1:]])
    while True:
        low = np.minimum(label[edges[:, 0]], label[edges[:, 1]])
        now = label.copy()
        for end in range(2):
            np.minimum.at(now, edges[:, end], low)
            np.minimum.at(now, label[edges[:, end]], low)
        now = now[now]
        if (now == label).all():
            return label
        label = now


def grilles(vertices, triangles):
    """Which triangles are guard grilles (duct_services of stage_detail.py): three rings and 24 bars over every duct."""
    places, same = np.unique(np.round(vertices["POSITION"], 4), axis=0, return_inverse=True)
    same = same.reshape(-1)
    part = loose_parts(same[triangles], len(places))
    size = np.bincount(part, minlength=len(places))
    chosen, rings, bars = np.zeros(len(places), bool), 0, 0
    for x, y, r in ducts():
        for side in (1, -1):
            k = r / 7.2
            across, along = places[:, 0] - x, places[:, 2] - side * y
            out, turn = np.hypot(across, along), np.arctan2(along, across) / (np.pi / 12) - .5
            aside = np.abs(np.sin((turn - np.round(turn)) * (np.pi / 12)) * out)
            ring = np.min([np.abs(out - r * q) for q in (.46, .64, .82)], 0) < .0505
            bar = (aside < .045 * max(k, .6) + .002) & (out > r * .28 - .1) & (out < r + .45 * k + .1)
            whole = lambda mask: (np.bincount(part, weights=mask, minlength=len(places)) == size) & (size > 0)
            inner, outer = np.full(len(places), np.inf), np.zeros(len(places))
            np.minimum.at(inner, part, out)
            np.maximum.at(outer, part, out)
            high, low = np.full(len(places), -np.inf), np.full(len(places), np.inf)
            np.maximum.at(high, part, places[:, 1])
            np.minimum.at(low, part, places[:, 1])
            found_rings = whole(ring) & (size == 288) & (high - low < .2)
            found_bars = whole(bar) & (outer - inner > r / 2)
            rings, bars = rings + found_rings.sum(), bars + found_bars.sum()
            chosen |= found_rings | found_bars
    return chosen[part[same[triangles[:, 0]]]], rings, bars


def area(vertices, triangles):
    p = vertices["POSITION"][triangles]
    return np.linalg.norm(np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]), axis=1) / 2


def split():
    document, blob = read(OUT / f"{SOURCE}.glb")
    if len(document["meshes"]) != 1 or len(document["nodes"]) != 1 or set(document["nodes"][0]) - {"mesh", "name"}:
        raise RuntimeError(f"{SOURCE}: expected one mesh at the origin")
    cells, before, after, source_count = {}, 0.0, 0.0, 0
    open_parts, rings, bars = [], 0, 0
    for p in document["meshes"][0]["primitives"]:
        vertices = {k: load(document, blob, v) / COMPONENTS[document["accessors"][v]["componentType"]][1] for k, v in p["attributes"].items()}
        vertices = {k: v.astype(np.float64) for k, v in vertices.items()}
        triangles = load(document, blob, p["indices"]).reshape(-1, 3).astype(np.int64)
        before, source_count = before + area(vertices, triangles).sum(), source_count + len(triangles)
        if any(name in document["materials"][p["material"]]["name"] for name in ("HullDark", "BareMetal")):
            thin, *found = grilles(vertices, triangles)
            rings, bars = rings + found[0], bars + found[1]
            if thin.any():
                open_parts.append((p["material"], vertices, triangles[thin]))
                after += area(vertices, triangles[thin]).sum()
                triangles = triangles[~thin]
        for axis, cuts in enumerate(CUTS):
            for at in cuts:
                vertices, triangles = cut(vertices, triangles, axis, at)
        after += area(vertices, triangles).sum()
        middle = vertices["POSITION"][triangles].mean(1)
        cell = np.stack([np.searchsorted(c, middle[:, i]) for i, c in enumerate(CUTS)], 1)
        key = (cell[:, 0] * 100 + cell[:, 1] * 10 + cell[:, 2])
        for k in np.unique(key):
            cells.setdefault(int(k), []).append((p["material"], vertices, triangles[key == k]))
    if abs(after - before) > 1e-6 * before:
        raise RuntimeError(f"{SOURCE}: cutting changed the surface from {before} to {after} square metres")
    count = 2 * len(ducts())
    if (rings, bars) != (3 * count, 24 * count):
        raise RuntimeError(f"{SOURCE}: found {rings} rings and {bars} bars of the grilles over {count} ducts")
    for old in OUT.glob(f"{PART}*.glb"):
        old.unlink()
    for number, k in enumerate(sorted(cells)):
        write(OUT / f"{PART}{number:02}.glb", document, f"{PART}{number:02}", cells[k])
    write(OUT / f"{GRILLES}.glb", document, GRILLES, open_parts)
    total = sum(len(t) for parts in (*cells.values(), open_parts) for _, _, t in parts)
    print(f"{SOURCE}: {len(cells)} parts and the grilles, {source_count} -> {total} triangles, surface {before:.3f} -> {after:.3f} m2")


if __name__ == "__main__":
    split()
