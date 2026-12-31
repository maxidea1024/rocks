"""Trees of the valley from Poly Haven models (CC0).

The models have up to four million triangles, so each tree is built again: the leaves are gathered into clumps, eight of the clumps
are drawn from the front into one picture (colour, cut-out, normal), and every clump becomes a bent card with one of them where the
clump was. Three meshes per tree: cards on the bark, fewer and larger cards, and three crossed pictures of the whole tree.
Everything is in metres with z up; the bark goes on for ROOT metres under the ground so that no slope shows its end.

    python valley_trees.py <folder of the models> [--only Fir] [--preview <folder>]
"""
import argparse
import json
import os
import pathlib
import shutil
import struct
import subprocess
import tempfile

import numpy as np
from numba import njit
from PIL import Image
from scipy.cluster.vq import kmeans2
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components, dijkstra
from scipy.spatial import cKDTree

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "Export" / "Valley"
TEXTURES = HERE.parent / "Textures" / "Valley"
BLENDER = os.environ.get("BLENDER", "C:/Program Files/Blender Foundation/Blender 5.3/blender.exe")
ROOT = 1.5                                              # metres of bark under the ground
TILES, TILE = 8, 512                                    # clump pictures per tree kind, four in a row
FAR_WIDTH, FAR_HEIGHT, FAR_VIEWS = 256, 512, 3          # the whole tree
Image.MAX_IMAGE_PIXELS = None

# leaf: material name part of the leaves; trunk: triangles kept near and middle; branch: material, triangles near and middle;
# clumps: near and middle; soil: the model stands on a disc of soil, cut off at this height; column: the crown stands around a trunk (a conifer), otherwise it is one round crown.
KINDS = {
    "Fir": dict(model="fir_tree_01", variants=("a", "b"), leaf="twig", color="twig_diff", alpha="twig_alpha",
                trunk=(1200, 200), branch=("bark", 2600, 240), bark_maps=("trunk_a_diff", "trunk_a_nor_dx"),
                clumps=(420, 120), column=True, soil=.45),
    "Broad": dict(model="jacaranda_tree", variants=("",), leaf="leaves", color="leaves_diff", alpha="leaves_alpha",
                  trunk=(1800, 420), branch=("branches", 3000, 300), bark_maps=("trunk_diff", "trunk_nor_dx"),
                  clumps=(560, 170), column=False, soil=.3),
    "Small": dict(model="tree_small_02", variants=("",), leaf="leaves", color="leaves_diff", alpha="leaves_alpha",
                  trunk=(500, 110), branch=("branches", 900, 120), bark_maps=("Diffuse", "nor_dx"),
                  clumps=(170, 64), column=False),
    # A young fir with branches down to the ground: trunk and branches are one mesh.
    "Sapling": dict(model="fir_sapling_medium", variants=("a", "c"), leaf="twigs", color="twigs_diff", alpha="twigs_alpha", trunk_name="branches",
                    trunk=(300, 60), branch=("rest", 1100, 170), bark_maps=(("fir_tree_01", "trunk_a_diff"), ("fir_tree_01", "trunk_a_nor_dx")), clumps=(300, 90), column=True),
}


def read_model(folder, name):
    """{variant: [(material, position, normal, uv, index)]} in metres, z up."""
    types = {5126: np.float32, 5123: np.uint16, 5125: np.uint32, 5121: np.uint8}
    width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}
    scene = json.loads((folder / name / f"{name}.gltf").read_text(encoding="utf-8"))
    raw = np.memmap(folder / name / f"{name}.bin", np.uint8, "r")

    def read(number):
        a = scene["accessors"][number]; view = scene["bufferViews"][a["bufferView"]]
        start = view.get("byteOffset", 0) + a.get("byteOffset", 0); kind = np.dtype(types[a["componentType"]]); n = width[a["type"]]
        return np.frombuffer(raw[start:start + a["count"] * n * kind.itemsize].tobytes(), kind).reshape(-1, n)

    result = {}
    for node in scene["nodes"]:
        if "mesh" not in node:
            continue
        parts = []
        for p in scene["meshes"][node["mesh"]]["primitives"]:
            position = read(p["attributes"]["POSITION"])[:, (0, 2, 1)] * (1, -1, 1)
            normal = read(p["attributes"]["NORMAL"])[:, (0, 2, 1)] * (1, -1, 1)
            uv = read(p["attributes"]["TEXCOORD_0"]) if "TEXCOORD_0" in p["attributes"] else None
            parts.append((scene["materials"][p["material"]]["name"].replace(name, "").strip("_"), position.astype(np.float64),
                          normal.astype(np.float64), uv, read(p["indices"]).reshape(-1, 3).astype(np.int64)))
        result[node["name"].replace(name, "").replace("LOD0", "").strip("_")] = parts
    return result


def picture(path, mode):
    return np.asarray(Image.open(path).convert(mode), np.float32) / 255


def linear(c):
    return np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055)**2.4)


def encoded(c):
    c = np.clip(c, 0, 1)
    return np.where(c <= .0031308, c * 12.92, 1.055 * c**(1 / 2.4) - .055)


@njit(cache=True)
def draw(corner, uv, normal, shade, texture, cut, color, normals, depth):
    """Triangles onto a grid (x right, y down, larger z in front). corner (n,3,3), uv (n,3,2), normal (n,3,3), shade (n,3)."""
    high, wide = depth.shape; th, tw = texture.shape[:2]
    for t in range(corner.shape[0]):
        a, b, c = corner[t]
        area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
        if abs(area) < 1e-9:
            continue
        x0 = max(int(np.floor(min(a[0], b[0], c[0]) - .5)), 0); x1 = min(int(np.ceil(max(a[0], b[0], c[0]) + .5)), wide - 1)
        y0 = max(int(np.floor(min(a[1], b[1], c[1]) - .5)), 0); y1 = min(int(np.ceil(max(a[1], b[1], c[1]) + .5)), high - 1)
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                px = x + .5; py = y + .5
                k = ((b[0] - px) * (c[1] - py) - (b[1] - py) * (c[0] - px)) / area
                l = ((c[0] - px) * (a[1] - py) - (c[1] - py) * (a[0] - px)) / area
                m = 1 - k - l
                if k < 0 or l < 0 or m < 0:
                    continue
                z = k * a[2] + l * b[2] + m * c[2]
                if z <= depth[y, x]:
                    continue
                u = k * uv[t, 0, 0] + l * uv[t, 1, 0] + m * uv[t, 2, 0]; v = k * uv[t, 0, 1] + l * uv[t, 1, 1] + m * uv[t, 2, 1]
                i = min(int((u - np.floor(u)) * tw), tw - 1); j = min(int((v - np.floor(v)) * th), th - 1)
                if texture[j, i, 3] < cut:
                    continue
                depth[y, x] = z; s = k * shade[t, 0] + l * shade[t, 1] + m * shade[t, 2]
                for q in range(3):
                    color[y, x, q] = texture[j, i, q] * s
                    normals[y, x, q] = k * normal[t, 0, q] + l * normal[t, 1, q] + m * normal[t, 2, q]


def spread(color, normal, alpha):
    """Fills the empty pixels from their neighbours: far mips and bilinear samples then have no dark rim."""
    color, normal, weight = color * alpha[..., None], normal * alpha[..., None], alpha.copy()
    levels = [(color, normal, weight)]
    while min(levels[-1][2].shape) > 1:
        halve = lambda a: (a[0::2, 0::2] + a[1::2, 0::2] + a[0::2, 1::2] + a[1::2, 1::2]) / 4
        levels.append(tuple(halve(a) for a in levels[-1]))
    c, n, w = levels[-1]
    c, n = c / np.maximum(w, 1e-6)[..., None], n / np.maximum(w, 1e-6)[..., None]
    for color, normal, weight in reversed(levels[:-1]):
        double = lambda a: a.repeat(2, 0).repeat(2, 1)
        up = np.clip(1 - weight * 4, 0, 1)[..., None]; full = np.maximum(weight, 1e-6)[..., None]
        c = double(c) * up + color / full * (1 - up); n = double(n) * up + normal / full * (1 - up)
    return c, n


def snapshot(size, corner, uv, normal, shade, layers, sample=2, fill=True):
    """One picture: linear colour, normal and coverage. layers: [(first, last, texture, cut)] triangle ranges."""
    wide, high = size[0] * sample, size[1] * sample
    color, normals = np.zeros((high, wide, 3)), np.zeros((high, wide, 3)); depth = np.full((high, wide), -1e9)
    corner = corner.copy(); corner[..., :2] *= sample
    for first, last, texture, cut in layers:
        draw(corner[first:last], uv[first:last], normal[first:last], shade[first:last], texture, cut, color, normals, depth)
    alpha = (depth > -1e8).astype(np.float64)
    shrink = lambda a: a.reshape(size[1], sample, size[0], sample, -1).mean((1, 3))
    cover = shrink(alpha)[..., 0]; full = np.maximum(cover, 1e-6)[..., None]
    c, n = shrink(color) / full, shrink(normals) / full
    if fill:
        c, n = spread(c, n, cover)
    return c, n / np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-6), cover


def save_maps(name, color, normal, alpha):
    TEXTURES.mkdir(parents=True, exist_ok=True)
    rgba = np.concatenate((encoded(color), alpha[..., None]), -1)
    Image.fromarray((rgba * 255 + .5).astype(np.uint8), "RGBA").save(TEXTURES / f"{name}_C.png")
    if normal is not None:
        Image.fromarray(((normal * .5 + .5) * 255 + .5).astype(np.uint8), "RGB").save(TEXTURES / f"{name}_N.png")


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-9)


class Crown:
    """Where a point lies in the crown: which way is out, and how deep it is."""

    def __init__(self, points, column):
        self.column = column
        if column:
            low, high = points[:, 2].min(), points[:, 2].max(); edges = np.linspace(low, high, 25)
            radius = np.hypot(points[:, 0], points[:, 1]); at = np.clip(np.searchsorted(edges, points[:, 2]) - 1, 0, 23)
            reach = np.array([np.percentile(radius[at == i], 96) if (at == i).sum() > 20 else .3 for i in range(24)])
            self.heights = (edges[1:] + edges[:-1]) / 2; self.reach = np.maximum(np.convolve(np.pad(reach, 1, "edge"), (.25, .5, .25), "valid"), .25)
        else:
            self.center = np.array((*np.median(points[:, :2], axis=0), np.percentile(points[:, 2], 35)))
            way = unit(points - self.center); far = np.linalg.norm(points - self.center, axis=1)
            golden = np.arange(200) + .5; pitch = np.arccos(1 - 2 * golden / 200); turn = np.pi * (1 + 5**.5) * golden
            self.ways = np.stack((np.cos(turn) * np.sin(pitch), np.sin(turn) * np.sin(pitch), np.cos(pitch)), 1)
            _, at = cKDTree(self.ways).query(way)
            self.far = np.array([np.percentile(far[at == i], 96) if (at == i).sum() > 10 else np.median(far) for i in range(200)])

    def out(self, p):
        if self.column:
            return unit(np.concatenate((unit(p[..., :2]), np.full((*p.shape[:-1], 1), .4)), -1))
        return unit(unit(p - self.center) + (0, 0, .55))           # the sky lights the side away from the sun as well

    def depth(self, p):
        """0 at the heart of the crown, 1 at its skin."""
        if self.column:
            return np.clip(np.hypot(p[..., 0], p[..., 1]) / np.interp(p[..., 2], self.heights, self.reach), 0, 1)
        away = p - self.center; _, at = cKDTree(self.ways).query(unit(away), k=3)
        return np.clip(np.linalg.norm(away, axis=-1) / self.far[at].mean(-1), 0, 1)

    def light(self, p):
        return .32 + .68 * self.depth(p)**1.3


def pieces_of(position, index):
    """Connected pieces: (count, piece of every triangle, faces of welded points)."""
    keys = np.round(position * 2e4).astype(np.int64) @ np.array((1, 1 << 21, 1 << 42))
    _, weld = np.unique(keys, return_inverse=True); faces = weld.ravel()[index]; n = weld.max() + 1
    edges = coo_matrix((np.ones(len(faces) * 2, np.int8), (np.r_[faces[:, 0], faces[:, 1]], np.r_[faces[:, 1], faces[:, 2]])), shape=(n, n))
    count, piece = connected_components(edges, False)
    return count, piece[faces[:, 0]], faces


def clumps(position, index, pieces, piece, count, seed):
    """Groups whole leaves (connected pieces) into count clumps. Returns the clump of every triangle."""
    middle = position[index].mean(1); size = np.bincount(piece, minlength=pieces)
    center = np.stack([np.bincount(piece, middle[:, i], pieces) for i in range(3)], 1) / np.maximum(size, 1)[:, None]
    rng = np.random.default_rng(seed); chosen = rng.choice(pieces, min(60000, pieces), replace=False, p=size / size.sum())
    means, _ = kmeans2(center[chosen], count, iter=18, minit="++", seed=rng)
    return cKDTree(means).query(center)[1][piece]


def frame_of(points, weight, crown):
    """Middle, the way outwards along the clump, sideways, and the face of a clump, with its half sizes."""
    m = np.average(points, 0, weight); d = points - m; cov = (d * weight[:, None]).T @ d / weight.sum()
    values, axes = np.linalg.eigh(cov); face = axes[:, 0]; out = crown.out(m[None])[0]
    if not crown.column:                                  # leaves of a round crown face outwards and up
        face = unit(face * .5 * np.sign(face @ out + 1e-9) + out * .7 + np.array((0, 0, .35)))
    face = face * (1 if face[2] >= 0 or not crown.column else -1)
    along = out - (out @ face) * face
    if np.linalg.norm(along) < .25:
        along = axes[:, 2] - (axes[:, 2] @ face) * face
    if not crown.column and along[2] < 0:
        along = -along
    along = unit(along); side = np.cross(face, along)
    local = d @ np.stack((side, along, face), 1); spans = []
    for i in range(3):
        order = np.argsort(local[:, i]); total = np.cumsum(weight[order]) / weight.sum()
        spans.append((local[order[np.searchsorted(total, .012)], i], local[order[min(np.searchsorted(total, .988), len(order) - 1)], i]))
    return m, side, along, face, np.array(spans), local


class Mesh:
    def __init__(self):
        self.parts = {}

    def add(self, material, position, normal, uv, color):
        self.parts.setdefault(material, []).append((position.reshape(-1, 3), unit(normal.reshape(-1, 3)), uv.reshape(-1, 2), color.reshape(-1, 4)))

    def corners(self, material):
        return [np.concatenate(a) for a in zip(*self.parts[material])]

    def triangles(self):
        return sum(len(p[0]) for part in self.parts.values() for p in part) // 3

    def save(self, path):
        """glTF: metres, y up. One primitive per material, equal corners shared."""
        blob, views, accessors, primitives = b"", [], [], []

        def put(array, target, kind, **more):
            nonlocal blob
            blob += b"\0" * (-len(blob) % 4); data = array.tobytes()
            views.append(dict(buffer=0, byteOffset=len(blob), byteLength=len(data), target=target)); blob += data
            code = {"<f4": 5126, "<u4": 5125, "|u1": 5121}[array.dtype.str]
            accessors.append(dict(bufferView=len(views) - 1, componentType=code, count=len(array), type=kind, **more)); return len(accessors) - 1

        for material in self.parts:
            p, n, uv, c = self.corners(material)
            row = np.concatenate((p, n, uv, c), 1).astype("<f4"); row, index = np.unique(np.round(row, 5), axis=0, return_inverse=True)
            p, n, uv, c = row[:, :3], row[:, 3:6], row[:, 6:8], row[:, 8:]
            p, n = (np.ascontiguousarray(np.stack((a[:, 0], a[:, 2], -a[:, 1]), 1).astype("<f4")) for a in (p, unit(n)))
            primitives.append(dict(attributes=dict(
                POSITION=put(p, 34962, "VEC3", min=p.min(0).tolist(), max=p.max(0).tolist()), NORMAL=put(n, 34962, "VEC3"),
                TEXCOORD_0=put(np.ascontiguousarray(uv), 34962, "VEC2"),
                COLOR_0=put((np.clip(c, 0, 1) * 255 + .5).astype("|u1"), 34962, "VEC4", normalized=True)),
                indices=put(index.ravel().astype("<u4"), 34963, "SCALAR"), material=len(primitives)))
        blob += b"\0" * (-len(blob) % 4)
        head = json.dumps(dict(asset=dict(version="2.0", generator="Rocks valley_trees.py"), scene=0, scenes=[dict(nodes=[0])],
                               nodes=[dict(mesh=0, name=path.stem)], meshes=[dict(name=path.stem, primitives=primitives)],
                               materials=[dict(name=m, doubleSided=m != "Bark") for m in self.parts], buffers=[dict(byteLength=len(blob))],
                               bufferViews=views, accessors=accessors)).encode()
        head += b" " * (-len(head) % 4); path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(struct.pack("<4sIIII", b"glTF", 2, 28 + len(head) + len(blob), len(head), 0x4E4F534A) + head +
                         struct.pack("<II", len(blob), 0x004E4942) + blob)


def card(mesh, crown, middle, side, along, face, spans, bend, tile, flip, steps, phase, face_share, height):
    """One picture on a bent grid. bend: the clump's own curve, face offset = b . (1, x, y, xx, xy, yy)."""
    nx, ny = steps; x = np.linspace(*spans[0], nx + 1); y = np.linspace(*spans[1], ny + 1); x, y = np.meshgrid(x, y)
    lift = np.clip(bend[0] + bend[1] * x + bend[2] * y + bend[3] * x * x + bend[4] * x * y + bend[5] * y * y, *spans[2]) if bend is not None else 0 * x
    p = middle + x[..., None] * side + y[..., None] * along + lift[..., None] * face
    s = (x - spans[0][0]) / (spans[0][1] - spans[0][0]); t = 1 - (y - spans[1][0]) / (spans[1][1] - spans[1][0])
    s = 1 - s if flip else s; edge = 2 / TILE                      # keeps bilinear samples inside the tile
    u = (tile % 4 + edge + s * (1 - 2 * edge)) / 4; v = (tile // 4 + edge + t * (1 - 2 * edge)) / (TILES // 4)
    n = unit(crown.out(p) * (1 - face_share) + face * face_share)
    sway = np.clip(crown.depth(p) * np.clip(p[..., 2] / height, 0, 1), 0, 1)
    c = np.stack((crown.light(p), sway, np.full_like(sway, phase), np.ones_like(sway)), -1); uv = np.stack((u, v), -1)
    quads = [((j, i), (j, i + 1), (j + 1, i + 1), (j + 1, i)) for j in range(ny) for i in range(nx)]
    order = [q for a, b, d, e in quads for q in (a, b, d, a, d, e)]; j, i = np.array(order).T
    mesh.add("Leaf", p[j, i], n[j, i], uv[j, i], c[j, i])


def bark(mesh, crown, thin, scale, height):
    if thin is None or not len(thin["position"]):
        return
    p, n, uv = thin["position"], thin["normal"], thin["uv"] * scale
    light = np.where(p[:, 2] < crown_low(crown), .85, np.minimum(crown.light(p), .8))
    sway = np.clip(p[:, 2] / height, 0, 1)**2 * .15
    mesh.add("Bark", p, n, uv, np.stack((light, sway, np.zeros(len(p)), np.ones(len(p))), 1))


def crown_low(crown):
    return crown.heights[0] if crown.column else crown.center[2] - crown.far.max() * .5


def thin_barks(jobs):
    """{name: (position, uv, index, target)} -> {name: arrays}. One Blender run for all."""
    folder = pathlib.Path(tempfile.mkdtemp(prefix="valley_bark_"))
    try:
        for name, (position, uv, index, target) in jobs.items():
            np.savez(folder / f"{name}.in.npz", position=position, uv=uv, index=index, target=target)
        subprocess.run([BLENDER, "-b", "--factory-startup", "--python-exit-code", "1", "-P", str(HERE / "valley_decimate.py"), "--", str(folder)],
                       check=True, stdout=subprocess.DEVNULL, creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
        return {name: dict(np.load(folder / f"{name}.out.npz")) for name in jobs}
    finally:
        shutil.rmtree(folder)


def plant(position):
    """The model stands on a disc of soil: everything low is drawn in to the trunk, and the lowest part goes down to the root."""
    ring = position[(position[:, 2] > .4) & (position[:, 2] < .7), :2]; center = np.median(ring, axis=0); p = position.copy()
    reach = np.percentile(np.linalg.norm(ring - center, axis=1), 97); low = p[:, 2] < .4
    away = p[low, :2] - center; far = np.linalg.norm(away, axis=1); limit = reach * (1 + .9 * np.clip(.4 - p[low, 2], 0, .3))
    p[low, :2] = center + away * (np.minimum(far, limit) / np.maximum(far, 1e-6))[:, None]; p[p[:, 2] < .12, 2] = -ROOT
    return p


def foot(position, cut, sides=10):
    """A new foot for a trunk whose lowest part was cut off with its disc of soil: from inside the trunk down to the root."""
    ring = position[(position[:, 2] > cut) & (position[:, 2] < cut + .25)]; center = ring[:, :2].mean(0); away = ring[:, :2] - center
    turn = np.linspace(0, 2 * np.pi, sides + 1); bins = np.round(np.arctan2(away[:, 1], away[:, 0]) % (2 * np.pi) / turn[1]).astype(int) % sides
    far = np.linalg.norm(away, axis=1); reach = np.array([np.percentile(far[bins == k], 85) if (bins == k).any() else np.median(far) for k in range(sides)]); reach = np.r_[reach, reach[0]]
    way = np.stack((np.cos(turn), np.sin(turn), np.zeros(sides + 1)), 1); rings = []
    for z, wide in ((cut + .2, .9), (cut, 1.02), (cut * .45, 1.22), (0., 1.6), (-ROOT, 1.9)):
        rings.append((np.concatenate((center + way[:, :2] * (reach * wide)[:, None], np.full((sides + 1, 1), z)), 1), unit(way + (0, 0, .25)), np.stack((np.linspace(0, 1, sides + 1), np.full(sides + 1, -z / 1.6)), 1)))
    corner = [(a, b) for (low, high) in zip(rings[1:], rings) for k in range(sides) for a, b in ((low, k), (low, k + 1), (high, k + 1), (low, k), (high, k + 1), (high, k))]
    return dict(zip(("position", "normal", "uv"), (np.array([a[i][k] for a, k in corner]) for i in range(3))))


def tubes(position, index, trunk, triangles, step, sides, thickest):
    """Branches again as thin tubes along their middle lines, the ones that carry most first, until `triangles` are used.

    The middle line: points of one branch with the same way (in steps) to its inner end form one ring."""
    _, piece, faces = pieces_of(position, index); piece = np.unique(piece, return_inverse=True)[1].ravel(); faces = np.unique(faces, return_inverse=True)[1].reshape(-1, 3); n = faces.max() + 1; point = np.zeros((n, 3)); point[faces] = position[index]
    edge = np.unique(np.sort(np.concatenate((faces[:, :2], faces[:, 1:], faces[:, ::2])), 1), axis=0); edge = edge[edge[:, 0] != edge[:, 1]]
    owner = np.empty(n, np.int64); owner[faces] = piece[:, None]
    gap, _ = cKDTree(trunk).query(point); order = np.lexsort((gap, owner)); start = order[np.unique(owner[order], return_index=True)[1]]
    length = np.linalg.norm(point[edge[:, 0]] - point[edge[:, 1]], axis=1) + 1e-6
    way = dijkstra(coo_matrix((length, edge.T), shape=(n, n)).tocsr(), False, start, min_only=True)
    level = np.round(way / step).astype(np.int64); same = level[edge[:, 0]] == level[edge[:, 1]]
    nodes, node = connected_components(coo_matrix((np.ones(same.sum(), np.int8), edge[same].T), shape=(n, n)), False)
    size = np.bincount(node); middle = np.stack([np.bincount(node, point[:, i]) for i in range(3)], 1) / size[:, None]
    rank = np.zeros(nodes, np.int64); rank[node] = level; parent = np.full(nodes, -1); link = node[edge[~same]]
    swap = rank[link[:, 0]] > rank[link[:, 1]]; link[swap] = link[swap][:, ::-1]; parent[link[:, 1]] = link[:, 0]
    top = middle.copy(); ends = parent < 0; tip = start[owner[np.unique(node, return_index=True)[1]]]; top[ends] = point[tip[ends]]
    # A ring's radius: how far its points are from the line to the ring before.
    before = np.where(ends, np.arange(nodes), parent); line = unit(top - top[before]); child = np.zeros((nodes, 3)); np.add.at(child, parent[~ends], line[~ends]); line[ends] = unit(child[ends])
    d = point - middle[node]; d -= (d * line[node]).sum(1)[:, None] * line[node]; radius = np.minimum(np.bincount(node, np.linalg.norm(d, axis=1)) / size, thickest)      # two branches in one ring look like a thick one
    span = np.where(ends, 0, np.linalg.norm(top - top[before], axis=1)); carry = span * np.maximum(radius, .004)
    for i in np.argsort(-rank):                           # what hangs on a ring counts for it: a kept tube is never cut off from the trunk
        if parent[i] >= 0:
            carry[parent[i]] += carry[i]; radius[parent[i]] = max(radius[parent[i]], min(radius[i], radius[parent[i]] * 1.5))
    # Pieces may stand on other pieces: those that carry little and start far from the trunk go last through their small sum.
    wanted = [i for i in np.argsort(-carry) if parent[i] >= 0][:triangles // (2 * sides)]
    turn = np.linspace(0, 2 * np.pi, sides + 1); out_p, out_n, out_uv = [], [], []; helper = np.array((.31, .17, .93))
    has_child = np.zeros(nodes, bool); has_child[parent[wanted]] = True

    def ring(i, r):
        a = unit(np.cross(line[i], helper)); b = np.cross(line[i], a); way_out = np.cos(turn)[:, None] * a + np.sin(turn)[:, None] * b
        return top[i] + way_out * r, way_out

    for i in wanted:
        r = max(radius[i], .006); (p0, n0), (p1, n1) = ring(parent[i], min(radius[parent[i]], r * 1.5) if radius[parent[i]] > 0 else r), ring(i, r if has_child[i] else r * .3)
        around = np.linspace(0, max(round(2 * np.pi * r / .8 * 2) / 2, .25), sides + 1); v0, v1 = rank[parent[i]] * step / .8, rank[i] * step / .8
        for k in range(sides):
            corner = ((p0, n0, k, v0), (p0, n0, k + 1, v0), (p1, n1, k + 1, v1), (p0, n0, k, v0), (p1, n1, k + 1, v1), (p1, n1, k, v1))
            out_p += [p[j] for p, _, j, _ in corner]; out_n += [q[j] for _, q, j, _ in corner]; out_uv += [(around[j], v) for _, _, j, v in corner]
    return dict(position=np.array(out_p), normal=np.array(out_n), uv=np.array(out_uv))


def build(kind, models, preview):
    setup = KINDS[kind]; folder = models / setup["model"]; maps = folder / "tex"; rng = np.random.default_rng(11)
    source = read_model(models, setup["model"]); trunk_name = setup.get("trunk_name", "trunk")
    bark_files = [(maps if isinstance(m, str) else models / m[0] / "tex") / f"{m if isinstance(m, str) else m[1]}.png" for m in setup["bark_maps"]]
    leaf_map = np.concatenate((linear(picture(maps / f"{setup['color']}.png", "RGB")), picture(maps / f"{setup['alpha']}.png", "L")[..., None]), -1)
    bark_map = np.concatenate((linear(picture(bark_files[0], "RGB")), np.ones((*picture(bark_files[0], "L").shape, 1))), -1)
    for file, suffix in zip(bark_files, ("C", "N")):
        TEXTURES.mkdir(parents=True, exist_ok=True); Image.open(file).convert("RGB").resize((1024, 1024), Image.LANCZOS).save(TEXTURES / f"T_{kind}_Bark_{suffix}.png")
    jobs, thin = {}, {}
    for variant in setup["variants"]:
        at = next(i for i, p in enumerate(source[variant]) if p[0] == trunk_name or trunk_name == "trunk" and p[0].startswith("trunk")); material, position, normal, uv, index = source[variant][at]
        index = index[np.unique(np.sort(pieces_of(position, index)[2], 1), axis=0, return_index=True)[1]]      # some trunks have every face twice
        if setup["branch"][0] == "rest":                  # the largest piece is the trunk
            piece = pieces_of(position, index)[1]; rest = piece != np.argmax(np.bincount(piece)); whole = ("branch", position, normal, uv, index[rest])
            source[variant].append(whole); index = index[~rest]
        if "soil" in setup:
            index = index[position[index][..., 2].min(1) > setup["soil"]]; base = foot(position[np.unique(index)], setup["soil"])
            thin[f"{variant}-foot-0"] = thin[f"{variant}-foot-1"] = base
            source[variant].append(("trunk_foot", base["position"], base["normal"], base["uv"], np.arange(len(base["position"])).reshape(-1, 3)))
        else:
            position = plant(position)
        source[variant][at] = (material, position, normal, uv, index); inner = position[index].mean(1)
        jobs[f"{variant}-trunk-0"] = (position, uv, index, setup["trunk"][0])
        if setup["branch"][0] == "rest":
            _, around, _, _, faces = whole
        else:
            _, around, _, _, faces = next(p for p in source[variant] if p[0].startswith(setup["branch"][0]))
        size = position[:, 2].max()
        for level, target in enumerate(setup["branch"][1:]):
            thin[f"{variant}-branch-{level}"] = tubes(around, faces, inner, target, size * (.03 if level == 0 else .075), 4 if level == 0 else 3, size * .007)
    # The middle trunk is made from the near one: straight from the model the folds of the foot use up its triangles.
    near = thin_barks(jobs)
    middle = thin_barks({name[:-1] + "1": (d["position"], d["uv"], np.arange(len(d["position"])).reshape(-1, 3), setup["trunk"][1]) for name, d in near.items()})
    for name, (position, _, index, _) in jobs.items():
        for d in (near[name], middle[name[:-1] + "1"]):
            top, full = d["position"][:, 2].max(), position[index][..., 2].max(); assert top > full * .93, f"{kind} {name}: the trunk ends at {top:.2f} m of {full:.2f} m"
    thin.update(near | middle); tiles = None; far_color, far_alpha, views = [], [], []
    for letter, variant in zip("ABC", setup["variants"]):
        leaf = next(p for p in source[variant] if setup["leaf"] in p[0]); _, position, normal, uv, index = leaf
        middle = position[index].mean(1); area = np.linalg.norm(np.cross(position[index[:, 1]] - position[index[:, 0]], position[index[:, 2]] - position[index[:, 0]]), axis=1) / 2
        crown = Crown(middle[rng.choice(len(middle), min(200000, len(middle)), replace=False)], setup["column"])
        height = position[:, 2].max(); meshes = []; pieces, piece, _ = pieces_of(position, index)
        for level, count in enumerate(setup["clumps"]):
            group = clumps(position, index, pieces, piece, count, 5 + level); order = np.argsort(group, kind="stable"); cuts = np.searchsorted(group[order], np.arange(count + 1))
            frames = []
            for g in range(count):
                t = order[cuts[g]:cuts[g + 1]]
                if len(t) < 12:
                    continue
                frames.append((t, *frame_of(middle[t], area[t] + 1e-9, crown)))
            mass = np.array([area[f[0]].sum() for f in frames]); frames = [f for f, a in zip(frames, mass) if a > np.median(mass) * (.12 if level == 0 else .3)]
            if not setup["column"]:                       # a clump whose branch was left out would hang in the air
                held = cKDTree(np.concatenate([thin[f"{variant}-{part}-{level}"]["position"] for part in ("trunk", "branch")])); before = len(frames)
                some = np.concatenate([f[0][rng.integers(0, len(f[0]), 120)] for f in frames]); crowd = cKDTree(middle[some])

                def loose(f):
                    if held.query(middle[f[0]])[0].min() < height * .045:
                        return False
                    own = middle[f[0][rng.integers(0, len(f[0]), 60)]]; far, near = crowd.query(own, 160); other = group[some[near]] != group[f[0][0]]
                    return np.where(other, far, far[:, -1:]).min() > height * .02

                frames = [f for f in frames if not loose(f)]; print(kind, letter, "level", level, "left out", before - len(frames), "of", before)
            if tiles is None:                             # the pictures: ordinary clumps of different outlines
                aspect = np.array([(f[5][1, 1] - f[5][1, 0]) / (f[5][0, 1] - f[5][0, 0]) for f in frames]); mass = np.array([area[f[0]].sum() / np.prod(f[5][:2, 1] - f[5][:2, 0]) for f in frames])
                good = np.flatnonzero((mass > np.percentile(mass, 45)) & (mass < np.percentile(mass, 92))); good = good[np.argsort(aspect[good])]
                chosen = good[np.linspace(len(good) * .06, len(good) * .94, TILES).astype(int)]; tiles = []; shots = []
                for g in chosen:
                    t, m, side, along, face, spans, local = frames[g]; axes = np.stack((side, along, face), 1)
                    # Whole leaves only: one that sticks out of the picture would end in a straight cut.
                    p = (position[index[t]] - m) @ axes; leaf_of = np.unique(piece[t], return_inverse=True)[1].ravel(); inside = np.ones(leaf_of.max() + 1, bool)
                    grown = (spans[:2] - spans[:2].mean(1, keepdims=True)) * 1.12 + spans[:2].mean(1, keepdims=True)
                    inside[leaf_of[((p[..., :2] < grown[:, 0]) | (p[..., :2] > grown[:, 1])).any((1, 2))]] = False; t, p = t[inside[leaf_of]], p[inside[leaf_of]]
                    spans = np.stack((p.min((0, 1)), p.max((0, 1))), 1); n = normal[index[t]] @ axes; n = unit(n * np.where(n[..., 2:] < 0, -1, 1)); n = unit((n - np.average(n.reshape(-1, 3), 0) * (1, 1, 0)) * (.6, .6, 1) + (0, 0, .4))
                    pad = 1.04; scale = [TILE / ((s[1] - s[0]) * pad) for s in spans[:2]]; center = spans.mean(1)
                    corner = np.stack(((p[..., 0] - center[0]) * scale[0] + TILE / 2, (center[1] - p[..., 1]) * scale[1] + TILE / 2, p[..., 2]), -1)
                    shade = .72 + .4 * np.clip((p[..., 2] - spans[2, 0]) / (spans[2, 1] - spans[2, 0]), 0, 1)
                    # DirectX normal map: green looks down the picture.
                    shots.append(snapshot((TILE, TILE), corner, uv[index[t]].astype(np.float64), np.stack((n[..., 0], -n[..., 1], n[..., 2]), -1), shade, [(0, len(t), leaf_map, .4)], 3))
                    tiles.append(aspect[g])
                join = lambda k: np.concatenate([np.concatenate([shots[r * 4 + c][k] for c in range(4)], 1) for r in range(TILES // 4)], 0)
                save_maps(f"T_{kind}_Leaf", join(0), join(1), join(2)); tiles = np.array(tiles)
            mesh = Mesh()
            for part in ("trunk", "foot", "branch"):
                bark(mesh, crown, thin.get(f"{variant}-{part}-{level}"), 1, height)
            for t, m, side, along, face, spans, local in frames:
                shape = (spans[1, 1] - spans[1, 0]) / (spans[0, 1] - spans[0, 0]); near = np.argsort(np.abs(np.log(tiles / shape)) + rng.uniform(0, .35, TILES))
                x, y, z = local.T; basis = np.stack((np.ones_like(x), x, y, x * x, x * y, y * y), 1); w = np.sqrt(area[t] + 1e-9)[:, None]
                bend = np.linalg.lstsq(basis * w, z * w[:, 0], rcond=None)[0]; grow = 1.06 if level == 0 else 1.14
                spans = spans.mean(1, keepdims=True) + (spans - spans.mean(1, keepdims=True)) * grow; phase = rng.random()
                card(mesh, crown, m, side, along, face, spans, bend, near[0], rng.random() < .5, (2, 2) if level == 0 else (1, 1), phase, .4 if level == 0 else .25, height)
                thick = (spans[2, 1] - spans[2, 0]) / (spans[0, 1] - spans[0, 0])
                if thick > .3:                            # a full clump needs a card across it as well
                    across = np.stack((spans[2], spans[1], spans[0] * .4))
                    card(mesh, crown, m, face, along, -side, across, None, near[1], rng.random() < .5, (1, 2) if level == 0 else (1, 1), phase, .15, height)
            mesh.save(OUT / f"SM_{kind}{letter}_{level}.glb"); meshes.append(mesh); print(kind, letter, "level", level, mesh.triangles(), "triangles", flush=True)
        # The whole tree from three sides.
        all_parts = [p for p in source[variant] if p[3] is not None]; leaves = [setup["leaf"] in p[0] for p in all_parts]
        corner = np.concatenate([p[1][p[4]] for p in all_parts]); turned = np.concatenate([p[2][p[4]] for p in all_parts]); st = np.concatenate([p[3][p[4]] for p in all_parts]).astype(np.float64)
        ends = np.cumsum([0, *(len(p[4]) for p in all_parts)]); layers = [(ends[i], ends[i + 1], leaf_map if leaves[i] else bark_map, .4 if leaves[i] else 0.) for i in range(len(all_parts))]
        light = crown.light(corner.reshape(-1, 3)).reshape(corner.shape[:2]); outward = crown.out(corner.reshape(-1, 3)).reshape(corner.shape)
        reach = np.hypot(corner[..., 0], corner[..., 1]).max() * 1.02; top = height * 1.01; far = Mesh()
        for view in range(FAR_VIEWS):
            angle = np.pi * view / FAR_VIEWS; right = np.array((np.cos(angle), np.sin(angle), 0)); toward = np.array((np.sin(angle), -np.cos(angle), 0)); up = np.array((0, 0, 1.))
            seen = np.stack((corner @ right * FAR_WIDTH / 2 / reach + FAR_WIDTH / 2, (top - corner[..., 2]) * FAR_HEIGHT / (top + ROOT), corner @ toward), -1)
            c, _, a = snapshot((FAR_WIDTH, FAR_HEIGHT), seen, st, outward, light, layers, 2)
            far_color.append(c); far_alpha.append(a)
            tile = len(far_color) - 1; columns = FAR_VIEWS * len(setup["variants"]); wide = 2**int(np.ceil(np.log2(columns)))
            p = np.array([right * x * reach + up * z for x, z in ((-1, top), (1, top), (1, -ROOT), (-1, top), (1, -ROOT), (-1, -ROOT))]); e = 1 / FAR_WIDTH
            q = np.array([((tile + (e if x < 0 else 1 - e)) / wide, 0 if z else 1) for x, z in ((-1, 1), (1, 1), (1, 0), (-1, 1), (1, 0), (-1, 0))])
            # Normals outwards and up, the same on both faces and along the line where the cards cross: no card stands out by its light.
            far.add("Far", p, np.array([unit(right * x * .8 + up * .9) for x in (-1, 1, 1, -1, 1, -1)]), q, np.tile((1, .1, .5, 1.), (6, 1)))
        far.save(OUT / f"SM_{kind}{letter}_2.glb"); meshes.append(far)
        spare = wide - len(far_color)
        if preview:
            views.append((preview / f"{kind}{letter}.png", (corner, st, turned, light, layers), meshes, reach, top))
    pad = [np.zeros_like(far_color[0])] * spare
    save_maps(f"T_{kind}_Far", np.concatenate(far_color + pad, 1), None, np.concatenate(far_alpha + [p[..., 0] for p in pad], 1))
    for view in views:
        compare(*view)


def compare(path, source, meshes, reach, top):
    """The model and the three meshes from the side and from above, with a plain light."""
    corner, uv, normal, light, layers = source; high = 900; k = high / top; wide = int(reach * 2 * k) // 2 * 2; rows = []
    sun = unit(np.array((.45, -.6, .66))); kind = path.stem[:-1]; textures = {}
    for part in ("Leaf", "Far"):
        file = TEXTURES / f"T_{kind}_{part}_C.png"
        if file.exists():
            rgba = picture(file, "RGBA"); textures[part] = np.concatenate((linear(rgba[..., :3]), rgba[..., 3:]), -1)
    textures["Bark"] = np.concatenate((linear(picture(TEXTURES / f"T_{kind}_Bark_C.png", "RGB")), np.ones((1024, 1024, 1))), -1)
    for pitch in (0., 50.):
        a = np.radians(pitch); toward = np.array((0, -np.cos(a), np.sin(a))); right = np.array((1., 0, 0)); up = np.cross(toward, right) * -1; up = up if up[2] > 0 else -up; row = []

        def look(corner, uv, normal, light, layers):
            shift = (np.array((0, 0, top / 2)) @ up)
            seen = np.stack((corner @ right * k + wide / 2, high / 2 - (corner @ up - shift) * k, corner @ toward), -1)
            c, n, alpha = snapshot((wide, high), seen, uv, normal, light, layers, 2, False)
            lit = .35 + .9 * np.clip(np.abs(n @ sun) * .6 + (n @ sun) * .4, 0, 1)
            row.append(encoded(c * lit[..., None] * 1.6) * alpha[..., None] + np.array((.62, .72, .82)) * (1 - alpha[..., None]))

        look(corner, uv, normal, light, layers)
        for mesh in meshes:
            parts = [(m, mesh.corners(m)) for m in mesh.parts if m in textures]
            if not parts:
                continue
            ends = np.cumsum([0, *(len(p[0]) // 3 for _, p in parts)])
            look(np.concatenate([p[0] for _, p in parts]).reshape(-1, 3, 3), np.concatenate([p[2] for _, p in parts]).reshape(-1, 3, 2).astype(np.float64), np.concatenate([p[1] for _, p in parts]).reshape(-1, 3, 3),
                 np.concatenate([p[3][:, 0] for _, p in parts]).reshape(-1, 3).copy(), [(ends[i], ends[i + 1], textures[m], .4 if m != "Bark" else 0.) for i, (m, _) in enumerate(parts)])
        rows.append(np.concatenate(row, 1))
    path.parent.mkdir(parents=True, exist_ok=True); w = min(r.shape[1] for r in rows)
    Image.fromarray((np.concatenate([r[:, :w] for r in rows], 0) * 255).astype(np.uint8)).save(path)


if __name__ == "__main__":
    options = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    options.add_argument("models", type=pathlib.Path); options.add_argument("--only"); options.add_argument("--preview", type=pathlib.Path)
    options = options.parse_args()
    for kind in KINDS:
        if options.only in (None, kind):
            build(kind, options.models, options.preview)
