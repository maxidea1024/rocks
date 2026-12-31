"""Flowers, ferns, reeds, bushes, stones and a fallen trunk of the valley from Poly Haven models (CC0). The reeds are made here.

One picture holds the maps of all small plants, so that one material draws them. Flowers stand together in patches; far patches are
cards with a picture from above and one from the side for every plant. Run valley_trees.py first: the bushes are crowns of its
small tree. Metres, z up; everything goes on under the ground a little.

    python valley_small.py <folder of the models> [--preview <file>]
"""
import argparse
import json
import pathlib
import struct

import numpy as np
from PIL import Image

import valley_trees as trees
from valley_trees import OUT, TEXTURES, Mesh, encoded, linear, picture, snapshot, spread, unit

SIDE = 1024                                             # one plant's maps in the shared picture, four in a row
CELL = 256                                              # one far picture, eight in a row
MAPS = ("flower_ursinia", "flower_gazania", "flower_heliophila", "purple", "grass_medium_02", "fern_02", "reed", "yellow")
# name: (model, variant, triangles kept, map, scale)
PLANTS = {
    "Ursinia": ("flower_ursinia", "a", 1500, "flower_ursinia", 1.9), "UrsiniaS": ("flower_ursinia", "c", 700, "flower_ursinia", 2.),
    "Yellow": ("flower_ursinia", "b", 900, "yellow", 1.9), "Gazania": ("flower_gazania", "h", 700, "flower_gazania", 1.8),
    "White": ("flower_heliophila", "medium", 1900, "flower_heliophila", 1.5), "Purple": ("flower_heliophila", "small", 1300, "purple", 2.),
    "Grass": ("grass_medium_02", "e", 650, "grass_medium_02", 1.5), "GrassS": ("grass_medium_02", "d", 600, "grass_medium_02", 1.4),
    "Fern": ("fern_02", "b", 1500, "fern_02", 1.35), "FernS": ("fern_02", "c", 1300, "fern_02", 1.2),
}
PATCHES = {
    "BloomA": ("Ursinia", "UrsiniaS", "UrsiniaS", "White", "Gazania", "Grass", "GrassS", "Grass"),
    "BloomB": ("Purple", "Purple", "Purple", "White", "Grass", "Yellow", "GrassS", "Grass"),
    "BloomC": ("White", "White", "Yellow", "Gazania", "Grass", "GrassS", "Purple", "Grass"),
    "FernA": ("Fern", "FernS", "GrassS"),
}
STONES = {"rock_moss_set_01": ("rock01", "rock03", "rock05"), "rock_moss_set_02": ("rock08", "rock10", "rock11")}


def placed(folder, name):
    """{variant: (position, normal, uv, index)} with the turn and scale of the node, which read_model leaves out."""
    scene = json.loads((folder / name / f"{name}.gltf").read_text(encoding="utf-8")); parts = trees.read_model(folder, name); result = {}
    for node in scene["nodes"]:
        if "mesh" not in node:
            continue
        key = node["name"].replace(name, "").replace("LOD0", "").strip("_"); _, p, n, uv, index = parts[key][0]
        x, y, z, w = node.get("rotation", (0, 0, 0, 1)); scale = np.array(node.get("scale", (1, 1, 1)))
        turn = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        back, forth = (lambda a: np.stack((a[:, 0], a[:, 2], -a[:, 1]), 1)), (lambda a: np.stack((a[:, 0], -a[:, 2], a[:, 1]), 1))
        result[key] = (forth((back(p) * scale) @ turn.T), forth(back(n) @ turn.T), uv.astype(np.float64), index)
    return result


def hue(color, low, high, target):
    """Turns the petals between two hues (0..1) to another colour and leaves the green alone."""
    top, bottom = color.max(-1), color.min(-1); strength = np.clip((color[..., 0] - color[..., 1]) * 3, 0, 1) if low else np.clip((bottom / np.maximum(top, 1e-4) - .62) * 5, 0, 1)
    return color * (1 - strength[..., None]) + top[..., None] * np.array(target) * strength[..., None]


def reed_map():
    """Left half: a blade, from straw at the foot to green. Right half: the brown head."""
    rng = np.random.default_rng(3); y = np.linspace(0, 1, SIDE)[:, None]; fibre = rng.normal(0, 1, (1, SIDE // 2)); fibre = (fibre + np.roll(fibre, 1, 1) + np.roll(fibre, 2, 1)) / 3
    slow = np.interp(np.linspace(0, 24, SIDE), np.arange(25), rng.normal(0, 1, 25))[:, None]
    green, straw, tip = np.array((.115, .175, .045)), np.array((.36, .29, .14)), np.array((.30, .25, .10)); foot = np.clip((y - .62) / .38, 0, 1)**1.5; end = np.clip((.16 - y) / .16, 0, 1)
    blade = green * (1 - foot[..., None]) * (1 - end[..., None]) + straw * foot[..., None] * (1 - end[..., None]) + tip * end[..., None]
    blade = blade * np.exp(.16 * fibre + .10 * slow)[..., None]
    grain = rng.normal(0, 1, (SIDE, SIDE // 2)); grain = (grain + np.roll(grain, 1, 0) + np.roll(grain, 1, 1) + np.roll(grain, 2, 0)) / 2
    head = np.array((.115, .05, .02)) * np.exp(.22 * grain)[..., None]
    color = np.concatenate((np.broadcast_to(blade, (SIDE, SIDE // 2, 3)), head), 1); return np.concatenate((color, np.ones((SIDE, SIDE, 1))), -1), np.tile((0., 0., 1.), (SIDE, SIDE, 1))


def shared_maps(folder):
    """{map: (linear colour with coverage, normal)} at SIDE pixels, and the shared pictures."""
    result = {}
    for name in MAPS:
        if name == "reed":
            result[name] = reed_map(); continue
        base = {"purple": "flower_heliophila", "yellow": "flower_ursinia"}.get(name, name); maps = folder / base / "tex"; file = lambda m: next(maps.glob(f"{m}.*"))
        size = lambda m, mode: np.asarray(Image.open(file(m)).convert(mode).resize((SIDE, SIDE), Image.LANCZOS), np.float32) / 255
        color = linear(size("Diffuse", "RGB")); alpha = size("Alpha", "L")
        if name == "purple":
            color = hue(color, False, None, (.42, .16, .85))
        if name == "yellow":
            color = hue(color, True, None, (1., .72, .10))
        normal = unit(size("nor_dx", "RGB") * 2 - 1); color, normal = spread(color, normal, (alpha > .5).astype(np.float64))
        result[name] = (np.concatenate((color, alpha[..., None]), -1), unit(normal))
    join = lambda k: np.concatenate([np.concatenate([result[m][k] for m in MAPS[r * 4:r * 4 + 4]], 1) for r in range(2)], 0)
    color = join(0); trees.save_maps("T_Small_Plants", color[..., :3], join(1), color[..., 3]); return result


def in_shared(uv, name):
    at = MAPS.index(name); edge = 1.5 / SIDE; uv = np.clip(uv, edge, 1 - edge); return (uv + (at % 4, at // 4)) / (4, 2)


def upright(p, n, uv, index_map, height, phase, out=.35):
    """Colours of a plant's corners, and normals half way to the sky: thin leaves light each other."""
    light = .42 + .58 * np.clip(p[..., 2] / max(height * .7, 1e-3), 0, 1); sway = np.clip(p[..., 2] / height, 0, 1)**1.5
    return p, unit(n * np.where(n[..., 2:] < 0, -1, 1) * out + (0, 0, .7)), in_shared(uv, index_map), np.stack((light, sway, np.full_like(light, phase), np.ones_like(light)), -1)


def turned(a, angle):
    c, s = np.cos(angle), np.sin(angle); return np.stack((a[..., 0] * c - a[..., 1] * s, a[..., 0] * s + a[..., 1] * c, a[..., 2]), -1)


class Far:
    """The far pictures, eight in a row."""

    def __init__(self):
        self.cells = []

    def add(self, corner, uv, texture, wide=1, high=1):
        """corner in pixels of the picture; returns its cell. wide, high: in cells (a big picture takes a block of four)."""
        color, _, alpha = snapshot((CELL * wide, CELL * high), corner, uv, np.tile((0., 0., 1.), (*corner.shape[:2], 1)), np.clip(corner[..., 2] * 0 + 1, 0, 1), [(0, len(corner), texture, .4)], 3)
        self.cells.append((color, alpha)); return len(self.cells) - 1

    def save(self, name, columns=8, rows=4):
        color, alpha = np.zeros((rows * CELL, columns * CELL, 3)), np.zeros((rows * CELL, columns * CELL))
        for i, (c, a) in enumerate(self.cells):
            y, x = i // columns * CELL, i % columns * CELL; color[y:y + CELL, x:x + CELL] = c; alpha[y:y + CELL, x:x + CELL] = a
        assert len(self.cells) <= columns * rows; trees.save_maps(name, color, None, alpha)

    @staticmethod
    def uv(cell, s, t):
        e = 1 / CELL; s, t = e + s * (1 - 2 * e), e + t * (1 - 2 * e); return np.stack(((cell % 8 + s) / 8, (cell // 8 + t) / 4), -1)


QUAD = np.array(((0., 0.), (1., 0.), (1., 1.), (0., 0.), (1., 1.), (0., 1.)))


def reeds(rng):
    """Blades and a few brown heads on stems, in a clump of about one metre."""
    parts = []
    def strip(foot, angle, height, width, lean, steps, u0, u1, taper):
        t = np.linspace(0, 1, steps + 1); way = np.array((np.cos(angle), np.sin(angle), 0)); side = np.array((-way[1], way[0], 0))
        line = foot + way * (lean * t**2.2)[:, None] + np.array((0, 0, 1.)) * (height * (t - .16 * lean / height * t**3))[:, None]; line[0, 2] = -.35
        half = width / 2 * (1 - t**taper * .92); left, right = line - side * half[:, None], line + side * half[:, None]
        for i in range(steps):
            p = np.array((left[i + 1], right[i + 1], right[i], left[i + 1], right[i], left[i])); v0, v1 = 1 - t[i + 1], 1 - t[i]
            parts.append((p, np.tile(unit(way * .6 + (0, 0, .5)), (6, 1)), np.array(((u0, v0), (u1, v0), (u1, v1), (u0, v0), (u1, v1), (u0, v1)))))
    for _ in range(46):
        r, a = .5 * rng.random()**.6, rng.random() * 2 * np.pi; foot = np.array((np.cos(a) * r, np.sin(a) * r, 0)); u = rng.uniform(.02, .38)
        strip(foot, a + rng.normal(0, .8), rng.uniform(1.1, 2.0), rng.uniform(.016, .028), rng.uniform(.1, .65), 5, u, u + .1, 3)
    for _ in range(7):
        r, a = .4 * rng.random()**.6, rng.random() * 2 * np.pi; foot = np.array((np.cos(a) * r, np.sin(a) * r, 0)); height = rng.uniform(1.5, 2.1); lean = rng.uniform(0, .12)
        for turn in (0, np.pi / 2):
            strip(foot, a + turn, height, .009, lean if turn == 0 else 0., 2, .2, .24, 9)
        top = foot + np.array((np.cos(a) * lean * .8, np.sin(a) * lean * .8, height * .9)); ring = np.linspace(0, 2 * np.pi, 7)
        for i in range(6):
            low = [top + (np.cos(q) * .013, np.sin(q) * .013, -.1) for q in ring[i:i + 2]]; high = [x + (0, 0, .17) for x in low]; n = [np.array((np.cos(q), np.sin(q), .3)) for q in ring[i:i + 2]]
            tip = top + (0, 0, .1); u = .55 + .4 * ring[i:i + 2] / (2 * np.pi)
            parts.append((np.array((high[0], high[1], low[1], high[0], low[1], low[0])), np.array((n[0], n[1], n[1], n[0], n[1], n[0])), np.array(((u[0], .1), (u[1], .1), (u[1], .9), (u[0], .1), (u[1], .9), (u[0], .9)))))
            parts.append((np.array((tip, high[1], high[0])), np.array((n[0], n[1], n[0])), np.array(((u[0], .05), (u[1], .1), (u[0], .1)))))
    return tuple(np.concatenate(a) for a in zip(*parts))


def read_glb(path):
    """{material: (position, normal, uv, colour)} by corner, z up, of a file Mesh.save wrote."""
    raw = path.read_bytes(); size = struct.unpack_from("<I", raw, 12)[0]; head = json.loads(raw[20:20 + size]); blob = raw[28 + size:]; result = {}
    def read(i):
        a = head["accessors"][i]; v = head["bufferViews"][a["bufferView"]]; kind = {5126: np.float32, 5125: np.uint32, 5121: np.uint8}[a["componentType"]]
        return np.frombuffer(blob, kind, a["count"] * {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]], v["byteOffset"]).reshape(a["count"], -1)
    for p in head["meshes"][0]["primitives"]:
        i = read(p["indices"]).ravel(); a = p["attributes"]; up = lambda x: np.stack((x[:, 0], -x[:, 2], x[:, 1]), 1).astype(np.float64)
        result[head["materials"][p["material"]]["name"]] = (up(read(a["POSITION"]))[i], up(read(a["NORMAL"]))[i], read(a["TEXCOORD_0"])[i].astype(np.float64), read(a["COLOR_0"])[i] / 255.)
    return result


def bushes():
    """The crown of the small tree, set on the ground: low, wide and full to its foot."""
    for level in (0, 1):
        p, n, uv, c = read_glb(OUT / f"SM_SmallA_{level}.glb")["Leaf"]; t = p.reshape(-1, 3, 3); keep = np.repeat(t[..., 2].mean(1) > 2.1, 3); p, n, uv, c = p[keep], n[keep], uv[keep], c[keep]
        low = np.percentile(p[:, 2], 1); center = np.median(p[:, :2], axis=0); height = p[:, 2].max() - low; q = (p - (*center, low)) * (.72, .72, .62) - (0, 0, .28)
        around = np.linalg.norm(q[:, :2], axis=1); q[:, 2] -= .32 * np.clip(around / 1.1, 0, 1)**2       # the rim comes down to the ground
        inner = turned(q, 2.1) * (.62, .62, .8); inner[:, 2] -= .12        # the crown is hollow: a smaller one fills it
        q, n, uv, c = np.concatenate((q, inner)), np.concatenate((n, turned(n, 2.1))), np.concatenate((uv, uv)), np.concatenate((c, c * (.75, 1, 1, 1)))
        c = c.copy(); c[:, 0] *= .55 + .45 * np.clip(q[:, 2] / .8, 0, 1); c[:, 1] = np.clip(q[:, 2] / (height * .62), 0, 1)
        mesh = Mesh(); mesh.add("Leaf", q, n, uv, c); mesh.save(OUT / f"SM_BushA_{level}.glb"); print("BushA", level, mesh.triangles(), "triangles,", q[:, 2].min().round(2), "..", q[:, 2].max().round(2))


def stones(folder):
    """Stones and the fallen trunk, thinned out: their normal map was made for the full shape and stays right."""
    jobs = {}
    for name, chosen in STONES.items():
        model = placed(folder, name)
        for key in chosen:
            p, _, uv, index = model[key]; jobs[f"{name}-{key}"] = (p, uv, index, 1400); jobs[f"{name}-{key}-1"] = (p, uv, index, 220)
    p, _, uv, index = placed(folder, "dead_tree_trunk_02")[""]; jobs["log"] = (p, uv, index, 2600); jobs["log-1"] = (p, uv, index, 300)
    done = trees.thin_barks(jobs)
    for number, name in enumerate(jobs):
        if name.endswith("-1"):
            continue
        letter = "ABCDEF"[number // 2] if name != "log" else ""; kind = "Log" if name == "log" else "Stone"
        for level in (0, 1):
            d = done[name + ("-1" if level else "")]; mesh = Mesh(); material = {"log": "Log"}.get(name, "Stone1" if "set_01" in name else "Stone2")
            mesh.add(material, d["position"], d["normal"], d["uv"], np.ones((len(d["position"]), 4))); mesh.save(OUT / f"SM_{kind}{letter}_{level}.glb")
        print(kind + letter, name, *(len(done[name + e]["position"]) // 3 for e in ("", "-1")), "triangles")
    for name, out in (("rock_moss_set_01", "T_Stone1"), ("rock_moss_set_02", "T_Stone2"), ("dead_tree_trunk_02", "T_Log")):
        maps = folder / name / "textures"; Image.open(next(maps.glob("*_diff_*"))).convert("RGB").save(TEXTURES / f"{out}_C.png")
        n = np.asarray(Image.open(next(maps.glob("*_nor_gl_*"))).convert("RGB")).copy(); n[..., 1] = 255 - n[..., 1]; Image.fromarray(n).save(TEXTURES / f"{out}_N.png")      # OpenGL to DirectX


def plants(folder):
    maps = shared_maps(folder); models = {}; jobs, source, far, cells = {}, {}, Far(), {}
    for name, (model, variant, target, _, scale) in PLANTS.items():
        if model not in models:
            models[model] = placed(folder, model)
        p, n, uv, index = models[model][variant]; assert uv.min() > -.01 and uv.max() < 1.01, (name, uv.min(0), uv.max(0))
        p = p * scale; source[name] = (p, uv, index); jobs[name] = (p, uv, index, target)
    done = trees.thin_barks(jobs)
    for name, (p, uv, index) in source.items():           # from above and from the side
        reach = np.abs(p[:, :2]).max() * 1.02; top = p[:, 2].max() * 1.02; c = p[index]; texture = maps[PLANTS[name][3]][0]; k = CELL / 2 / reach
        above = np.stack((c[..., 0] * k + CELL / 2, CELL / 2 - c[..., 1] * k, c[..., 2]), -1); side = np.stack((c[..., 0] * k + CELL / 2, (top - c[..., 2]) * CELL / (top + .03), -c[..., 1]), -1)
        cells[name] = (far.add(above, uv[index], texture), far.add(side, uv[index], texture), reach, top)
    for number, (patch, members) in enumerate(PATCHES.items()):
        rng = np.random.default_rng(40 + number); mesh, cards = Mesh(), Mesh(); spots = []
        while len(spots) < len(members):                  # apart from each other, at most a metre from the middle
            spot = rng.uniform(-.85, .85, 2)
            if np.hypot(*spot) < .85 and all(np.hypot(*(spot - s)) > .36 for s in spots):
                spots.append(spot)
        for name, spot in zip(members, spots):
            d = done[name]; angle, size, phase = rng.random() * 2 * np.pi, rng.uniform(.85, 1.2), rng.random(); p, n = turned(d["position"], angle) * size, turned(d["normal"], angle)
            height = p[:, 2].max(); p, n, uv, c = upright(p, n, d["uv"], PLANTS[name][3], height, phase); p = p + (*spot, -.02); mesh.add("Small", p, n, uv, c)
            above, side, reach, top = cells[name]; reach, top = reach * size, top * size
            for cell, frame in ((above, None), (side, 0), (side, np.pi / 2)):
                s, t = QUAD.T
                q = np.stack(((s * 2 - 1) * reach, (1 - 2 * t) * reach, np.full(6, top * .45)), 1) if frame is None else turned(np.stack(((s * 2 - 1) * reach, np.zeros(6), top - t * (top + .03)), 1), frame)
                cards.add("SmallFar", turned(q, angle) + (*spot, -.02), np.tile((0., 0., 1.), (6, 1)), far.uv(cell, s, t), np.stack((np.full(6, .9), np.clip(q[:, 2] / top, 0, 1), np.full(6, phase), np.full(6, float(frame is not None))), 1))      # alpha 0: lies flat
        mesh.save(OUT / f"SM_{patch}_0.glb"); cards.save(OUT / f"SM_{patch}_1.glb"); print(patch, mesh.triangles(), cards.triangles(), "triangles")
    for letter in "AB":
        rng = np.random.default_rng(7 + ord(letter)); p, n, uv = reeds(rng); mesh, cards = Mesh(), Mesh(); height = p[:, 2].max()
        mesh.add("Small", p, n, in_shared(uv, "reed"), np.stack((.45 + .55 * np.clip(p[:, 2] / 1., 0, 1), np.clip(p[:, 2] / height, 0, 1)**1.6, np.zeros(len(p)) + .3, np.ones(len(p))), 1))
        reach = np.abs(p[:, :2]).max() * 1.02
        for turn in range(3):
            angle = np.pi * turn / 3; c = turned(p, -angle).reshape(-1, 3, 3); k = CELL / 2 / reach
            cell = far.add(np.stack((c[..., 0] * k + CELL / 2, (height * 1.01 - c[..., 2]) * CELL / (height * 1.01 + .35), -c[..., 1]), -1), uv.reshape(-1, 3, 2), maps["reed"][0]); s, t = QUAD.T
            q = np.stack(((s * 2 - 1) * reach, np.zeros(6), height * 1.01 - t * (height * 1.01 + .35)), 1)
            cards.add("SmallFar", turned(q, angle), np.tile((0., 0., 1.), (6, 1)), far.uv(cell, s, t), np.stack((np.full(6, .72), np.clip(q[:, 2] / height, 0, 1), np.full(6, .3), np.ones(6)), 1))
        mesh.save(OUT / f"SM_Reed{letter}_0.glb"); cards.save(OUT / f"SM_Reed{letter}_1.glb"); print("Reed" + letter, mesh.triangles(), cards.triangles(), "triangles")
    far.save("T_Small_Far_Plants")


def show(path):
    """Every mesh from the side and from above, with a plain light."""
    load = lambda n: (lambda a: np.concatenate((linear(a[..., :3]), a[..., 3:]), -1))(picture(TEXTURES / f"{n}_C.png", "RGBA"))
    maps = dict(Small=load("T_Small_Plants"), SmallFar=load("T_Small_Far_Plants"), Leaf=load("T_Small_Leaf"), Stone1=load("T_Stone1"), Stone2=load("T_Stone2"), Log=load("T_Log")); images = []
    for name in ("BloomA", "BloomB", "BloomC", "FernA", "ReedA", "BushA", "StoneA", "StoneB", "StoneC", "StoneD", "StoneE", "StoneF", "Log"):
        column = []
        for level in (0, 1):
            (material, (p, n, uv, c)), = read_glb(OUT / f"SM_{name}_{level}.glb").items(); low, high = p.min(0), p.max(0); middle = (low + high) / 2; k = 300 * .94 / max(high[0] - low[0], high[1] - low[1], high[2] - low[2])
            for pitch in (12, 65):
                a = np.radians(pitch); to, up = np.array((0, -np.cos(a), np.sin(a))), np.array((0, np.sin(a), np.cos(a)))
                seen = np.stack((p[:, 0] * k - middle[0] * k + 150, 150 - ((p - middle) @ up) * k, p @ to), -1).reshape(-1, 3, 3)
                color, normal, alpha = snapshot((300, 300), seen, uv.reshape(-1, 3, 2), n.reshape(-1, 3, 3), c[:, 0].reshape(-1, 3).copy(), [(0, len(seen), maps[material], .4)], 2, False)
                light = .35 + .9 * np.clip(normal @ unit(np.array((.45, -.6, .66))), 0, 1); column.append(encoded(color * light[..., None] * 1.6) * alpha[..., None] + .72 * (1 - alpha[..., None]))
        images.append(np.concatenate(column, 0))
    half = 7; images += [np.ones_like(images[0])] * (2 * half - len(images))
    Image.fromarray((np.concatenate([np.concatenate(images[:half], 1), np.concatenate(images[half:], 1)], 0) * 255).astype(np.uint8)).save(path)


if __name__ == "__main__":
    options = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    options.add_argument("models", type=pathlib.Path); options.add_argument("--preview", type=pathlib.Path); options = options.parse_args()
    bushes(); stones(options.models); plants(options.models)
    if options.preview:
        show(options.preview)
