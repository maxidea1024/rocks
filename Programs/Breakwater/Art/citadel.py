"""The Vale of Rowan. Standalone Blender asset authoring, in metres (+Y north)."""

import json
import struct
import random
import sys
from math import cos, hypot, pi, sin, sqrt, tau
from pathlib import Path

import bmesh
import bpy
import numpy as np
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
from station import OUTPUT, export, material
from citadel_maps import HEIGHTS

rng = random.Random(1327)
rand = rng.uniform
choice = rng.choice
scales = {}


MAPS = OUTPUT / "Rowan"


def pixels(image):
    rgba = np.empty(image.size[0] * image.size[1] * 4, np.float32)
    image.pixels.foreach_get(rgba)
    return rgba.reshape(image.size[1], image.size[0], 4)


def texture(mat, channel, img):
    tree = mat.node_tree
    shader = tree.nodes.get("Principled BSDF")
    tex = tree.nodes.new("ShaderNodeTexImage")
    tex.image = img
    output = tex.outputs["Color"]
    if channel == "Normal":
        bump = tree.nodes.new("ShaderNodeNormalMap")
        tree.links.new(output, bump.inputs["Color"])
        output = bump.outputs["Normal"]
    tree.links.new(output, shader.inputs[channel])
    return tex


def packed(name, rgb, alpha=None):
    h, w = rgb.shape[:2]
    img = bpy.data.images.new(name, w, h, alpha=alpha is not None)
    rgba = np.ones((h, w, 4), np.float32)
    rgba[:, :, :3] = np.clip(1.055 * np.maximum(rgb, 0) ** (1 / 2.4) - 0.055, 0, 1)
    if alpha is not None:
        rgba[:, :, 3] = alpha
    img.pixels.foreach_set(rgba.ravel())
    img.pack()
    return img


relief_materials = set()


def mapped(asset, name, size, tint):
    mat = material(name, (1, 1, 1), 0.85)
    scales[mat] = size
    for key, channel in (("Diffuse", "Base Color"), ("Rough", "Roughness"), ("nor_gl", "Normal")):
        img = bpy.data.images.load(str(MAPS / (asset + "_" + key + ".jpg")), check_existing=True)
        if key == "Diffuse":
            height = None
            if asset in HEIGHTS:
                relief_materials.add(name)
                source = bpy.data.images.load(
                    str(MAPS / (asset + "_Displacement.jpg")), check_existing=True
                )
                source.colorspace_settings.name = "Non-Color"
                height = pixels(source)[:, :, 0]
                low, high = np.percentile(height, [2, 98])
                amount = 0.41 if asset in ("weathered_brown_planks", "roof_slates_02") else 0.87
                height = 0.5 + amount * (
                    np.clip((height - low) / max(high - low, 0.001), 0, 1) - 0.5
                )
            img = packed(name + " Albedo", pixels(img)[:, :, :3] * np.array(tint), height)
        else:
            img.colorspace_settings.name = "Non-Color"
        tex = texture(mat, channel, img)
        if channel == "Base Color" and name in relief_materials:
            mat.node_tree.links.new(
                tex.outputs["Alpha"], mat.node_tree.nodes.get("Principled BSDF").inputs["Alpha"]
            )
    return mat


def surface(name, rgb, rough, size, kind="grain", metal=0, res=512):
    """주기적인 높이장에서 색, 거칠기와 접선 공간 법선을 함께 만든다."""
    mat = material(name, rgb, rough, metal)
    scales[mat] = size
    tree = mat.node_tree
    shader = tree.nodes.get("Principled BSDF")
    r = np.random.default_rng(sum(map(ord, name)))
    y, x = np.mgrid[:res, :res].astype(float) / res

    def noise(w, h=None):
        h = h or w
        grid = r.standard_normal((h, w))
        i, j = (x * w).astype(int), (y * h).astype(int)
        u, v = x * w - i, y * h - j
        u, v = u * u * (3 - 2 * u), v * v * (3 - 2 * v)
        a = (1 - u) * grid[j, i] + u * grid[j, (i + 1) % w]
        b = (1 - u) * grid[(j + 1) % h, i] + u * grid[(j + 1) % h, (i + 1) % w]
        return a * (1 - v) + b * v

    grain = noise(45) * 0.45 + noise(130) * 0.28 + noise(256) * 0.18 + noise(12) * 0.42
    tint = 0.14 * grain + 0.085 * noise(4)
    relief = 0.07 * grain
    variation = 0.05 * grain
    if kind == "fur":
        hair = noise(230, 24) * 0.29 + noise(127, 9) * 0.15
        tint += 0.23 * hair
        relief += 0.095 * hair
    elif kind == "oak":
        rings = np.sin(tau * (x * 37 + noise(6, 3) * 0.48 + noise(22, 3) * 0.15))
        tint += 0.17 * noise(96, 5) + 0.1 * rings
        relief += 0.08 * rings + 0.05 * noise(150, 5)
    elif kind == "grass":
        strata = noise(7, 22) + 0.4 * noise(24, 55)
        tint += 0.17 * strata + 0.08 * noise(80)
        relief += 0.38 * strata + 0.17 * noise(72)
    elif kind == "water":
        wave = noise(8, 36) * 0.46 + noise(20, 90) * 0.13 + noise(33, 150) * 0.04
        relief = wave * 0.18
        tint = 0.17 * wave
        variation = wave * 0.035
    elif kind == "brocade":
        # 붉은 깃발의 금빛 테두리와 마름모 문장.
        d = abs(x - 0.5) + abs(y - 0.5) * 1.5
        band = (abs(d - 0.26) < 0.042) | (d < 0.08) | (abs(abs(y - 0.5) - 0.427) < 0.021)
    colour = np.maximum(0.12, 1 + tint[..., None]) * np.array(rgb)
    if kind == "brocade":
        colour[band] = (0.93, 0.55, 0.11)
    if kind == "notice":
        border = (abs(abs(x - 0.5) - 0.445) < 0.006) | (abs(abs(y - 0.5) - 0.456) < 0.006)
        text = (
            (abs(x - 0.5) < 0.34 + noise(1, 16) * 0.04)
            & (abs(y - 0.5) < 0.284)
            & ((y * 24) % 1 < 0.42)
            & (noise(96, 26) > -0.5)
        )
        colour[border | text | ((abs(x - 0.5) < 0.25) & (abs(y - 0.86) < 0.021))] *= 0.17
        colour[(x - 0.74) ** 2 + (y - 0.141) ** 2 < 0.004] = (0.27, 0.009, 0.007)
    dx = np.roll(relief, 1, 1) - np.roll(relief, -1, 1)
    dy = np.roll(relief, 1, 0) - np.roll(relief, -1, 0)
    n = np.stack((dx, dy, np.ones_like(dx)), axis=2)
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    for channel, pixels in (
        ("Base Color", colour),
        ("Roughness", np.clip(rough + variation, 0.048, 0.98)[..., None]),
        ("Normal", n * 0.5 + 0.5),
    ):
        image = bpy.data.images.new(name + "_" + channel, res, res, alpha=False)
        rgba = np.ones((res, res, 4), np.float32)
        if channel == "Base Color":
            rgba[:, :, :3] = np.clip(1.055 * pixels ** (1 / 2.4) - 0.055, 0, 1)
        else:
            image.colorspace_settings.name = "Non-Color"
            rgba[:, :, :3] = pixels
        image.pixels.foreach_set(rgba.ravel())
        image.pack()
        tex = tree.nodes.new("ShaderNodeTexImage")
        tex.image = image
        out = tex.outputs["Color"]
        if channel == "Normal":
            bump = tree.nodes.new("ShaderNodeNormalMap")
            tree.links.new(out, bump.inputs["Color"])
            out = bump.outputs["Normal"]
        tree.links.new(out, shader.inputs[channel])
    return mat


stone = mapped("old_stone_wall_02", "Limestone", 3.6, (0.375, 0.482, 0.58))
damp = mapped("mossy_stone_wall", "RiverMasonry", 3.5, (0.81, 0.89, 0.86))
ashlar = mapped("stone_wall_02", "CarvedStone", 2.15, (0.94, 1.04, 1.15))
trim = mapped("castle_brick_02_white", "Quoins", 3.45, (0.41, 0.5, 0.62))
slate = mapped("roof_slates_02", "BlueSlate", 2.7, (0.064, 0.113, 0.174))
red = mapped("red_slate_roof_tiles_01", "Kiln", 3.1, (0.21, 0.116, 0.091))
wood = mapped("medieval_wood", "CharredOak", 3.35, (0.34, 0.27, 0.218))
cedar = mapped("medieval_wood", "Larch", 2.45, (0.84, 0.61, 0.39))
ivory = mapped("rough_plaster_03", "Lime", 3, (0.78, 0.8, 0.79))
ochre = mapped("rough_plaster_03", "Clay", 4, (1.16, 0.69, 0.43))
shadow = surface("Recess", (0.011, 0.014, 0.019), 0.76, 2)
brass = surface("Gilt", (0.85, 0.47, 0.122), 0.29, 1, metal=0.79)
banner = surface("Standard", (0.55, 0.012, 0.022), 0.72, 1, "brocade")
glow = surface("Lantern", (1, 0.51, 0.083), 0.22, 1)
lamp = glow.node_tree.nodes.get("Principled BSDF")
lamp.inputs["Emission Color"].default_value = (1, 0.31, 0.038, 1)
lamp.inputs["Emission Strength"].default_value = 290
rock = mapped("rock_face_03", "Granite", 2.58, (0.31, 0.416, 0.477))
moss = mapped("grass_ground", "Heath", 1.62, (0.70, 0.92, 0.48))
moor = mapped("aerial_grass_rock", "Moor", 28, (0.13, 0.22, 0.196))
gold = surface("Birch", (0.76, 0.319, 0.026), 0.72, 2, "grass")
rust = surface("Rowan", (0.447, 0.067, 0.018), 0.74, 2, "grass")
water = surface("River", (0.013, 0.095, 0.118), 0.123, 8, "water", 0.27, 1024)
road = mapped("grassy_cobblestone", "Setts", 1.74, (0.53, 0.59, 0.66))
coat = surface("Fallow", (0.175, 0.074, 0.036), 0.83, 0.43, "fur")


leaf = material("SilverFir", (1, 1, 1), 0.86)
scales[leaf] = 1
twig = pixels(bpy.data.images.load(str(MAPS / "fir_tree_01_twig_diff.jpg")))
mask = bpy.data.images.load(str(MAPS / "fir_tree_01_twig_alpha.jpg"))
mask.colorspace_settings.name = "Non-Color"
needle = texture(
    leaf, "Base Color", packed("Fronds", twig[:, :, :3] * (0.43, 0.62, 0.58), pixels(mask)[:, :, 0])
)
leaf.node_tree.links.new(
    needle.outputs["Alpha"], leaf.node_tree.nodes.get("Principled BSDF").inputs["Alpha"]
)


sedge = material("Sedge", (1, 1, 1), 0.72)
scales[sedge] = 1
blades = pixels(bpy.data.images.load(str(MAPS / "shrub_02_Diffuse.jpg")))
alpha = bpy.data.images.load(str(MAPS / "shrub_02_Alpha.jpg"))
alpha.colorspace_settings.name = "Non-Color"
blade = texture(
    sedge,
    "Base Color",
    packed("Rush", blades[:, :, :3] * (0.213, 0.335, 0.137), pixels(alpha)[:, :, 0]),
)
sedge.node_tree.links.new(
    blade.outputs["Alpha"], sedge.node_tree.nodes.get("Principled BSDF").inputs["Alpha"]
)
normal = bpy.data.images.load(str(MAPS / "shrub_02_nor_gl.jpg"))
normal.colorspace_settings.name = "Non-Color"
texture(sedge, "Normal", normal)


class Mesh:
    def __init__(self, name):
        self.name = name
        self.vertices, self.faces, self.slots, self.mats = [], [], [], []
        self.uv, self.smooth = {}, []
        self.wind = {}

    def points(self, pts):
        n = len(self.vertices)
        self.vertices.extend(pts)
        return list(range(n, len(self.vertices)))

    def face(self, indices, mat, uv=None, smooth=False):
        if uv is not None:
            self.uv[len(self.faces)] = uv
        if smooth:
            self.smooth.append(len(self.faces))
        if mat not in self.mats:
            self.mats.append(mat)
        self.faces.append(indices)
        self.slots.append(self.mats.index(mat))

    def finish(self):
        data = bpy.data.meshes.new(self.name)
        data.from_pydata(self.vertices, [], self.faces)
        for mat in self.mats:
            data.materials.append(mat)
        data.polygons.foreach_set("material_index", np.array(self.slots, np.int32))
        data.update()
        assert not data.validate(), self.name
        for i in self.smooth:
            data.polygons[i].use_smooth = True
        uv = data.uv_layers.new()
        for f in data.polygons:
            if f.index in self.uv:
                for j, pair in zip(f.loop_indices, self.uv[f.index]):
                    uv.data[j].uv = pair
                continue
            axis = max(range(3), key=lambda a: abs(f.normal[a]))
            a, b = ((1, 2), (0, 2), (0, 1))[axis]
            s = scales[self.mats[f.material_index]]
            for j in f.loop_indices:
                p = self.vertices[data.loops[j].vertex_index]
                uv.data[j].uv = (p[a] / s, p[b] / s)
        if self.wind:
            # UV1의 U는 바람 가중치, V는 월드 위치에 따른 파동 위상이다.
            wind = data.uv_layers.new(name="Sway", do_init=False)
            weights = np.zeros((len(self.vertices), 2), dtype=np.float32)
            weights[:, 1] = 1
            for i, w in self.wind.items():
                x, y, z = self.vertices[i]
                weights[i] = (w, 1 - (0.12 * x + 0.047 * y + 0.082 * z))
            loops = np.empty(len(data.loops), np.int32)
            data.loops.foreach_get("vertex_index", loops)
            wind.data.foreach_set("uv", weights[loops].ravel())
            data.uv_layers.active_index = 0
        obj = bpy.data.objects.new(self.name, data)
        bpy.context.scene.collection.objects.link(obj)
        print("Built", self.name, len(self.faces), flush=True)


def block(x, y, z, w, d, h, m, a=0):
    e, f = cos(a) * w / 2, sin(a) * w / 2
    u, v = -sin(a) * d / 2, cos(a) * d / 2
    ring = [
        (x + i * e + j * u, y + i * f + j * v, z - h / 2)
        for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))
    ]
    prism(ring, (0, 0, h), m)
    if m in (wood, cedar, boards):
        # 각 면의 긴 변을 따라 결을 잡는다. 판재는 가로결, 참나무는 세로결이다.
        for index in range(len(g.faces) - 6, len(g.faces)):
            coords = [g.vertices[j] for j in g.faces[index]]
            p, q, t = (Vector(coords[j]) for j in (0, 1, 3))
            along, across = (q - p).length, (t - p).length
            if (along > across) == (m == boards):
                uv = [(0, 0), (along, 0), (along, across), (0, across)]
            else:
                uv = [(0, 0), (0, along), (across, along), (across, 0)]
            g.uv[index] = [(i / scales[m] + x * 0.163, j / scales[m] + z * 0.157) for i, j in uv]


def prism(ring, delta, m, open_base=False):
    a, b, c = map(Vector, ring[:3])
    if (b - a).cross(c - a).dot(Vector(delta)) < 0:
        ring = ring[::-1]
    n = len(ring)
    low = g.points(ring)
    high = g.points([(x + delta[0], y + delta[1], z + delta[2]) for x, y, z in ring])
    g.face(low[::-1], m)
    g.face(high, m)
    for i in range(n):
        if open_base and ring[i - 1][2] == ring[i][2]:
            continue
        g.face([low[i - 1], low[i], high[i], high[i - 1]], m)


def beam(p, q, r, m, n=5, r2=None, caps=True):
    a, b = Vector(p), Vector(q)
    t = (b - a).normalized()
    u = t.orthogonal().normalized()
    v = t.cross(u)
    dirs = [u * cos(tau * i / n) + v * sin(tau * i / n) for i in range(n)]
    lo, hi = [
        g.points([tuple(c + axis * s) for axis in dirs])
        for c, s in ((a, r), (b, r if r2 is None else r2))
    ]
    if caps:
        for j in range(1, n - 1):
            g.face([lo[0], lo[j + 1], lo[j]], m)
            g.face([hi[0], hi[j], hi[j + 1]], m)
    for j in range(n):
        coords = None
        if m in (wood, cedar, boards):
            d = (b - a).length / scales[m]
            u = j * 0.0625
            coords = [(u, 0), (u + 0.0625, 0), (u + 0.0625, d), (u, d)]
            if m == boards:
                coords = [(v, t) for t, v in coords]
        g.face([lo[j - 1], lo[j], hi[j], hi[j - 1]], m, coords)


def lathe(x, y, levels, m, n=24, smooth=True):
    # 원주 이음매에서 타일이 정수 번 반복되도록 맞춘다.
    s = scales[m]
    repeat = max(1, round(max(r for z, r in levels) * tau / s))
    rings = [
        g.points([(x + r * cos(tau * j / n), y + r * sin(tau * j / n), z) for j in range(n)])
        for z, r in levels
    ]
    for i in range(1, len(rings)):
        lo, hi = rings[i - 1 : i + 1]
        for j in range(n):
            a, b = j * repeat / n, (j + 1) * repeat / n
            c, d = levels[i - 1][0] / s, levels[i][0] / s
            k = (j + 1) % n
            g.face([lo[j], lo[k], hi[k], hi[j]], m, [(a, c), (b, c), (b, d), (a, d)], smooth)
    for j in range(1, n - 1):
        g.face([rings[0][0], rings[0][j + 1], rings[0][j]], m)
        g.face([rings[-1][0], rings[-1][j], rings[-1][j + 1]], m)


silk = banner.copy()
silk.name = "WindCloth"
scales[silk] = 1


def flag(x, y, z, s):
    beam((x, y, z - 0.4), (x, y, z + 2.8 * s), 0.055, brass)
    last = None
    for i in range(49):
        u = i / 48
        top = z + (2.6 - 0.061 * sin(u * 4)) * s
        height = (1.42 - 0.33 * u - 0.34 * max(0, 4 * u - 3)) * s
        row = g.points(
            [
                (
                    x + 2.91 * u * s,
                    y + 0.085 * s * u * sin(8 * u + j * 0.15),
                    top - (1 - j / 12) * height,
                )
                for j in range(13)
            ]
        )
        if last:
            for j in range(12):
                g.face(
                    [last[j], row[j], row[j + 1], last[j + 1]],
                    silk,
                    [
                        (u - 1 / 48, j / 12),
                        (u, j / 12),
                        (u, (j + 1) / 12),
                        (u - 1 / 48, (j + 1) / 12),
                    ],
                    True,
                )
        last = row


def lancet(x, y, z, w, h, a=0, lit=False, frame=True):
    # 검은 안쪽 면, 유리, 멀리언과 개별 쐐기돌로 아치를 만든다.
    def pos(t, d, v):
        return (x + t * cos(a) + d * sin(a), y + t * sin(a) - d * cos(a), z + v)

    r = w / 2
    spring = h - r

    def outline(i, s, d):
        t = pi * i / 10
        return pos(cos(t) * s, d, spring + sin(t) * s)

    g.face(g.points([pos(-r, 0, 0), pos(r, 0, 0), pos(r, 0, spring), pos(-r, 0, spring)]), shadow)
    center = g.points([pos(0, 0, spring)])[0]
    for i in range(10):
        g.face([center] + g.points([outline(i, r, 0), outline(i + 1, r, 0)]), shadow)
        if frame:
            ring = [
                outline(i, r, -0.18),
                outline(i, r * 1.29, -0.18),
                outline(i + 1, r * 1.29, -0.18),
                outline(i + 1, r, -0.18),
            ]
            prism(ring, (0.32 * sin(a), -0.32 * cos(a), 0), trim if i % 3 else stone)
    if frame:
        for sign in (-1, 1):
            block(*pos(sign * 1.14 * r, 0, spring * 0.5), 0.28 * r, 0.32, spring, trim, a)
        block(*pos(0, 0.04, 0), w * 1.48, 0.55, 0.16, trim, a)
    if frame and w < 2:
        for k in (-1, 0, 1):
            block(*pos(k * 0.241 * w, 0.113, spring * 0.49), 0.043, 0.049, spring, iron, a)
        for k in (0.29, 0.72):
            block(*pos(0, 0.145, spring * k), w, 0.042, 0.053, iron, a)
        block(*pos(0, 0.07, -0.132), w * 1.21, 0.42, 0.125, ashlar, a)
    if lit:
        block(*pos(0, 0.045, spring * 0.55), 0.7 * w, 0.05, 0.76 * spring, glow, a)
        block(*pos(0, 0.09, spring * 0.55), 0.07 * w, 0.06, 0.8 * spring, wood, a)
        block(*pos(0, 0.09, spring * 0.55), 0.76 * w, 0.06, 0.064 * h, wood, a)


def tower(x, y, z, r, top, spire, standard=False):
    lathe(
        x,
        y,
        [
            (z, 1.23 * r),
            (z + 3, r),
            (top - 2, r),
            (top - 0.65, r * 1.14),
            (top, r * 1.17),
            (top + 0.24, r * 1.11),
            (top + 3.3, r * 1.11),
        ],
        stone,
        40,
    )
    if abs(x) >= 14:
        lathe(x, y, [(z - 0.1, 1.27 * r), (z + 3.11, r + 0.14), (top - 9, r + 0.09)], damp, 40)
    for h, rad in ((top - 2, r), (top, r * 1.17), (top + 3.15, r * 1.11), (top - 9, r)):
        lathe(x, y, [(h - 0.14, rad + 0.1), (h + 0.14, rad + 0.17)], trim, 40, False)
    for i in range(24):
        a = tau * i / 24

        def radial(radius):
            return x + radius * sin(a), y - radius * cos(a)

        block(*radial(1.067 * r), top - 0.97, 0.4, 0.19 * r, 1.76, ashlar, a)
        block(*radial(1.111 * r), top - 0.46, 0.58, 0.18 * r, 0.39, stone, a)
        if not i % 2:
            lancet(*radial(1.11 * r + 0.048), top + 0.46, 0.77, 2.14, a, rng.random() < 0.08, True)
        if not i % 4:
            lancet(*radial(r + 0.064), top - 6.9, 0.87, 2.34, a, rng.random() < 0.26)
            if top - z > 16:
                lancet(*radial(r + 0.064), top - 13.6, 0.48, 1.53, a, False, False)
    base = top + 3.4
    lathe(x, y, [(base - 0.18, r * 1.28), (base, r * 1.3)], wood, 40)
    profile = [
        (base + spire * t, r * (1.24 * (1 - t) ** 1.55 + 0.018))
        for t in (0, 0.14, 0.32, 0.53, 0.76, 1)
    ]
    lathe(x, y, profile, slate, 48)
    for k in range(1, 14):
        t = k / 15
        rad = r * (1.24 * (1 - t) ** 1.55 + 0.018)
        u = base + spire * t
        lathe(x, y, [(u - 0.036, rad + 0.079), (u + 0.07, rad - 0.017)], slate, 48)
    for i in range(10):
        a = tau * i / 10
        edge = [(x + rad * cos(a), y + rad * sin(a), h) for h, rad in profile]
        for p, q in zip(edge, edge[1:]):
            beam(p, q, 0.058, shadow, 4)
    peak = base + spire
    beam((x, y, peak - 0.5), (x, y, peak + 1.4), 0.115, brass, 8, 0.022)
    lathe(x, y, [(peak, 0.06), (peak + 0.22, 0.235), (peak + 0.46, 0.04)], brass, 10)
    if standard:
        flag(x, y, peak + 0.36, 1.23)


def gable(x, y, z, w, d, h, m, roof, a=0):
    # 박공지붕을 따라가는 UV와 양 끝의 용마루, 처마를 분리한다.
    def p(u, v, k):
        return x + u * cos(a) - v * sin(a), y + u * sin(a) + v * cos(a), z + k

    prism(
        [p(-w / 2, -d / 2, 0), p(w / 2, -d / 2, 0), p(0, -d / 2, h)],
        (-sin(a) * d, cos(a) * d, 0),
        m,
        open_base=True,
    )
    for sign in (-1, 1):
        e = sign * (w / 2 + 0.45)
        l = -d / 2 - 0.42
        bottom = -0.9 * h / w + 0.14
        pts = [p(e, l, bottom), p(e, -l, bottom), p(0, -l, h + 0.14), p(0, l, h + 0.14)]
        u, v = -2 * l / scales[roof], hypot(e, h + 0.14 - bottom) / scales[roof]
        tex = [(0, 0), (u, 0), (u, v), (0, v)]
        g.face(g.points(pts[::sign]), roof, tex[::sign])
        beam(pts[0], pts[1], 0.13, wood, 5)
        for t in (l, -l):
            beam(p(e, t, bottom), p(0, t, h + 0.14), 0.12, wood, 5)
    beam(p(0, l, h + 0.15), p(0, -l, h + 0.15), 0.16, roof, 7)


def curtain(x, y, w, a, h=21):
    def at(t, out):
        return x + t * cos(a) + out * sin(a), y + t * sin(a) - out * cos(a)

    block(x, y, (h + 10) / 2, w, 2, h - 10, damp, a)
    for z in (h - 2.1, h - 0.2):
        block(x, y, z, w, 2.55, 0.32, trim, a)
    for j in range(round(w / 1.48)):
        t = j * 1.48 - w / 2 + 0.55
        block(*at(t, 0.46), h + 0.58, 0.9, 1.19, 1.27, ashlar, a)
        block(*at(t, 0.46), h + 1.22, 1.01, 1.28, 0.17, trim, a)
        block(*at(t, 1.16), h - 1.19, 0.44, 0.51, 1.66, trim, a)


iron = surface("WroughtIron", (0.074, 0.086, 0.098), 0.42, 0.74, metal=0.83)


def lantern(x, y, z):
    lathe(x, y, [(z, 0.36), (z + 0.09, 0.38), (z + 0.17, 0.26)], iron, 8, False)
    lathe(x, y, [(z + 0.17, 0.253), (z + 0.78, 0.31)], glow, 8, False)
    for i in range(8):
        t = i * pi / 4
        beam(
            (x + 0.255 * cos(t), y + 0.255 * sin(t), z + 0.15),
            (x + 0.32 * cos(t), y + 0.32 * sin(t), z + 0.8),
            0.032,
            iron,
            5,
        )
    for u, r in ((0.18, 0.28), (0.32, 0.3), (0.7, 0.34), (0.8, 0.39)):
        lathe(x, y, [(z + u - 0.023, r), (z + u + 0.023, r)], iron, 8, False)
    lathe(x, y, [(z + 0.81, 0.427), (z + 0.95, 0.202), (z + 1.16, 0.05)], iron, 8, False)
    lathe(x, y, [(z + 1.11, 0.034), (z + 1.17, 0.078), (z + 1.26, 0.015)], brass, 8)


def castle():
    for x in (-15, 15):
        curtain(x, 11, 26, pi / 2 if x > 0 else -pi / 2)
    curtain(0, 24, 30, pi)
    curtain(0, -2, 30, 0)
    block(0, 10, 21, 23, 16, 18, stone)
    gable(0, 10, 30, 16, 23, 8, stone, slate, pi / 2)
    for z in (22.6, 29.6):
        block(0, 10, z, 23.55, 16.53, 0.31, ashlar)
    for side in (-1, 1):
        for j in range(5):
            y = 4 + j * 3
            lancet(side * 11.54, y, 24.25, 1.13, 3.85, side * pi / 2, j == 1)
            block(side * 11.73, y - 1.52, 23, 0.66, 0.49, 13, damp)
        for j in (-1, 0, 1):
            lancet(side * 11.56, 10 + 2.2 * j, 30.66, 1.15, 4.41 - abs(j) * 1.61, side * pi / 2)
    for j in range(-4, 5):
        x = j * 2.3
        lancet(x, 18.046, 24.03, 1.12, 3.79, pi, j % 4 == 1)
        block(x, 18.19, 28.94, 0.35, 0.58, 1.22, trim)
        lancet(x, 1.97, 24.1, 1.06, 3.55, 0, j % 3 == 1)
        block(x, 1.88, 29, 0.31, 0.51, 1.98, trim)
        if j % 2:
            block(x, 4.02, 31.2, 2.57, 3.8, 3.31, stone)
            gable(x, 4, 32.85, 2.6, 4, 2.47, wood, slate)
            lancet(x, 2.09, 30.6, 0.95, 1.99, 0, True, False)
    for x, y, r, h, s in [
        (-15, -2, 4.15, 24, 9),
        (15, -2, 4.42, 25, 10.5),
        (-15, 24, 3.8, 26, 10),
        (15, 24, 3.8, 24, 10),
        (-7.1, 14, 3.6, 35, 11),
        (5.4, 15, 3.83, 38.8, 12.1),
        (1, 9, 2.05, 34, 9),
    ]:
        tower(x, y, 8 if abs(x) > 10 else 16, r, h, s, h >= 35)
    for side in (-1, 1):
        tower(5.3 * side, -4, 9, 2.63, 21.6, 6.5)
    block(0, -4.52, 16, 8, 3, 12, ashlar)
    lancet(0, -6.06, 12, 5.4, 8.15)
    # 아치 안쪽의 두꺼운 널문과 경첩, 장식 철물.
    for j in range(26):
        x = (j - 12.5) * 0.202
        h = 5.39 + sqrt(2.65**2 - x * x)
        block(x, -6.109, 12 + h * 0.5, 0.198, 0.077, h, wood)
    for side in (-1, 1):
        for z in (12.42, 13.31, 15.41, 17.11, 18.58):
            block(side * 1.36, -6.193, z, 2.44, 0.093, 0.15, iron)
            for k in range(6):
                x = side * (0.28 + k * 0.412)
                beam((x, -6.23, z), (x, -6.29, z), 0.049, brass, 8, 0.033)
        for x in (0.14, 2.49):
            block(side * x, -6.168, 14.85, 0.13, 0.071, 5.69, iron)
        x = side * 0.47
        block(x, -6.21, 14.52, 0.32, 0.11, 0.59, iron)
        for k in range(14):

            def point(i):
                return x + 0.19 * sin(tau * i / 14), -6.33, 14.39 + 0.19 * cos(tau * i / 14)

            beam(point(k), point(k + 1), 0.038, brass, 6)
        lantern(side * 3.21, -6.52, 16.1)
        beam((side * 3.21, -6.52, 16.06), (side * 3.21, -6, 15.78), 0.092, iron, 6)
        center = side * 10.1 + 0.1275
        beam((center - 1.41, -3.51, 21), (center + 1.41, -3.51, 21), 0.068, brass, 10)
        for shift in (-1.02, 1.02):
            beam((center + shift, -3.51, 21), (center + shift, -2.83, 20.56), 0.087, iron, 8)
        for i in range(9):
            x = side * 10.1 + (i - 4) * 0.255
            g.face(
                g.points(
                    [
                        (x, -3.51, 16 + abs(i - 4) * 0.19),
                        (x + 0.255, -3.51, 16 + abs(i - 3) * 0.19),
                        (x + 0.255, -3.51, 21),
                        (x, -3.51, 21),
                    ]
                ),
                banner,
                [(i / 9, 0), ((i + 1) / 9, 0), ((i + 1) / 9, 1), (i / 9, 1)],
            )
    for i in range(7):
        block(i * 1.13 - 3.39, -5.51, 22.51, 0.66, 0.95, 1.18, trim)
    # 성문에서 내려오는 돌 경사로.
    for i in range(60):
        y = -6.3 - i * 0.37
        z = 12 - i * 0.15
        block(0, y, z / 2, 5.9, 0.37, z, road)
        for side in (-1, 1):
            block(2.95 * side, y, z * 0.5 + 0.36, 0.48, 0.37, z + 1.18, stone)
            block(2.95 * side, y, z + 1.04, 0.66, 0.37, 0.19, trim)


def channel(y):
    return 5 + 9 * sin((y + 50) * 0.062) + max(0, y + 31) * 0.85


def elevation(x, y):
    d = abs(x - channel(y))
    ground = min(1, max(0, (d - 7.6) / 5))
    hill = max(0, min(1, (28 - hypot(x, (y - 11) * 1.08)) / 10))
    return (
        -0.65
        + ground * (3.8 + 0.48 * sin(x * 0.23) * cos(y * 0.29))
        + 9 * hill
        + ground
        * min(1, max(0, (hypot(x, y) - 66) / 29))
        * (2.8 + 2 * sin(x * 0.086) * cos(y * 0.124) + 0.5 * sin(y * 0.35 + x * 0.45))
        + max(0, hypot(x, y) - 68) * 0.091 * ground
    )


setts = mapped("cobblestone_floor_07", "MarketPaving", 2.35, (0.51, 0.54, 0.62))
alleys = ((-19, -84, -40), (-40, 22, 48), (31, -76, -58), (-35, -78, -55))
courts = []


def cartway():
    # 돌 사이의 흙과 빗물이 고이는 낮은 자국을 같은 높이장에서 구워낸다.
    def read(name, channel):
        image = bpy.data.images.load(
            str(MAPS / (name + "_" + channel + ".jpg")), check_existing=True
        )
        if channel != "Diffuse":
            image.colorspace_settings.name = "Non-Color"
        return pixels(image)[:, :, :3]

    stone_map = "cobblestone_floor_07"
    dirt_map = "brown_mud_leaves_01"
    n = 2048
    u = np.arange(n, dtype=np.float32)[None, :] / n
    v = np.arange(n, dtype=np.float32)[:, None] / n

    def height(name):
        data = read(name, "Displacement")[:, :, 0]
        low, high = np.percentile(data, (2, 98))
        return np.clip((data - low) / (high - low), 0, 1).astype(np.float32)

    relief = height(stone_map)
    mud = height(dirt_map)
    bend = 0.052 * np.sin(u * tau) + 0.013 * np.sin(5 * u * tau)
    dist = np.abs((v - 0.5) * 3.36 - bend)
    wheels = np.exp(-(((dist - 0.74) / 0.139) ** 2))
    drain = np.exp(-(((dist - 1.42) / 0.16) ** 2))
    irregular = (
        0.24 * np.sin(tau * (u + v * 2))
        + 0.16 * np.sin(tau * (u * 4 - v * 5))
        + 0.18 * np.cos(tau * (u * 3 + v))
    )
    coverage = 0.15 + 0.46 * wheels + 0.83 * drain + 0.38 * irregular + 0.39 * (mud - 0.5)
    mask = np.clip((coverage - relief) * 3.8 + 0.47, 0, 1)
    wet = np.clip(0.71 * drain + 0.53 * wheels + irregular * 0.39, 0, 1)
    height_map = np.clip(
        0.24 + 0.51 * relief * (1 - mask) + mask * (0.16 + 0.31 * mud) - 0.13 * wet, 0.06, 0.95
    )

    def mix(channel):
        return (
            read(stone_map, channel) * (1 - mask[:, :, None])
            + read(dirt_map, channel) * mask[:, :, None]
        )

    albedo = mix("Diffuse") * (1 - 0.51 * wet[:, :, None]) * (0.45, 0.405, 0.38)
    mat = material("Wainway", (1, 1, 1), 0.85)
    scales[mat] = 3.36
    relief_materials.add(mat.name)
    tex = texture(mat, "Base Color", packed("RuttedPaving", albedo, height_map))
    mat.node_tree.links.new(
        tex.outputs["Alpha"], mat.node_tree.nodes.get("Principled BSDF").inputs["Alpha"]
    )
    normal = mix("nor_gl") * 2 - 1
    for i in range(2):
        normal[:, :, i] += 0.62 * (np.roll(height_map, 1, 1 - i) - np.roll(height_map, -1, 1 - i))
    normal /= np.maximum(np.linalg.norm(normal, axis=2, keepdims=True), 0.001)
    rough = np.clip(mix("Rough") * (1 - 0.82 * wet[:, :, None]), 0.16, 0.96)
    for channel, values in (("Normal", normal * 0.5 + 0.5), ("Roughness", rough)):
        image = bpy.data.images.new("Wainway" + channel, n, n)
        image.colorspace_settings.name = "Non-Color"
        rgba = np.ones((n, n, 4), np.float32)
        rgba[:, :, :3] = values
        image.pixels.foreach_set(rgba.ravel())
        image.pack()
        texture(mat, channel, image)
    return mat


def land():
    rut = cartway()
    # 거리와 집 앞마당은 지형 자체의 재질을 바꿔 경사면에서도 표면이 겹치지 않는다.
    coords = (
        list(range(-110, -69, 2)) + [i * 0.84 for i in range(-82, 48)] + list(range(41, 111, 2))
    )
    rows = []
    for y in coords:
        rows.append(g.points([(x, y, elevation(x, y)) for x in coords]))
    for j in range(1, len(coords)):
        for i in range(1, len(coords)):
            ids = [rows[j - 1][i - 1], rows[j - 1][i], rows[j][i], rows[j][i - 1]]
            x, y, z = g.vertices[ids[0]]
            cx, cy = (x + coords[i]) * 0.5, (y + coords[j]) * 0.5
            if 4.3 < z < 11.5 and hypot(x, y - 11) < 30:
                mat = rock
            elif abs(cy + 36.96) < 1.68 and -51 < cx < -13:
                mat = rut
            elif abs(cy + 37) < 2.3 and -65 < cx < -7:
                mat = setts
            elif any(
                abs(cx - path - 1.3 * sin(0.172 * cy)) < 1.6 and lo < cy < hi
                for path, lo, hi in alleys
            ):
                mat = road
            elif (-52 < cx < -10 and -43 < cy < -26) or any(
                abs(cx - u) < w and abs(cy - v) < d for u, v, w, d in courts
            ):
                mat = setts
            else:
                mat = moor if hypot(x, y) > 64 else moss
            if mat == rut:
                g.face(
                    ids,
                    mat,
                    [(g.vertices[k][0] / 3.36, (g.vertices[k][1] + 38.64) / 3.36) for k in ids],
                    True,
                )
            else:
                g.face(ids, mat, smooth=True)
    block(0, 0, -0.25, 240, 240, 0.5, water)


def cut_stone(x, y, z, w, d, h, mat, angle=0):
    # 닳은 모서리를 가진 포석. 상단에 좁은 모따기를 두어 비스듬한 빛을 받는다.
    a, b = cos(angle), sin(angle)
    r = min(0.031, w * 0.1, d * 0.12)
    last = None
    for level, inset in ((-h, 0), (-r * 0.58, 0), (0, r * 0.52)):
        u, v = w / 2 - inset, d / 2 - inset
        ring = [
            (-u + r, -v),
            (u - r, -v),
            (u, -v + r),
            (u, v - r),
            (u - r, v),
            (-u + r, v),
            (-u, v - r),
            (-u, -v + r),
        ]
        row = g.points([(x + a * i - b * j, y + b * i + a * j, z + level) for i, j in ring])
        if last:
            for j in range(8):
                g.face([last[j - 1], last[j], row[j], row[j - 1]], mat)
        last = row
    # 정점 탄젠트를 내보낼 수 있도록 팔각형 윗면을 삼각형으로 분할한다.
    for j in range(1, 7):
        g.face([last[0], last[j], last[j + 1]], mat)


def stonework():
    state = rng.getstate()
    rng.seed(9214)
    for side in (-1, 1):
        for i in range(3):
            center = 0.4 + 11 * i
            # 아치 중심선을 따라 안쪽과 바깥쪽 반지름이 다른 쐐기돌을 쌓는다.
            for k in range(25):
                t0 = pi * (k + 0.018) / 25
                t1 = pi * (k + 0.982) / 25
                extra = 0.12 if k == 12 else rand(0.006, 0.052)
                ring = []
                for t, outer in ((t0, 0), (t1, 0), (t1, 1), (t0, 1)):
                    ring.append(
                        (
                            center - (4.9 + outer * 0.43) * cos(t),
                            -37 + side * 2.157,
                            0.18 + (4.08 + outer * (0.46 + extra)) * sin(t),
                        )
                    )
                prism(ring, (0, side * (0.07 + extra), 0), trim if k == 12 else ashlar)
            for k in range(15):
                x = center + (k - 7) * 0.664
                cut_stone(x, -37 + side * 2, rand(6.096, 6.108), 0.657, 0.63, 0.18, trim)
                if k % 3 == 1:
                    block(x, -37 + side * 2.22, 4.86, 0.32, 0.25, 0.31, ashlar)
            for k in range(10):
                block(center + k - 4.5, -37 + side * 2.17, 5.106, 0.989, 0.235, 0.18, trim)
        for i in range(4):
            x = -5.1 + i * 11
            # 상류의 물살을 가르는 교각과 물때가 남는 하부.
            for top, radius, base, mat in (
                (1.06, 1.2, -0.48, damp),
                (2.19, 1.04, 1.06, damp),
                (2.38, 1.11, 2.19, ashlar),
                (3.23, 0.82, 2.38, stone),
                (3.39, 0.88, 3.23, trim),
            ):
                prism(
                    [
                        (x + radius, -37 + side * 2.25, base),
                        (x, -37 + side * (2.25 + 1.68 * radius), base),
                        (x - radius, -37 + side * 2.25, base),
                    ],
                    (0, 0, top - base),
                    mat,
                )
        # 배수 홈을 따라 길게 놓은 가장자리 돌과 바퀴가 닿는 두 줄.
        for k in range(77):
            x = -5.47 + 0.444 * k
            cut_stone(x, -37 + 1.57 * side, 5.184 + rand(-0.003, 0.005), 0.434, 0.29, 0.103, ashlar)
        for k in range(13):
            x = 11.4 + side * (17.1 + 0.63 * k)
            z = 5.12 - 0.174 * k
            prism(
                [
                    (x, -39, z),
                    (x + side * 0.63, -39, z - 0.174),
                    (x + side * 0.63, -35, z - 0.174),
                    (x, -35, z),
                ],
                (0, 0, -2.67),
                road,
            )
            for edge in (-1, 1):
                cut_stone(x + side * 0.315, -37 + edge * 1.86, z + 0.076, 0.619, 0.32, 0.27, trim)
    # 중앙 크라운에서 양옆으로 흘러내리는 포장. 줄눈은 엇갈리게 놓는다.
    for j in range(11):
        dy = (j - 5) * 0.249
        for k in range(92):
            x = -5.46 + 0.366 * k + 0.177 * (j % 2)
            z = 5.158 + 0.037 * (1 - abs(dy) / 1.4) - 0.012 * (abs(j - 5) == 3)
            cut_stone(
                x,
                -37 + dy,
                z + rand(-0.003, 0.003),
                rand(0.353, 0.36),
                0.24,
                0.104,
                rock,
                rand(-0.018, 0.018),
            )
    for j in range(2):
        for k in range(85):
            x = -51 + k * 0.436
            y = -37 + (1 if j else -1) * (1.67 + rand(-0.036, 0.036))
            cut_stone(x, y, elevation(x, y) + 0.064, 0.415, 0.28, 0.18, ashlar, rand(-0.04, 0.04))
    rng.setstate(state)


def square():
    state = rng.getstate()
    rng.seed(701)
    # 공고문은 양피지에 활자 행과 테두리, 봉랍을 찍고 아래 모서리만 말아 올린다.
    paper = surface("Parchment", (0.71, 0.54, 0.34), 0.87, 1, "notice")
    x, y = -29.2, -32.99
    z = elevation(x, y)
    for s in (-1, 1):
        block(x + s * 1.04, y, z + 0.94, 0.14, 0.18, 2.78, wood)
        block(x + s * 1.04, y, z + 2.34, 0.196, 0.243, 0.094, cedar)
    for i in range(6):
        block(x, y, z + 0.96 + i * 0.214, 1.95, 0.104, 0.208, boards)
    for h in (0.843, 2.17):
        block(x, y, z + h, 2.41, 0.245, 0.107, cedar)
    for i, (dx, t, w, h) in enumerate(
        [
            (-0.69, 1.73, 0.35, 0.45),
            (-0.23, 1.49, 0.39, 0.58),
            (0.34, 1.7, 0.43, 0.61),
            (0.72, 1.25, 0.26, 0.36),
            (-0.68, 1.13, 0.31, 0.32),
        ]
    ):
        a = rand(-0.14, 0.14)
        prev = None
        for j in range(7):
            v = (j / 6 - 0.5) * h
            row = g.points(
                [
                    (
                        x + dx + u * cos(a) - v * sin(a),
                        y - 0.058 - 0.061 * (1 - j / 6) ** 6,
                        z + t + v * cos(a) + u * sin(a),
                    )
                    for u in (-w / 2, w / 2)
                ]
            )
            if prev:
                g.face(
                    prev + row[::-1],
                    paper,
                    [(0, (j - 1) / 6), (1, (j - 1) / 6), (1, j / 6), (0, j / 6)],
                )
            prev = row
        beam(
            (x + dx, y - 0.053, z + t + 0.413 * h),
            (x + dx, y - 0.08, z + t + 0.413 * h),
            0.017,
            shadow,
            8,
        )
    for x, y in [(-24, -40.9), (-30, -41.3), (-39, -41.2)]:
        z = elevation(x, y)
        for offset, width, top in ((0, 0.92, 0.84), (-0.94, 0.39, 0.46), (0.94, 0.39, 0.46)):
            for s in (-1, 1):
                block(
                    x + s * 0.89, y + offset, z + top * 0.36, 0.143, width * 0.81, top * 1.22, wood
                )
            for j in range(3):
                block(
                    x,
                    y + offset + (j - 1) * width / 3,
                    z + top,
                    2.31,
                    width / 3 - 0.009,
                    0.114,
                    boards,
                )
        for j in range(5):
            u = x + rand(-0.87, 0.87)
            v = y + (j % 2 - 0.5) * 0.54
            lathe(
                u,
                v,
                [(z + 0.898, 0.044), (z + 1.02, 0.061), (z + 1.02, 0.05), (z + 0.92, 0.036)],
                wine if j % 2 else green,
                12,
            )
        for j in range(3):
            u = x - 1.84 + rand(-0.12, 0.12)
            v = y - 0.81 + j * 0.85
            b = elevation(u, v) - 0.09
            lathe(
                u,
                v,
                [(b, 0.29), (b + 0.48, 0.376), (b + 1, 0.29), (b + 1, 0.001)],
                boards,
                20,
                False,
            )
            for h, r in ((0.091, 0.32), (0.42, 0.39), (0.88, 0.324)):
                lathe(u, v, [(b + h, r), (b + h + 0.052, r)], shadow, 20)
    for i in range(160):
        u, v = rand(-42, -20), choice((-32.58, -41.97)) + rand(-0.23, 0.23)
        flower(
            u, v, elevation(u, v) + rand(0.1, 0.19), rand(0.017, 0.049), choice((ivory, gold, wine))
        )
    rng.setstate(state)


def source_meshes(name):
    # Poly Haven glTF의 로컬 좌표와 UV를 유지하고 전시용 노드 배치는 버린다.
    base = MAPS / name
    doc = json.loads((base / (name + ".gltf")).read_text())
    data = (base / (name + ".bin")).read_bytes()

    def read(index):
        entry = doc["accessors"][index]
        view = doc["bufferViews"][entry["bufferView"]]
        assert "byteStride" not in view
        dim = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[entry["type"]]
        fmt = {5121: "u1", 5123: "<u2", 5125: "<u4", 5126: "<f4"}[entry["componentType"]]
        return np.frombuffer(
            data, fmt, entry["count"] * dim, view.get("byteOffset", 0) + entry.get("byteOffset", 0)
        ).reshape(-1, dim)

    for mesh in doc["meshes"]:
        for p in mesh["primitives"]:
            attr = p["attributes"]
            vertices = read(attr["POSITION"])[:, [0, 2, 1]].copy()
            vertices[:, 1] *= -1
            uv = read(attr["TEXCOORD_0"]).copy()
            uv[:, 1] = 1 - uv[:, 1]
            yield doc["materials"][p["material"]]["name"], vertices, read(p["indices"]).reshape(
                -1, 3
            ), uv


def simplify_tree(v, f, uv, budget):
    mesh = bpy.data.meshes.new("CanopySource")
    mesh.from_pydata(v.tolist(), [], f.tolist())
    layer = mesh.uv_layers.new()
    layer.data.foreach_set("uv", uv[f.ravel()].ravel())
    obj = bpy.data.objects.new(mesh.name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    dec = obj.modifiers.new("BranchBudget", "DECIMATE")
    dec.ratio = min(1.0, budget / len(f))
    dec.use_collapse_triangulate = True
    bpy.ops.object.modifier_apply(modifier=dec.name)
    mesh = obj.data
    layer = mesh.uv_layers.active.data
    # 얇은 가지 양면이 단순화 중 같은 위치로 수렴할 때 중복 삼각형을 남기지 않는다.
    verts = [tuple(v.co) for v in mesh.vertices]
    seen = set()
    faces = []
    for poly in mesh.polygons:
        key = tuple(sorted(tuple(round(k, 4) for k in verts[i]) for i in poly.vertices))
        if len(set(key)) < 3 or key in seen or poly.area < 0.000002:
            continue
        seen.add(key)
        faces.append((list(poly.vertices), [tuple(layer[i].uv) for i in poly.loop_indices]))
    result = verts, faces
    bpy.data.objects.remove(obj, do_unlink=True)
    return result


def shade_trees():
    # 한 그루의 원본 가지 분기, 잎 분포와 UV를 보존하고 수관 밀도에 따라 잔가지로 묶는다.
    mat = material("Alder", (1, 1, 1), 0.88)
    scales[mat] = 1
    diffuse = pixels(bpy.data.images.load(str(MAPS / "tree_small_02_leaves_diff.jpg")))
    opacity = bpy.data.images.load(str(MAPS / "tree_small_02_leaves_alpha.jpg"))
    opacity.colorspace_settings.name = "Non-Color"
    a = pixels(opacity)[:, :, 0]
    # 아틀라스의 인접 섬과 패딩을 잘라 여섯 잎이 달린 줄기만 남긴다.
    yy, xx = np.indices(a.shape)
    a[(xx < 549) | (xx > 868) | (yy < 402) | (yy > 986)] = 0
    a[(xx > 843) & (yy > 824)] = 0
    a[(xx < 693) & (yy > 887)] = 0
    tex = texture(mat, "Base Color", packed("AlderLeaf", diffuse[:, :, :3] * (0.68, 0.93, 0.52), a))
    mat.node_tree.links.new(
        tex.outputs["Alpha"], mat.node_tree.nodes.get("Principled BSDF").inputs["Alpha"]
    )
    normal = bpy.data.images.load(str(MAPS / "tree_small_02_leaves_nor_gl.jpg"))
    normal.colorspace_settings.name = "Non-Color"
    texture(mat, "Normal", normal)
    bark = material("AlderBark", (1, 1, 1), 0.86)
    scales[bark] = 1
    for kind, channel in (("diff", "Base Color"), ("nor_gl", "Normal")):
        im = bpy.data.images.load(
            str(MAPS / "tree_small_02" / "textures" / ("tree_small_02_" + kind + "_1k.jpg"))
        )
        if kind == "nor_gl":
            im.colorspace_settings.name = "Non-Color"
        texture(bark, channel, im)
    woody = []
    for name, vs, faces, uv in source_meshes("tree_small_02"):
        if name.endswith("leaves"):
            crown = vs[::31].copy()
        else:
            woody.append(
                (
                    *simplify_tree(vs, faces, uv, 1850 if name.endswith("trunk") else 3350),
                    bark if name.endswith("trunk") else wood,
                )
            )
    for x, y in [
        (-44, -33),
        (-34, -43.2),
        (-20, -43.6),
        (-18, -31),
        (-50, -39),
        (27, -40),
        (38, -30),
        (17, -68),
        (-22, -57),
        (-15, -74),
        (20, -20),
        (32, 7),
        (-28, 6),
        (-14, -16),
    ]:
        z = elevation(x, y) - 0.19
        s = rand(1.59, 2.54)
        turn = rand(0, tau)
        width = rand(0.73, 1.12)

        def point(i, j, k):
            return (
                x + s * width * (i * cos(turn) - j * sin(turn)),
                y + s * width * (i * sin(turn) + j * cos(turn)),
                z + s * k,
            )

        for v, polys, m in woody:
            row = g.points([point(*p) for p in v])
            for ids, uv in polys:
                g.face([row[i] for i in ids], m, uv, True)
        for k in range(1230):
            center = Vector(point(*choice(crown)))
            a = rand(0, tau)
            axis = Vector((cos(a), sin(a), rand(-0.85, 1.15))).normalized()
            lateral = axis.orthogonal().normalized()
            side = (lateral * cos(k) + axis.cross(lateral) * sin(k)) * s * rand(0.055, 0.093)
            reach = axis * s * rand(0.21, 0.34)
            start = center - reach * 0.22
            ids = g.points(
                [
                    tuple(q)
                    for q in (
                        start - side,
                        start + side,
                        start + reach + side,
                        start + reach - side,
                    )
                ]
            )
            g.wind.update(zip(ids, (0.22, 0.22, 1, 1)))
            g.face(ids, mat, [(0.531, 0.382), (0.857, 0.382), (0.857, 0.976), (0.531, 0.976)])


def bridge():
    # 내측 아치와 그 위 석벽을 한 단면으로 잇는다. 단면 사이의 내부 면은 만들지 않는다.
    for i in range(3):
        center = 0.4 + i * 11
        previous = None
        for k in range(25):
            t = pi * k / 24
            x = center - 4.9 * cos(t)
            z = 0.18 + 4.08 * sin(t)
            rim = z + 0.48
            row = g.points(
                [
                    (x, -39, 4.99),
                    (x, -39, rim),
                    (x, -39.16, rim),
                    (x, -39.16, z),
                    (x, -34.84, z),
                    (x, -34.84, rim),
                    (x, -35, rim),
                    (x, -35, 4.99),
                ]
            )
            if previous is not None:
                for j in range(7):
                    m = stone if j in (0, 6) else ashlar if k % 4 else trim
                    g.face([previous[j], previous[j + 1], row[j + 1], row[j]], m)
            previous = row
    for i in range(4):
        x = -5.1 + i * 11
        block(x, -37, 2.195, 1.2, 4.8, 5.59, damp)
        lathe(x, -37, [(-1, 2.98), (1, 2.74), (2.33, 2.35)], damp, 8, False)
        for s in (-1, 1):
            block(x, -37 + s * 2, 5.67, 1, 1, 1.54, stone)
            block(x, -37 + s * 2, 6.49, 1.21, 1.21, 0.18, trim)
            lantern(x, -37 + s * 2, 6.57)
    block(11.4, -37, 5.055, 34.2, 4.166, 0.13, road)
    for s in (-1, 1):
        for i in range(3):
            x = 0.4 + i * 11
            block(x, -37 + s * 2, 5.53, 10, 0.47, 0.82, stone)
    stonework()


def lump(x, y, z, w, d, h, m, n=9, rough=0.17, smooth=False):
    rows = []
    for k, size in ((-0.9, 0.51), (-0.48, 0.95), (0.15, 1), (0.73, 0.72), (0.98, 0.31)):
        row = []
        for i in range(n):
            t = (i + 0.28 * k) * tau / n
            r = size * rand(1 - rough, 1 + rough)
            row.append(
                (x + w * r * cos(t), y + d * r * sin(t), z + h * (k + rand(-rough, rough) * 0.45))
            )
        rows.append(g.points(row))
    for j in range(1, len(rows)):
        a, b = rows[j - 1 : j + 1]
        for i in range(n):
            g.face([a[i - 1], a[i], b[i], b[i - 1]], m, smooth=smooth)
    for i in range(2, n):
        g.face([rows[0][0], rows[0][i], rows[0][i - 1]], m, smooth=smooth)
        g.face([rows[-1][0], rows[-1][i - 1], rows[-1][i]], m, smooth=smooth)


def horizon():
    # 실제 산맥 파노라마와 숲의 경계에 낮고 완만한 지형만 둔다.
    n = 320
    last = []
    for j in range(20):
        radius = 96 + 5 * j
        ring = []
        for i in range(n):
            a = tau * i / n
            height = (
                2
                + 1.03 * j
                + min(j * 0.57, 5)
                * (sin(a * 6 + j * 0.12) + 0.5 * cos(a * 13 - j * 0.24) + 0.16 * sin(a * 41))
            )
            ring.append((radius * cos(a), radius * sin(a), height))
        row = g.points(ring)
        if last:
            for i in range(n):
                g.face([last[i - 1], row[i - 1], row[i], last[i]], moor, smooth=True)
        last = row


boards = mapped("weathered_brown_planks", "SawnOak", 2.3, (0.71, 0.63, 0.58))
lime = mapped("rough_plaster_brick_02", "ExposedBrick", 4.6, (0.73, 0.731, 0.674))
tile = mapped("clay_roof_tiles_02", "BurntClay", 3.8, (0.53, 0.427, 0.379))
reed = mapped("reed_roof_04", "Thatch", 3.1, (0.58, 0.49, 0.36))
green = mapped("wood_peeling_paint_weathered", "Verdigris", 2.4, (0.18, 0.45, 0.38))
render = mapped("worn_cracked_plaster", "Limewash", 3.6, (0.84, 0.8, 0.691))
glass = surface("LeadedGlass", (0.029, 0.048, 0.054), 0.17, 1.1, "grain")
wine = surface("Madder", (0.212, 0.023, 0.012), 0.75, 1.7)


def flower(x, y, z, r, mat):
    beam((x, y, z - 0.206), (x, y, z), 0.004, green, 4)
    for j in range(6):
        a = tau * j / 6
        u, v = r * cos(a), r * sin(a)
        g.face(
            g.points(
                [
                    (x, y, z),
                    (x + 0.47 * u - 0.41 * v, y + 0.47 * v + 0.41 * u, z + r * 0.32),
                    (x + u, y + v, z + r * 0.54),
                    (x + 0.47 * u + 0.41 * v, y + 0.47 * v - 0.41 * u, z + r * 0.32),
                ]
            ),
            mat,
        )
    lathe(x, y, [(z - 0.004, r * 0.26), (z + r * 0.23, r * 0.167)], gold, 6)


def fruit(x, y, z, r, mat):
    lathe(
        x,
        y,
        [
            (z - 0.89 * r, 0.27 * r),
            (z - 0.42 * r, 0.85 * r),
            (z + 0.21 * r, r),
            (z + 0.78 * r, 0.69 * r),
            (z + 0.68 * r, 0.14 * r),
        ],
        mat,
        10,
    )
    beam((x, y, z + 0.68 * r), (x + 0.21 * r, y, z + 1.16 * r), 0.004, wood, 4)


def cottage(x, y, a, s, loft=True):
    # 집마다 독립적인 시드를 써서 세부 장식을 바꿔도 다른 필지에 영향을 주지 않는다.
    local = random.Random(887 * x + 91 * y)
    shop = (x, y) in ((-16, -25), (-37, -24), (-36, -48), (29, -50), (40, -23))
    close = -70 < y < -20 and abs(x) < 45
    loft = loft or shop or x == -13
    w = 7.35 if shop else local.uniform(5.95, 7.34) * s
    d = local.uniform(7.18, 8.31) * s
    base = elevation(x, y)
    h = (local.uniform(5.7, 6.38) if loft else 3.65) * s
    peak = w * local.uniform(0.51, 0.735)
    wall = local.choice([ivory, render, lime, ochre])
    roof = tile if shop else local.choice([red, slate, tile]) if loft else reed
    paint = local.choice([green, cedar, boards])
    signcloth = wine if x % 2 == 0 else green
    ledge = 3.01 if loft else h
    front = -d / 2
    if close:
        cx, cy = x + sin(a) * (d / 2 + 1.51), y - cos(a) * (d / 2 + 1.51)
        courts.append((cx, cy, w * 0.5 + 0.55, 3.06))
    top = front - 0.345 if loft else front

    def p(u, v, z):
        return x + cos(a) * u - sin(a) * v, y + sin(a) * u + cos(a) * v, base + z

    def box(u, v, z, dx, dy, dz, m):
        block(*p(u, v, z), dx, dy, dz, m, a)

    def brace(u, v, z, i, j, k, r=0.092, m=wood):
        beam(p(u, v, z), p(i, j, k), r, m, 4)

    def window(u, v, z, width, height, side, shutters=False, lit=False):
        # 측벽은 ±1, 전면은 0, 후면은 2로 구분한다.
        def detail(i, b, k, dx, dy, dz, m):
            if side == 0 or side == 2:
                box(u + i, v + (-b if side == 0 else b), z + k, dx, dy, dz, m)
            else:
                box(u + b * side, v + i, z + k, dy, dx, dz, m)

        half = width / 2
        detail(0, 0.048, 0, width, 0.111, height, glow if lit else glass)
        for t in (-1, 1):
            detail(t * half, 0.119, 0, 0.096, 0.217, height + 0.126, wood)
            detail(0, 0.124, t * height / 2, width + 0.21, 0.234, 0.105, wood)
            if shutters:
                center = t * (half + 0.245)
                detail(center, 0.102, 0, 0.329, 0.115, height - 0.014, paint)
                for k in (-0.343, 0.343):
                    detail(center, 0.17, k * height, 0.346, 0.044, 0.081, iron)
        detail(0, 0.133, 0, 0.058, 0.071, height, cedar)
        for t in (-0.18, 0.18):
            detail(0, 0.121, t * height, width, 0.051, 0.038, iron)
        detail(0, 0.164, -height / 2 - 0.084, width + 0.38, 0.435, 0.084, ashlar)
        if close and height > 1:
            for t in (-0.25, 0.25):
                detail(width * t, 0.108, 0, 0.023, 0.032, height, iron)
                detail(width * t, 0.154, -height / 2 - 0.194, 0.101, 0.262, 0.174, wood)

    box(0, 0, -0.735, w + 0.31, d + 0.31, 2.61, damp)
    box(0, 0, (ledge + 0.49) / 2, w, d, ledge - 0.49, lime if shop else wall)
    box(0, 0, 0.6, w + 0.38, d + 0.38, 0.162, ashlar)
    if loft:
        box(0, 0, (h + ledge) / 2, w, d + 0.69, h - ledge, lime if shop else wall)
        for z, r, depth, m in [
            (ledge - 0.119, 0.239, 0.48, wood),
            (ledge + 0.06, 0.121, 0.538, cedar),
            (h - 0.097, 0.199, 0.47, wood),
        ]:
            box(0, 0, z, w + 0.29, d + 2 * depth, r, m)
    gable(x, y, base + h, w, -2 * top, peak, wall, roof, a)

    # 박공 트러스와 돌출된 이층을 받치는 보와 가새.
    for side in (-1, 1):
        v = -side * top
        for j in range(-2, 3):
            u = w * j / 4
            if loft:
                box(u, v, (h + ledge) * 0.5, 0.171, 0.251, h - ledge, wood)
            if abs(j) < 2:
                height = peak * (1 - abs(j) * 0.5)
                box(u, v, h + height * 0.5, 0.14, 0.179, height, wood)
            if loft and j:
                window(
                    (j - 0.5 * (1 if j > 0 else -1)) * w / 4,
                    v,
                    h - (h - ledge) * 0.5,
                    0.137 * w,
                    1.285,
                    0 if side < 0 else 2,
                    abs(j) == 1,
                    local.random() < 0.25,
                )
        box(0, v, h + 0.11, w + 0.24, 0.276, 0.21, wood)
        box(0, v, h + peak * 0.425, w * 0.604, 0.218, 0.149, wood)
        for t in (-1, 1):
            brace(t * w * 0.43, v, h + 0.19, t * w * 0.219, v, h + peak * 0.43, 0.101)
            if loft:
                for j in range(4):
                    u = t * (0.45 + w * 0.117 * j)
                    box(u, v + side * 0.132, ledge - 0.191, 0.14, 0.424, 0.204, wood)
                    brace(
                        u, v - side * 0.324, ledge - 0.67, u, v + side * 0.167, ledge - 0.169, 0.089
                    )
        # 다락 환기창과 도르래가 달린 인양 보.
        box(0, v + side * 0.139, h + peak * 0.224, 0.87, 0.102, 0.918, shadow)
        for k in range(7):
            box(
                0, v + side * 0.206, h + peak * 0.224 + 0.112 * (k - 3), 0.834, 0.094, 0.056, boards
            )
        for t in (-1, 1):
            box(0.47 * t, v + side * 0.158, h + peak * 0.224, 0.099, 0.183, 1.028, wood)
        if shop and side == -1:
            box(0, v - 0.535, h + peak * 0.485, 0.17, 1.39, 0.19, wood)
            brace(0, v - 0.12, h + peak * 0.655, 0, v - 1.04, h + peak * 0.485, 0.032, iron)
            beam(
                p(-0.077, v - 1.043, h + peak * 0.426),
                p(0.077, v - 1.043, h + peak * 0.426),
                0.154,
                iron,
                12,
            )
            brace(0, v - 1.17, h + peak * 0.43, 0, v - 1.17, h + 0.41, 0.016, cedar)
        # 측벽 기둥 사이에 가새와 납살창을 번갈아 둔다.
        u = side * w / 2
        for j in range(5):
            t = (j / 4 - 0.5) * d
            box(u, t, (h + 0.49) / 2, 0.202, 0.17, h - 0.49, wood)
            if j == 4:
                break
            if j % 2 == 0:
                brace(u, t, 0.65, u, t + d * 0.25, ledge - 0.21, 0.134)
            else:
                window(u, t + d * 0.125, 1.715, 0.93, 1.26, side, close, j == 1 and shop)
            if loft:
                window(
                    u,
                    t + d * 0.125,
                    (h + ledge) * 0.5,
                    1,
                    1.28,
                    side,
                    close and j % 2 == 0,
                    local.random() < 0.22,
                )

        # 서까래와 홈통, 지붕창.
        edge = side * (w * 0.5 + 0.432)
        eave = h - 0.9 * peak / w + 0.124
        for j in range(13):
            t = (j / 12 - 0.5) * (-2 * top + 0.44)
            brace(u - side * 0.203, t, h + 0.177, edge, t, eave - 0.14, 0.093)
        beam(p(edge, top - 0.38, eave - 0.142), p(edge, -top + 0.38, eave - 0.142), 0.083, iron, 7)
        if loft and roof != reed:
            for t in ((-d * 0.23, d * 0.24) if shop else (-d * 0.23,)):
                u0 = side * w * 0.272
                k = h + 0.49 * peak
                # Dormer apron sinks under the main slates.
                box(u0, t, k, 0.246 * w, 1.452, peak * 0.66, boards)
                gable(
                    *p(u0, t, k + 0.33 * peak),
                    1.46,
                    0.25 * w,
                    0.871,
                    boards,
                    slate,
                    a + side * pi / 2
                )
                window(side * w * 0.395, t, k + 0.132 * peak, 0.719, 0.824, side, False, shop)
    for j in range(14):
        t = (j / 14 - 0.5) * (-2 * top + 0.84)
        beam(
            p(0, t, h + peak + 0.215),
            p(0, t + (-2 * top + 0.84) / 14 - 0.01, h + peak + 0.215),
            0.192,
            roof,
            8,
            0.155,
        )
    # 굴뚝의 덮개돌과 두 개의 연도.
    u, v = 0.262 * w, 0.035 * d
    z = h + peak * local.uniform(1.047, 1.255)
    box(u, v, (h + z) * 0.5, 0.811, 0.714, z - h, damp)
    for k in (-0.337, -0.113):
        box(u, v, z + k, 0.953, 0.861, 0.107, ashlar)
    for j in (-1, 1):
        box(u + j * 0.199, v, z + 0.19, 0.32, 0.514, 0.45, stone)
        box(u + j * 0.199, v, z + 0.418, 0.367, 0.57, 0.091, ashlar)
        box(u + j * 0.199, v, z + 0.468, 0.216, 0.35, 0.015, shadow)

    # 현관과 돌계단, 문 경첩과 둥근 손잡이.
    door = -0.241 * w if shop else 0
    for side in (-1, 1):
        box(side * w * 0.48, front, 1.78, 0.238, 0.355, 2.62, wood)
        box(side * w * 0.279, -front, 1.76, 0.154, 0.208, 2.46, wood)
        window(side * w * 0.14, -front, 1.83, 0.9, 1.25, 2, False)
        box(door + side * 0.735, front - 0.144, 1.51, 0.166, 0.328, 2.49, wood)
        for j in range(4):
            box(
                side * (w / 2 + 0.064), front - 0.057, 0.82 + 0.383 * j, 0.317, 0.429, 0.346, ashlar
            )
    box(door, front - 0.16, 2.72, 1.75, 0.354, 0.213, wood)
    for i in range(8):
        box(door + (i - 3.5) * 0.164, front - 0.188, 1.511, 0.161, 0.17, 2.191, paint)
    for z in (0.745, 2.29):
        box(door - 0.17, front - 0.294, z, 0.957, 0.058, 0.085, iron)
        for j in range(4):
            u = door - 0.556 + 0.232 * j
            beam(p(u, front - 0.352, z), p(u, front - 0.312, z), 0.026, brass, 7)
    for j in range(12):

        def ring(k):
            return p(
                door + 0.421 + 0.088 * sin(tau * k / 12),
                front - 0.337,
                1.46 + 0.11 * cos(tau * k / 12),
            )

        beam(ring(j), ring(j + 1), 0.019, brass, 5)
    for j in range(4):
        box(
            door,
            front - 0.49 - j * 0.309,
            0.212 - 0.156 * j,
            1.85 + 0.113 * j,
            0.307,
            0.478,
            ashlar,
        )
    box(door + 0.977, front - 0.231, 2.207, 0.237, 0.46, 0.071, iron)
    for z in (1.78, 2.158):
        box(door + 0.977, front - 0.431, z, 0.292, 0.28, 0.065, iron)
    box(door + 0.977, front - 0.431, 1.97, 0.204, 0.202, 0.323, glow)
    for i in (-1, 1):
        box(door + 0.977 + i * 0.111, front - 0.546, 1.97, 0.027, 0.034, 0.36, iron)

    if shop:
        # 가게 진열대와 처지는 천막.
        center = w * 0.175
        for j in (-1, 1):
            window(center + j * 0.703, front, 1.82, 1.18, 1.42, 0, False, True)
            u = center + j * 1.747
            box(u, front - 1.581, 1.118, 0.121, 0.122, 2.64, wood)
            brace(u, front - 1.586, 1.86, u, front - 1, 2.414)
            brace(u, front - 0.23, 2.8, u, front - 1.6, 2.385, 0.075)
        for i in range(11):
            u = center + (i - 5.5) * 0.322
            mat = signcloth if i % 2 else render
            for j in range(5):

                def awning(du, t):
                    return p(
                        u + du, front - 0.25 - 1.413 * t, 2.825 - 0.479 * t - 0.118 * sin(pi * t)
                    )

                g.face(
                    g.points(
                        [
                            awning(0, j / 5),
                            awning(0, (j + 1) / 5),
                            awning(0.322, (j + 1) / 5),
                            awning(0.322, j / 5),
                        ]
                    ),
                    mat,
                )
            box(u + 0.161, front - 1.665, 2.241, 0.32, 0.022, 0.22, mat)
        box(center, front - 0.917, 0.49, 3.14, 0.66, 0.996, boards)
        box(center, front - 0.917, 1.031, 3.354, 0.822, 0.115, cedar)
        for j in range(4):
            u = center + (j - 1.5) * 0.773
            box(u, front - 0.927, 1.158, 0.741, 0.681, 0.166, wood)
            for k in range(17):
                fruit(
                    *p(
                        u + 0.135 * (k % 5 - 2) + local.uniform(-0.012, 0.012),
                        front - 0.93 + 0.141 * ((k // 5) % 3 - 1),
                        1.286 + 0.103 * (k // 15),
                    ),
                    0.062,
                    [rust, gold, moss, ochre][j]
                )
        # 철제 돌출 간판과 황동 문장.
        u = -0.433 * w
        brace(u, front - 0.026, 3.73, u, front - 1.641, 3.73, 0.058, iron)
        brace(u, front - 0.39, 4.231, u, front - 1.32, 3.73, 0.044, iron)
        for j in (-1, 1):
            brace(
                u, front - 1.176 + j * 0.311, 3.73, u, front - 1.176 + j * 0.311, 3.368, 0.02, iron
            )
            box(u, front - 1.176, 2.97 + j * 0.379, 0.159, 0.961, 0.08, brass)
        box(u, front - 1.176, 2.97, 0.123, 0.901, 0.724, paint)
        for t in (-1, 1):
            for j in range(4):

                def corner(k):
                    return p(
                        u + t * 0.071,
                        front - 1.176 + 0.281 * cos(pi * k / 2),
                        2.97 + 0.316 * sin(pi * k / 2),
                    )

                beam(corner(j), corner(j + 1), 0.031, brass, 4)
    else:
        for side in (-1, 1):
            u = side * 0.312 * w
            window(u, front, 1.736, 1.025, 1.245, 0, True, local.random() < 0.33)
            if close:
                box(u, front - 0.38, 0.934, 1.411, 0.43, 0.267, boards)
                for k in range(6):
                    thicket(*p(u + 0.195 * (k - 2.5), front - 0.38, 1.038), 0.32)
                    for j in range(3):
                        flower(
                            *p(
                                u + 0.193 * (k - 2.5) + local.uniform(-0.086, 0.086),
                                front - 0.40 + local.uniform(-0.138, 0.113),
                                local.uniform(1.228, 1.393),
                            ),
                            local.uniform(0.028, 0.059),
                            local.choice((wine, wine, ivory, gold))
                        )
        for t in (-1, 1):
            brace(t * 0.891, front - 0.13, 1.89, t * 0.891, front - 0.895, 2.458)
        pts = [
            p(u, front - v, z)
            for u, v, z in (
                (-1.13, 0.19, 2.814),
                (-1.13, 1.079, 2.47),
                (1.13, 1.079, 2.47),
                (1.13, 0.19, 2.814),
            )
        ]
        prism(pts, (0, 0, 0.098), roof)
    if close:
        for j in range(2):
            u = (-1 if shop else 1) * (0.425 * w - 0.399 * j)
            v = front - 0.87 - j * 0.664
            cx, cy, _ = p(u, v, 0)
            b = elevation(cx, cy) - 0.088
            r = 0.408 - 0.073 * j
            lathe(
                cx,
                cy,
                [(b, r * 0.81), (b + 0.32, r), (b + 0.717, r), (b + 0.992, r * 0.813)],
                boards,
                14,
            )
            for k, radius in ((0.086, 0.894), (0.313, 1.047), (0.734, 1.041), (0.928, 0.905)):
                lathe(cx, cy, [(b + k, r * radius), (b + k + 0.046, r * radius)], iron, 14, False)

    # 집 앞 돌길 경계, 나무 상자와 장작더미. 높이는 실제 지형을 따른다.
    if not close:
        return

    def height(u, v):
        cx, cy, _ = p(u, v, 0)
        return elevation(cx, cy) - base

    def crate(u, v, b, size):
        half = size * 0.5
        box(u, v, b + half, size, size, size, boards)
        for side in (-1, 1):
            for t in (-1, 1):
                box(u + side * half, v + t * half, b + half, 0.083, 0.084, size + 0.05, wood)
                box(
                    u,
                    v + side * (half + 0.018),
                    b + half + t * (half - 0.047),
                    size,
                    0.081,
                    0.096,
                    cedar,
                )
                box(
                    u + side * (half + 0.018),
                    v,
                    b + half + t * (half - 0.047),
                    0.08,
                    size,
                    0.094,
                    cedar,
                )
            brace(
                u - half,
                v + side * (half + 0.036),
                b + 0.066,
                u + half,
                v + side * (half + 0.036),
                b + size - 0.066,
                0.052,
                wood,
            )
        for t in (-1, 1):
            box(u + t * half * 0.75, v, b + size + 0.018, 0.08, size, 0.068, wood)

    for side in (-1, 1):
        u = side * (w * 0.5 + 0.42)
        for j in range(13):
            v = front + j * d / 13
            box(u, v, height(u, v) - 0.035, 0.311, d / 13 - 0.024, 0.212, ashlar if j % 3 else damp)
        for i in range(55):
            v = local.uniform(front, d * 0.5)
            u1 = u + side * local.uniform(0.19, 0.76)
            thicket(*p(u1, v, height(u1, v) - 0.068), local.uniform(0.18, 0.63))
    if shop:
        for j, (u, v) in enumerate(
            (
                (w / 2 + 0.07, front - 0.98),
                (w / 2 + 0.87, front - 1.19),
                (w / 2 + 0.65, front - 0.38),
            )
        ):
            b = height(u, v) - 0.035
            crate(u, v, b, 0.692)
            if j == 2:
                crate(u - 0.04, v, b + 0.728, 0.533)
    else:
        u, v = w * 0.5 + 0.63, front + 1.065
        for i in range(5):
            for j in range(7 - i):
                t = v + (j + i * 0.5) * 0.185
                b = height(u, v) + 0.105 + i * 0.158
                end = u + 0.42 + local.uniform(-0.053, 0.069)
                beam(p(u - 0.393, t, b), p(end, t, b), 0.091, wood, 9)
                beam(p(end - 0.004, t, b), p(end + 0.011, t, b), 0.073, cedar, 9)
        for j in range(2):
            u = -w * 0.473
            v = front - 0.97 - j * 0.67
            crate(u, v, height(u, v) - 0.012, 0.566)
    for j in range(16):
        u = w * 0.5 + 0.56
        v = front - 0.02 - j * 0.341
        if abs(p(u, v, 0)[1] + 37) < 2.1:
            break
        box(u, v, height(u, v) - 0.061, 0.246, 0.324, 0.204, damp if j % 4 else ashlar)
        if j % 2 == 0:
            thicket(*p(u + 0.237, v, height(u + 0.237, v) - 0.074), local.uniform(0.2, 0.43))


lots = []


def borough():
    bridge()
    plots = [
        (-16, -25),
        (-26, -24),
        (-37, -24),
        (-47, -25),
        (-39, 59),
        (-29, -11),
        (-42, -10),
        (-55, -11),
        (-34, 3),
        (-47, 4),
        (-41, 17),
        (-55, 19),
        (-34, 33),
        (-46, 35),
        (-30, 47),
        (-14, 47),
        (0, 47),
        (13, 48),
        (40, -23),
        (52, -24),
        (64, -23),
        (52, -10),
        (61, 3),
        (65, -10),
        (-13, -47),
        (-25, -48),
        (-36, -48),
        (-48, -46),
        (-41, -63),
        (-29, -65),
        (29, -50),
        (42, -48),
        (54, -48),
        (24, -63),
        (36, -67),
        (48, -66),
        (20, -80),
        (33, -83),
        (-32, -82),
    ]
    for i, (x, y) in enumerate(plots):
        lots.append((x, y))
        a = rand(-0.095, 0.095) + (0 if -51 < y < -19 else choice([0, pi / 2, -pi / 2]))
        cottage(x, y, a, rand(0.93, 1.09), i % 4 != 1)
    # 다리에서 성문으로 이어지는 석축.
    for i in range(18):
        y = -35 + i * 0.42
        block(0, y, 1.61, 5.7, 0.42, 2.96, road)
        for sign in (-1, 1):
            block(2.97 * sign, y, 1.9, 0.32, 0.418, 3.67, trim)
    for i, x in enumerate((-39, -33, -27, -22)):
        y = -31
        z = elevation(x, y)
        for dx in (-1.9, 1.9):
            for dy in (-1, 1):
                beam((x + dx, y + dy, z - 0.6), (x + dx, y + dy, z + 2.5 + dy * 0.3), 0.083, wood)
        block(x, y, z + 0.91, 4, 2, 0.21, cedar)
        for j in range(8):
            u = x - 2 + j * 0.5
            mat = render if j % 2 else (wine if i % 2 else green)
            g.face(
                g.points(
                    [
                        (u, y - 1.25, z + 2.17),
                        (u + 0.5, y - 1.25, z + 2.17),
                        (u + 0.5, y + 1.25, z + 2.91),
                        (u, y + 1.25, z + 2.91),
                    ]
                ),
                mat,
            )
            block(u + 0.25, y - 1.25, z + 2.01, 0.5, 0.06, 0.34, mat)
            block(u + 0.25, y, z + 1.079, 0.482, 0.89, 0.14, boards)
            for k in range(8):
                fruit(
                    u + 0.146 + 0.21 * (k % 2),
                    y + 0.185 * (k // 2 - 1.5),
                    z + 1.19,
                    0.081,
                    [rust, gold, moss][(i + j) % 3],
                )


def spruce(x, y, z, h, detail):
    # 가지의 3차원 방향에 따라 마스크의 두 축을 잡는다. 원경에는 가지 수를 줄인다.
    beam((x, y, z - 0.65), (x, y, z + h * 0.98), 0.016 * h, wood, 6 if detail else 4, 0.008)
    count = 86 if detail else 29
    width = h * rand(0.155, 0.239)
    phi = rand(0, tau)
    for k in range(count):
        t = k / count
        a = k * 2.4 + phi
        b = z + h * (0.12 + 0.868 * t)
        length = (1 - 0.9 * t) * width * rand(0.78, 1.29)
        dx, dy = cos(a) * length, sin(a) * length
        dz = (0.85 * t - 0.28) * length + h * 0.022
        if detail and k % 3 == 0:
            beam((x, y, b), (x + 0.88 * dx, y + 0.88 * dy, b + dz * 0.88), 0.027, wood, 4, 0.007)
        for v, w in ((0.68, 0.24), (-0.12, 0.66)) if detail else ((0.68, 0.75),):
            cx, cy, cz = -v * dy, v * dx, w * length
            p = [
                (x - cx, y - cy, b - cz),
                (x + cx, y + cy, b + cz),
                (x + dx + cx, y + dy + cy, b + dz + cz),
                (x + dx - cx, y + dy - cy, b + dz - cz),
            ]
            ids = g.points(p)
            g.wind.update(zip(ids, (0, 0, 0.65 + 0.32 * t, 0.65 + 0.32 * t)))
            g.face(ids, leaf, [(0.276, 0.216), (0.68, 0.216), (0.68, 0.593), (0.276, 0.593)])


grass = material("Bermuda", (1, 1, 1), 0.82)
scales[grass] = 1
mask = bpy.data.images.load(str(MAPS / "grass_bermuda_01_Alpha.jpg"))
mask.colorspace_settings.name = "Non-Color"
blade_color = pixels(bpy.data.images.load(str(MAPS / "grass_bermuda_01_Diffuse.jpg")))
spray = texture(
    grass,
    "Base Color",
    packed("Meadow", blade_color[:, :, :3] * (0.69, 0.84, 0.49), pixels(mask)[:, :, 0]),
)
grass.node_tree.links.new(
    spray.outputs["Alpha"], grass.node_tree.nodes.get("Principled BSDF").inputs["Alpha"]
)
normal = bpy.data.images.load(str(MAPS / "grass_bermuda_01_nor_gl.jpg"))
normal.colorspace_settings.name = "Non-Color"
texture(grass, "Normal", normal)
tufts = []
for _, v, f, uv in source_meshes("grass_bermuda_01"):
    if 0.059 < v[:, 2].max() and len(f) < 40:
        v[:, 2] -= v[:, 2].min()
        tufts.append(((v / v[:, 2].max()).tolist(), [(list(ids), uv[ids].tolist()) for ids in f]))
assert tufts


def thicket(x, y, z, h):
    vs, faces = choice(tufts)
    angle = rand(0, tau)
    a, b = cos(angle), sin(angle)
    h = min(h, 0.54)
    width = h * rand(0.88, 1.43)
    row = g.points(
        [(x + width * (i * a - j * b), y + width * (i * b + j * a), z + h * k) for i, j, k in vs]
    )
    g.wind.update((i, min(1, max(0, v[2])) ** 1.75 * min(h * 1.6, 0.72)) for i, v in zip(row, vs))
    for ids, uv in faces:
        g.face([row[i] for i in ids], grass, uv, True)


def verge():
    state = rng.getstate()
    rng.seed(644)
    for i in range(375):
        x, y = rand(-52, 49), rand(-81, -10)
        if abs(x - channel(y)) < 9 or abs(y + 37) < 2.6 or (-52 < x < -9 and -43 < y < -26):
            continue
        if any(abs(x - u) < w and abs(y - v) < d for u, v, w, d in courts):
            continue
        if hypot(x, y - 11) < 27 or (abs(x) < 4 and y > -34):
            continue
        for j in range(12):
            u, v = x + rand(-1.36, 1.36), y + rand(-0.63, 0.63)
            thicket(u, v, elevation(u, v) - 0.042, rand(0.135, 0.37))
    rng.setstate(state)


def ivy():
    # 곡면에 맞춰 자라는 줄기와 덩굴 잎. 창과 인접한 구역은 비워 둔다.
    vine = random.Random(610)
    for x, y, r, z in (
        (-15, -2, 4.15, 22),
        (15, -2, 4.42, 23),
        (-15, 24, 3.8, 24),
        (15, 24, 3.8, 22),
    ):
        for axis in (-2.5, -1.47, -0.54, 0.48, 1.39, 2.62):
            if vine.random() < 0.26:
                continue
            span = vine.uniform(3, 9)
            for j in range(7):
                length = span * vine.uniform(0.39, 1)
                offset = axis + vine.uniform(-0.153, 0.153)
                count = int(length * 7)
                last = None
                for k in range(count):
                    h = z - 0.28 - 0.14 * k
                    theta = offset + 0.05 * sin(k * 0.19 + j) + 0.023 * cos(k * 0.24)
                    u, v = sin(theta), -cos(theta)
                    rad = r + 0.012 + (0.111 if h < z - 7 else 0)
                    point = (x + u * rad, y + v * rad, h)
                    if last:
                        beam(last, point, 0.018, wood, 4, caps=False)
                    last = point
                    for side in (-1, 1):
                        w = vine.uniform(0.078, 0.18) * (1 - 0.41 * k / count)
                        b = side * w
                        p, q, _ = point
                        end = (p + u * w - v * b, q + v * w + u * b, h - 1.8 * w)
                        mid = (
                            p + u * w * 0.87 - v * b * 0.42,
                            q + v * w * 0.87 + u * b * 0.42,
                            h - w * 0.72,
                        )
                        a, c, d = mid
                        g.face(
                            g.points(
                                [
                                    point,
                                    (a + v * w * 0.71, c - u * w * 0.71, d),
                                    end,
                                    (a - v * w * 0.71, c + u * w * 0.71, d),
                                ]
                            ),
                            sedge,
                            [(0.559, 0.18), (0.528, 0.43), (0.559, 0.647), (0.606, 0.43)],
                        )


def woodland():
    rng.seed(2731)
    crags()
    fauna()
    ivy()
    verge()
    for i in range(810):
        x, y = rand(-97, 97), rand(-87, 99)
        if any(hypot(x - u, y - v) < 7.3 for u, v in lots):
            continue
        if (abs(x) < 54 and y < 51) or abs(x - channel(y)) < 10:
            continue
        if y < 0 and abs(x) < 65:
            continue
        spruce(x, y, elevation(x, y) - 0.54, rand(5.3, 16), False)
    for i in range(240):
        x, y = rand(-58, 52), rand(-83, 54)
        if abs(x - channel(y)) < 10 or (abs(x) < 19 and y < 0) or abs(y + 37) < 4:
            continue
        if min(abs(x - a) for a in (-49, -32, -19, 28, 44)) < 4 and y < 0:
            continue
        if any(hypot(x - u, y - v) < 7.25 for u, v in lots):
            continue
        if hypot(x, y - 11) < 21:
            continue
        spruce(x, y, elevation(x, y) - 0.56, rand(5, 14), True)
    for x, y, h in [
        (-20, -74, 11),
        (-17, -53, 8),
        (-23, -17, 9),
        (24, -43, 8),
        (18, -28, 7),
        (-27, -5, 11),
        (30, 14, 12),
        (-29, 19, 8),
        (10, -78, 8),
    ]:
        spruce(x, y, elevation(x, y), h, True)
    for i in range(3140):
        y = rand(-95, -16)
        x = channel(y) + choice((-1, 1)) * rand(8.45, 12.76)
        z = elevation(x, y) - 0.11
        h = rand(0.15, 0.68)
        thicket(x, y, z, h)
    for i in range(2690):
        x, y = rand(-23, -11), rand(-73, -56)
        thicket(x, y, elevation(x, y) - 0.041, rand(0.22, 0.52))
    for i in range(360):
        a = rand(0, tau)
        r = rand(17.5, 27)
        x, y = r * sin(a), 11 - r * cos(a)
        if abs(x) > 4:
            thicket(x, y, elevation(x, y) - 0.15, rand(0.45, 1.9))


def seal_scan(data):
    bm = bmesh.new()
    bm.from_mesh(data)
    # 연결이 세 갈래 이상인 스캔 조각은 주변 한 겹까지 들어내 독립 경계로 만든다.
    for _ in range(8):
        bad = [v for v in bm.verts if not v.is_manifold]
        if not bad:
            break
        bmesh.ops.delete(bm, geom=bad, context="VERTS")
    rim = [e for e in bm.edges if e.is_boundary]
    if rim:
        seen = set()
        for edge in rim:
            if edge in seen:
                continue
            loop = []
            e = edge
            v = e.link_loops[0].vert
            while e not in seen:
                seen.add(e)
                loop.append(v)
                v = e.other_vert(v)
                e = next(k for k in v.link_edges if k.is_boundary and k != e)
            n = len(loop)
            if n <= 12:
                f = bm.faces.new(list(reversed(loop)))
                f.material_index = 1
                bmesh.ops.triangulate(bm, faces=[f])
                continue
            # 절벽은 열린 정면 스캔이다. 긴 경계는 한 장의 평면으로 메우지 않고,
            # 뒷면 쪽으로 좁아지는 암반을 만든다. 뒤쪽의 절리는 타일 재질로 이어진다.
            front = np.array([v.co[:] for v in loop])
            center = (front.max(0) + front.min(0)) * 0.5
            depth = np.ptp(front, axis=0)[1]
            back = front.max(0)[1] + depth * 0.16
            center[1] = back + 0.22 * depth
            center[2] -= 0.15 * np.ptp(front, axis=0)[2]
            avg = front.copy()
            last = loop
            for step in range(1, 4):
                avg = (np.roll(avg, 1, 0) + 2 * avg + np.roll(avg, -1, 0)) * 0.25
                t = step / 3
                shoulder = avg + (center - avg) * 0.32 * t * t
                shoulder[:, 1] = (
                    front[:, 1] * (1 - t)
                    + back * t
                    + depth * 0.035 * np.sin(np.arange(n) * 0.52) * t
                )
                ring = [bm.verts.new(tuple(p)) for p in shoulder]
                for i in range(n):
                    bm.faces.new((last[i], last[i - 1], ring[i - 1], ring[i])).material_index = 1
                last = ring
            tip = bm.verts.new(tuple(center))
            for i in range(n):
                bm.faces.new((last[i], last[i - 1], tip)).material_index = 1
        bmesh.ops.triangulate(bm, faces=[f for f in bm.faces if len(f.verts) > 3])
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    assert all(e.is_manifold and e.is_contiguous for e in bm.edges)
    assert all(v.is_manifold for v in bm.verts)
    assert bm.calc_volume(signed=True) > 0
    bm.to_mesh(data)
    bm.free()
    data.update()


def scan_set(asset, faces):
    # 스캔 원본의 UV, 탄젠트 공간 노멀 및 재질을 유지하면서 실시간용으로 단순화한다.
    bpy.ops.object.select_all(action="DESELECT")
    bpy.ops.import_scene.gltf(filepath=str(MAPS / asset / (asset + ".gltf")))
    result = []
    for obj in sorted(bpy.context.selected_objects, key=lambda o: o.name):
        if obj.type != "MESH":
            continue
        bpy.context.view_layer.objects.active = obj
        # glTF는 같은 위치라도 UV 이음매에서 정점을 나눈다. 분리된 채로 축소하면
        # 양쪽이 다른 모서리를 지워 틈이 생긴다. 루프 UV는 보존하고 위치만 용접한다.
        bm = bmesh.new()
        bm.from_mesh(obj.data)
        bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=0.00001)
        bm.to_mesh(obj.data)
        bm.free()
        obj.data.update()
        dec = obj.modifiers.new("Screen budget", "DECIMATE")
        dec.ratio = min(1, faces / len(obj.data.polygons))
        dec.use_collapse_triangulate = True
        bpy.ops.object.modifier_apply(modifier=dec.name)
        data = obj.data
        mat = data.materials[0]
        mat.name = asset
        mat.use_backface_culling = True
        data.materials.append(rock)
        seal_scan(data)
        verts = [tuple(v.co) for v in data.vertices]
        uv = data.uv_layers.active.data
        polys = [
            (
                list(f.vertices),
                None if f.material_index else [tuple(uv[j].uv) for j in f.loop_indices],
            )
            for f in data.polygons
        ]
        result.append((verts, polys, mat))
        bpy.data.objects.remove(obj, do_unlink=True)
    return result


def place_scan(source, x, y, z, width, depth, height, angle):
    verts, polys, mat = source
    v = np.array(verts)
    v = ((v - v.min(axis=0)) / np.ptp(v, axis=0) - 0.5) * (width, depth, height)
    a, b = cos(angle), sin(angle)
    points = g.points([(x + a * i - b * j, y + b * i + a * j, z + k) for i, j, k in v])
    for ids, uv in polys:
        g.face([points[j] for j in ids], rock if uv is None else mat, uv, True)


def escarpments(rocks, bluff):
    # 서로 맞닿는 단구 단면으로 절벽의 전면과 윗면을 잇는다.
    # 바위와 나무는 같은 단면의 꼭짓점에 고정해 절벽 아래가 비지 않게 한다.
    state = rng.getstate()
    rng.seed(4807)
    n = 516
    base = []
    for i in range(n):
        a = tau * i / n
        r = 122 + 8 * cos(5 * a) + 6 * sin(11 * a) + 2 * cos(27 * a) + rand(-1.5, 1.5)
        h = 36 + 13 * sin(4 * a + 1) + 8 * cos(9 * a) + 4 * sin(17 * a) + rand(-0.73, 0.73)
        base.append((r, h * (0.66 if sin(a) < -0.72 else 1)))
    last = None
    for j, (run, rise) in enumerate(
        [
            (-15, 0),
            (-6, 0.27),
            (-2, 0.32),
            (-1, 0.52),
            (0, 0.64),
            (7, 0.66),
            (9, 0.81),
            (10, 0.96),
            (16, 1),
            (28, 0.81),
            (52, 0.20),
        ]
    ):
        pts = []
        for i, (r, h) in enumerate(base):
            a = tau * i / n
            d = r + run + rand(-0.38, 0.38)
            z = h * rise + rand(-0.48, 0.48)
            pts.append((d * cos(a), d * sin(a), z))
        row = g.points(pts)
        if last:
            for i in range(n):
                g.face(
                    [last[i - 1], row[i - 1], row[i], last[i]],
                    moor if j in (2, 5, 8, 9, 10) else rock,
                    smooth=True,
                )
        last = row
        if j == 0:
            inner = row
        if j in (2, 5, 8):
            for i, (x, y, z) in enumerate(pts):
                if j == 5 and i % 13 == 0:
                    # 침식면의 뒤쪽은 단구 안에 묻고 바깥쪽에만 스캔의 요철을 드러낸다.
                    a = tau * i / n
                    place_scan(
                        bluff,
                        x - 5 * cos(a),
                        y - 5 * sin(a),
                        z * 0.79,
                        rand(18, 28),
                        rand(10, 16),
                        z * 0.68,
                        a - pi / 2 + rand(-0.23, 0.23),
                    )
                if i % 19 == 0:
                    size = rand(4.5, 9.3)
                    place_scan(
                        choice(rocks), x, y, z - 0.18 * size, 1.54 * size, size, size, rand(0, tau)
                    )
                elif sin(i * 0.122 + j) + rand(-0.86, 0.86) > 0.23:
                    spruce(x, y, z - 0.7, rand(4.2, 12.8), False)
    # 계곡을 감싸는 단구도 안팎을 지면 아래까지 이어서 고리 단면을 닫는다.
    for target in (last, inner):
        bottom = g.points([(g.vertices[k][0], g.vertices[k][1], -5) for k in target])
        for i in range(n):
            g.face([last[i - 1], bottom[i - 1], bottom[i], last[i]], rock)
        last = bottom
    for i in range(n):
        g.face([last[i - 1], inner[i - 1], inner[i], last[i]], rock)
    rng.setstate(state)


def overlook():
    # 서남쪽 능선의 전망대. 널판을 가로질러 목재 결이 이어지지 않도록 이음새를 엇갈린다.
    state = rng.getstate()
    rng.seed(8851)
    x, y, z = -68, -83, 32
    # 전망대 하부의 석조 기단과 돌출된 끝의 대각 버팀보.
    block(x, y, 17.85, 12.4, 9.13, 23.22, damp)
    block(x, y, 29.64, 13.98, 10.26, 0.36, ashlar)
    for side in (-1, 1):
        for j in range(5):
            u = x - 5.8 + 2.9 * j
            block(u, y + side * 4.62, 18, 0.88, 0.95, 22.86, stone)
            block(u, y + side * 4.7, 29.19, 1.08, 1.04, 0.38, trim)
    for j in range(33):
        split = x + rand(-2, 2)
        for left, right in [(x - 7, split), (split, x + 7)]:
            block(
                (left + right) / 2,
                y - 5 + j * 0.31,
                z + rand(-0.012, 0.012),
                right - left - 0.014,
                0.298,
                0.136,
                boards,
            )
    for j in range(9):
        u = x - 6.8 + 1.7 * j
        block(u, y, z - 0.26, 0.32, 10.45, 0.36, wood)
        for side in (-1, 1):
            v = y + side * 4.94
            block(u, v, z - 0.6875, 0.216, 0.208, 4.025, cedar)
            block(u, v, z + 1.37, 0.248, 0.247, 0.052, wood)
            if j < 8:
                block(u + 0.85, v, z + 1.06, 1.49, 0.132, 0.175, boards)
                block(u + 0.85, v, z + 0.42, 1.49, 0.088, 0.11, wood)
                beam((u, v, z - 1.9), (u + 1.7, v, z - 0.33), 0.127, wood)
                for h in (0.42, 1.06):
                    beam((u, v - 0.12, z + h), (u, v + 0.12, z + h), 0.032, shadow, 8)
    rng.setstate(state)


def pushcart(x, y):
    z = elevation(x, y)
    hub = z + 0.508
    beam((x, y - 0.94, hub), (x, y + 0.94, hub), 0.077, iron, 10)
    for sign in (-1, 1):
        v = y + sign * 0.76
        beam((x, v - 0.131, hub), (x, v + 0.131, hub), 0.126, wood, 10)

        def rim(t, r):
            return (x + r * cos(t), v, hub + r * sin(t))

        for i in range(24):
            a, b = pi * i / 12, pi * (i + 1) / 12
            beam(rim(a, 0.457), rim(b, 0.457), 0.058, cedar, 6)
            beam(rim(a, 0.511), rim(b, 0.511), 0.024, iron, 6)
            if i % 2 == 0:
                beam(rim(a, 0.094), rim(a, 0.45), 0.029, boards, 5)
        for j in range(3):
            block(x, y + sign * 0.563, z + 0.774 + j * 0.158, 2.13, 0.066, 0.147, boards)
            block(x + sign * 1.038, y, z + 0.774 + j * 0.158, 0.06, 1.038, 0.142, wood)
        for dx in (-0.91, 0.91):
            block(x + dx, y + sign * 0.603, z + 0.924, 0.096, 0.071, 0.645, cedar)
        beam(
            (x + 0.88, y + sign * 0.43, z + 0.635),
            (x - 2.12, y + sign * 0.41, z + 0.38),
            0.063,
            wood,
            6,
        )
        block(x - 1.18, y + sign * 0.416, z + 0.21, 0.11, 0.11, 0.57, wood)
    for j in range(7):
        block(x, y + (j - 3) * 0.15, z + 0.646, 2.11, 0.143, 0.108, boards)
    for i in range(6):
        u = x + (i % 3 - 1) * 0.602
        v = y + (-0.24 if i < 3 else 0.24)
        lathe(
            u,
            v,
            [
                (z + 0.69, 0.156),
                (z + 0.86, 0.24),
                (z + 1.18, 0.212),
                (z + 1.28, 0.085),
                (z + 1.38, 0.148),
                (z + 1.37, 0.012),
            ],
            reed,
            12,
        )
        lathe(u, v, [(z + 1.268, 0.103), (z + 1.307, 0.104)], wine, 10)


def street_life():
    state = rng.getstate()
    rng.seed(12061)
    pushcart(-26.43, -39.56)
    pushcart(-16.2, -32.76)
    # 집 앞의 낮은 석재 경계, 장작, 빗물받이, 도기와 화단.
    for x, y in [
        (-13.61, -31.66),
        (-20.27, -29.64),
        (-35.23, -40.59),
        (-41.7, -32.52),
        (-10.09, -27.7),
        (-16.4, -41.25),
        (-24.27, -56.8),
    ]:
        z = elevation(x, y)
        for j in range(5):
            u = x + (j - 2) * 0.425
            b = elevation(u, y)
            cut_stone(u, y, b + rand(0.205, 0.29), 0.417, 0.382, 0.405, stone, rand(-0.025, 0.025))
            cut_stone(u, y, b + rand(0.301, 0.33), 0.416, 0.411, 0.162, trim)
        for j in range(49):
            u, v = x + rand(-1.33, 1.33), y + rand(0.24, 0.74)
            b = elevation(u, v)
            thicket(u, v, b - 0.034, rand(0.23, 0.58))
            if j % 4 == 0:
                flower(u, v, b + rand(0.14, 0.2), rand(0.033, 0.062), choice((wine, ivory, gold)))
        for j in range(3):
            u = x - 0.82 + 0.51 * j
            v = y - 0.48 + rand(-0.04, 0.04)
            b = elevation(u, v) - 0.027
            h = rand(0.35, 0.61)
            lathe(
                u,
                v,
                [
                    (b, 0.12),
                    (b + h * 0.48, 0.207),
                    (b + h * 0.77, 0.183),
                    (b + h * 0.93, 0.117),
                    (b + h, 0.133),
                    (b + h, 0.108),
                    (b + h * 0.61, 0.123),
                    (b + h * 0.6, 0.001),
                ],
                (wine, green, ochre)[j],
                16,
            )
        for j in range(9):
            layer = 0 if j < 4 else 1 if j < 7 else 2
            v = y - 0.35 - (j - (0, 4, 7)[layer] + layer * 0.5) * 0.158
            u = x + 0.64
            b = elevation(u, v) + 0.057 + 0.136 * layer
            beam((u - 0.32, v, b), (u + rand(0.23, 0.41), v, b + 0.025), 0.079, wood, 8)
    # 벽과 포장 사이, 강둑 통로, 나무뿌리에 쌓인 돌 조각과 낙엽.
    for j in range(124):
        if j < 70:
            x = rand(-45, -14)
            y = choice((-33.04, -35.12, -38.84, -40.27)) + rand(-0.26, 0.26)
        else:
            x, y = choice(
                [
                    (-18, -31),
                    (-13, -30),
                    (-20, -27),
                    (-11, -27),
                    (-34, -42),
                    (-23, -57),
                    (-22, -73),
                    (-29, -33),
                ]
            )
            x += rand(-1.9, 1.9)
            y += rand(-1.6, 1.6)
        for k in range(23):
            a = rand(0, tau)
            r = rand(0.03, 1.26) ** 1.64
            u, v = x + cos(a) * r, y + sin(a) * r * 0.46
            b = elevation(u, v)
            if k % 4 == 0:
                size = rand(0.017, 0.074)
                ring = [
                    (
                        u + size * cos(i * tau / 4),
                        v + size * rand(0.48, 0.9) * sin(i * tau / 4),
                        b - 0.015,
                    )
                    for i in range(4)
                ]
                prism(ring, (0.008, 0, 0.017 + 0.38 * size), choice((rock, damp, ashlar)))
            else:
                l = rand(0.047, 0.15)
                dx, dy = l * cos(a), l * sin(a)
                h = b + 0.009
                ids = g.points(
                    [
                        (u, v, h),
                        (u + 0.4 * dx - 0.26 * dy, v + 0.4 * dy + 0.26 * dx, h + 0.011),
                        (u + dx, v + dy, h + 0.006),
                        (u + 0.4 * dx + 0.26 * dy, v + 0.4 * dy - 0.26 * dx, h + 0.014),
                    ]
                )
                g.face(ids[::-1], choice((rust, cedar, wood, moss)))
    for j in range(54):
        x = rand(-40.4, -22)
        y = choice((-32.45, -32.85, -33.18)) + rand(-0.16, 0.16)
        b = elevation(x, y)
        r = rand(0.036, 0.075)
        fruit(x, y, b + r * 0.69, r, choice((wine, rust, gold)))
    rng.setstate(state)


def market_lane():
    # 비에 젖은 적갈색 발판과 가판대 사이의 풀. 길 한가운데는 마차가 다닐 수 있게 비운다.
    state = rng.getstate()
    rng.seed(204)
    wet = mapped("weathered_brown_planks", "OiledLarch", 2.2, (0.37, 0.095, 0.046))
    shader = wet.node_tree.nodes.get("Principled BSDF")
    socket = shader.inputs["Roughness"]
    wet.node_tree.links.remove(socket.links[0])
    socket.default_value = 0.24
    for j in range(14):
        x = -37 + 0.256 * j
        y = -34.6 + rand(-0.075, 0.075)
        z = max(elevation(x, y + t) for t in (-1, 0, 1)) + 0.017
        block(x, y, z, rand(0.224, 0.249), rand(2.18, 2.48), 0.135, wet if j % 5 else boards)
        for t in (-0.96, 0.96):
            beam((x, y + t, z + 0.06), (x, y + t, z + 0.077), 0.018, shadow, 6)
    for i in range(1110):
        x = rand(-42, -19)
        y = choice((-32.53, -42.18)) + rand(-0.38, 0.38)
        thicket(x, y, elevation(x, y) - 0.046, rand(0.11, 0.41))
    rng.setstate(state)


def crags():
    rocks = scan_set("rock_moss_set_01", 420) + scan_set("rock_moss_set_02", 360)
    cliff = scan_set("coastal_cliff_02", 9200)[0]
    bluff = scan_set("rock_face_01", 1850)[0]
    for x, y, a in [
        (-14, -6, -0.22),
        (14, -6, 0.22),
        (-20, 10, -pi / 2),
        (20, 10, pi / 2),
        (0, 29, pi),
    ]:
        place_scan(cliff, x, y, 6.8, 21 if y < 0 else 34, 10, 14.2, a)
    for i in range(28):
        a = i * tau / 28
        x, y = 22 * sin(a), 11 - 20 * cos(a)
        if abs(x) > 8 or y > 0:
            place_scan(bluff, x, y, 6, rand(6, 10), rand(5, 8), rand(8, 15), a + rand(-0.37, 0.37))
    escarpments(rocks, bluff)
    for i in range(9):
        a = tau * i / 9
        place_scan(bluff, -68 + 6 * cos(a), -83 + 5 * sin(a), 14, 14, 13, rand(27, 31), a + pi / 2)
    talus = random.Random(145)
    for i in range(106):
        x = talus.choice((-1, 1)) * talus.uniform(5.6, 22)
        y = -11.4 + talus.uniform(-3.3, 3.1) + max(0, abs(x) - 16) * 0.57
        r = talus.uniform(1.75, 4.5)
        place_scan(
            talus.choice(rocks),
            x,
            y,
            elevation(x, y) + 0.086 * r,
            r,
            r * 1.14,
            r * 1.33,
            talus.uniform(0, tau),
        )
    for i in range(295):
        y = rand(-94, -14)
        x = channel(y) + choice((-1, 1)) * rand(7.2, 12.6)
        r = rand(0.37, 2.34)
        place_scan(choice(rocks), x, y, elevation(x, y), r, 1.23 * r, 0.79 * r, rand(0, tau))
    for i in range(126):
        a = rand(0, tau)
        x, y = 26 * sin(a), 11 - 24 * cos(a)
        if abs(x) > 6 or y > 0:
            r = rand(2.3, 6.4)
            place_scan(choice(rocks), x, y, elevation(x, y) + 0.08 * r, r, r * 1.36, r * 1.21, a)


def sky():
    hdr = bpy.data.images.load(str(MAPS / "alps_field_sky.hdr"))
    data = pixels(hdr)[:, :, :3]
    data /= max(0.0001, np.percentile(data, 94))
    # 원경도 직사광을 받는 무광 암반이다. 대기와 태양에 의한 색은 렌더러에서 더한다.
    sky_mat = material("AlpineRidge", (1, 1, 1), 0.96)
    scales[sky_mat] = 1
    albedo = np.maximum(data, 0) ** 0.86 * (0.59, 0.72, 0.88)
    texture(sky_mat, "Base Color", packed("Alps", albedo))
    # HDR에서 산 능선만 잘라 남긴다. 그 위는 실제 대기 패스의 태양과 구름이 보이는 빈 공간이다.
    # 이 파노라마의 하늘과 바위가 나뉘는 휘도는 94백분위로 정규화한 뒤 약 0.3이다.
    height, width = data.shape[:2]
    band = data[height // 2 : height * 2 // 3] @ np.float32([0.213, 0.715, 0.072])
    ridge = np.max(np.where(band < 0.30, np.arange(len(band))[:, None], 0), axis=0)
    ridge = np.median([np.roll(ridge, i) for i in range(-3, 4)], axis=0)
    count = width // 2
    crest = []
    for i in range(count):
        col = (width // 2 - 2 * i) % width
        h = max(1, min(ridge[col], ridge[col - 1]) - 2)
        crest.append(float(h / height))

    last = None
    for j in range(9):
        row = []
        for i, top in enumerate(crest):
            v = -0.065 + (top + 0.065) * j / 8
            # 원본 파노라마의 수직 화각을 유지한다.
            t = v * pi
            for _ in range(4):
                t = v * pi - 0.12 * sin(2 * t)
            a = tau * i / count
            # 고도가 높을수록 바깥쪽으로 물러나는 사면으로 만들어 수직 벽의 자체 음영을 피한다.
            radius = 248 + 298 * t + 5 * sin(9 * a + t * 11) + 2 * cos(31 * a - t * 7)
            row.append((radius * cos(t) * cos(a), radius * cos(t) * sin(a), radius * sin(t)))
        indices = g.points(row)
        if last:
            for i, top in enumerate(crest):
                k = (i + 1) % count
                u = 0.5 - i / count
                du = 1 / count
                dv = (top + 0.065) / 8
                dw = (crest[k] + 0.065) / 8
                g.face(
                    [last[i], indices[i], indices[k], last[k]],
                    sky_mat,
                    [
                        (u, 0.435 + (j - 1) * dv),
                        (u, 0.435 + j * dv),
                        (u - du, 0.435 + j * dw),
                        (u - du, 0.435 + (j - 1) * dw),
                    ],
                    True,
                )
        last = indices


def stag(x, y, a, scale, antlers):
    # 체간, 어깨, 주둥이는 폭과 높이가 다른 단면을 연결해 만든다.
    z = elevation(x, y)

    def p(u, v, k):
        return (
            x + scale * (u * cos(a) - v * sin(a)),
            y + scale * (u * sin(a) + v * cos(a)),
            z + scale * k,
        )

    def limb(points, m):
        prev = None
        for i, (u, v, h, r) in enumerate(points):
            center = Vector(p(u, v, h))
            lo = Vector(p(*points[max(0, i - 1)][:3]))
            hi = Vector(p(*points[min(i + 1, len(points) - 1)][:3]))
            tangent = (hi - lo).normalized()
            axis = Vector((-sin(a), cos(a), 0))
            side = tangent.cross(axis).normalized()
            up = side.cross(tangent)
            ring = g.points(
                [
                    tuple(center + r * scale * (up * cos(t) + side * sin(t)))
                    for t in (tau * j / 12 for j in range(12))
                ]
            )
            if prev:
                for j in range(12):
                    g.face([prev[j - 1], prev[j], ring[j], ring[j - 1]], m, smooth=True)
            else:
                for k in range(1, 11):
                    g.face([ring[0], ring[k + 1], ring[k]], m)
            prev = ring
        for k in range(1, 11):
            g.face([prev[0], prev[k], prev[k + 1]], m)

    def body(rings, m):
        prev = None
        for u, k, w, h in rings:
            ring = g.points(
                [p(u, w * cos(j * tau / 16), k + h * sin(j * tau / 16)) for j in range(16)]
            )
            if prev is not None:
                for j in range(16):
                    g.face([prev[j - 1], prev[j], ring[j], ring[j - 1]], m, smooth=True)
            prev = ring

    body(
        [
            (-0.91, 1.06, 0.03, 0.055),
            (-0.84, 1.06, 0.18, 0.26),
            (-0.66, 1.05, 0.29, 0.355),
            (-0.35, 1.04, 0.302, 0.327),
            (-0.06, 1.02, 0.316, 0.355),
            (0.26, 1.05, 0.31, 0.4),
            (0.46, 1.09, 0.27, 0.376),
            (0.62, 1.13, 0.22, 0.27),
            (0.72, 1.19, 0.08, 0.11),
        ],
        coat,
    )
    limb(
        [
            (0.37, 0, 1.09, 0.265),
            (0.48, 0, 1.25, 0.25),
            (0.59, 0, 1.41, 0.204),
            (0.69, 0, 1.54, 0.169),
            (0.739, 0, 1.68, 0.135),
            (0.8, 0, 1.83, 0.117),
        ],
        coat,
    )
    body(
        [
            (0.64, 1.82, 0.04, 0.04),
            (0.78, 1.84, 0.148, 0.19),
            (0.94, 1.83, 0.13, 0.147),
            (1.04, 1.78, 0.113, 0.118),
            (1.22, 1.71, 0.082, 0.067),
            (1.28, 1.71, 0.048, 0.056),
        ],
        coat,
    )
    lump(*p(1.24, 0, 1.73), 0.056 * scale, 0.081 * scale, 0.05 * scale, shadow, 9, 0.015, True)
    limb([(-0.81, 0, 1.24, 0.092), (-0.98, 0, 1.06, 0.027)], ivory)
    for s in (-1, 1):
        v = s * 0.16
        for u in (-0.58, 0.42):
            foot = u + s * 0.146
            leg = (
                [(u, v, 1.12, 0.146), (u - 0.04, v, 0.79, 0.088), (u - 0.068, v, 0.5, 0.054)]
                if u > 0
                else [(u, v, 1.13, 0.16), (u + 0.119, v, 0.73, 0.115), (u - 0.14, v, 0.44, 0.054)]
            )
            h = (elevation(*p(foot, v, 0)[:2]) - z) / scale
            limb(leg + [(foot, v, h + 0.097, 0.035)], coat)
            limb([(foot, v, h + 0.12, 0.049), (foot + 0.041, v, h - 0.035, 0.063)], shadow)
        limb(
            [
                (0.776, v * 0.53, 1.91, 0.046),
                (0.68, v * 1.37, 2.014, 0.065),
                (0.61, v * 1.86, 2.077, 0.009),
            ],
            coat,
        )
        lump(
            *p(0.962, v * 0.83, 1.856),
            0.025 * scale,
            0.021 * scale,
            0.022 * scale,
            shadow,
            8,
            0.01,
            True
        )
        if antlers:
            limb(
                [
                    (0.83, v * 0.46, 1.94, 0.039),
                    (0.72, v * 1.33, 2.16, 0.038),
                    (0.46, v * 2.25, 2.36, 0.029),
                    (0.23, v * 2.82, 2.56, 0.022),
                    (0.31, v * 2.93, 2.86, 0.004),
                ],
                cedar,
            )
            for j in range(3):
                u = 0.73 - 0.22 * j
                limb(
                    [
                        (u, v * (1.32 + j * 0.73), 2.15 + 0.185 * j, 0.026),
                        (u + 0.12, v * (1.56 + j * 0.7), 2.29 + 0.21 * j, 0.019),
                        (u + 0.13, v * (1.78 + j * 0.65), 2.43 + 0.23 * j, 0.003),
                    ],
                    cedar,
                )


def fauna():
    stag(-14.9, -62, 0.12, 1.02, True)
    stag(-15.6, -64.4, -0.28, 0.85, False)
    stag(-17.6, -61.5, -0.72, 0.72, False)
    for x, y in ((1, -66), (-0.45, -67.1), (9, -47), (10.55, -47.4)):
        lump(x, y, 0.134, 0.58, 0.303, 0.278, ivory, 14, 0.024, True)
        for side in (-1, 1):
            lump(x - 0.1, y + side * 0.194, 0.265, 0.474, 0.123, 0.17, ivory, 11, 0.04, True)
        pts = [
            (x + 0.29, y, 0.203),
            (x + 0.285, y, 0.42),
            (x + 0.17, y, 0.71),
            (x + 0.22, y, 0.9),
            (x + 0.36, y, 0.95),
        ]
        for u, v in zip(pts, pts[1:]):
            beam(u, v, 0.079, ivory, 10, 0.073)
        lump(x + 0.37, y, 0.94, 0.132, 0.092, 0.106, ivory, 10, 0.016, True)
        beam((x + 0.465, y, 0.924), (x + 0.623, y, 0.88), 0.059, ochre, 9, 0.021)
        for s in (-1, 1):
            lump(x + 0.432, y + s * 0.077, 0.952, 0.021, 0.014, 0.018, shadow, 6, 0.01, True)
        for rad in (0.86, 1.17, 1.69):
            for i in range(28):
                t = tau * i / 28
                u = t + 0.176
                g.face(
                    g.points(
                        [
                            (x + r * cos(b), y + r * sin(b), 0.009)
                            for r, b in ((rad, t), (rad + 0.019, t), (rad + 0.019, u), (rad, u))
                        ]
                    ),
                    trim,
                )
    for i in range(19):
        x, y, z = rand(-44, -19), rand(-18, 13), rand(30, 45)
        s = rand(0.48, 0.94)
        lift = rand(-0.32, 0.48)
        for side in (-1, 1):
            pts = [
                (x + side * s * u, y + s * v, z + s * k)
                for u, v, k in (
                    (0, -0.18, 0),
                    (0.48, -0.16, 0.16),
                    (1, -0.38, lift),
                    (0.46, 0.08, 0.11),
                    (0, 0.11, 0),
                )
            ]
            g.face(g.points(pts[:3]), shadow)
            g.face(g.points([pts[0], pts[2], pts[3], pts[4]]), shadow)
        beam((x, y - 0.32 * s, z), (x, y + 0.25 * s, z), 0.066, shadow, 6, 0.031)


# glTF 파일 안에서 같은 재질과 텍스처를 공유한다. 하늘은 그림자 설정이 별도다.
for name, makers in (
    (
        "Citadel",
        (castle, borough, land, horizon, overlook, market_lane, square, shade_trees, street_life),
    ),
    ("Wilds", (woodland,)),
    ("Vault", (sky,)),
):
    g = Mesh("SM_" + name)
    for make in makers:
        make()
    g.finish()


def finalize_materials(path):
    # Blender의 혼합 재질을 실제 잎의 피복 마스크로 내보낸다. 절벽 스캔의 IOR 1.45와
    # 반사율 배율은 표준 비금속 F0(0.04)에 근접해 glTF 기본값으로 표현한다.
    raw = path.read_bytes()
    length = struct.unpack_from("<I", raw, 12)[0]
    doc = json.loads(raw[20 : 20 + length])
    for mat in doc["materials"]:
        if mat["name"] in ("SilverFir", "Sedge", "Alder", "Bermuda"):
            mat.update(alphaMode="MASK", alphaCutoff=0.29)
        if mat["name"] == "coastal_cliff_02" and "extensions" in mat:
            ext = mat["extensions"]
            ior = ext.pop("KHR_materials_ior")["ior"]
            spec = ext.pop("KHR_materials_specular")["specularColorFactor"]
            assert all(abs(((ior - 1) / (ior + 1)) ** 2 * v - 0.04) < 0.003 for v in spec)
            if not ext:
                del mat["extensions"]
    used = [
        ext
        for ext in doc.get("extensionsUsed", [])
        if ext not in ("KHR_materials_ior", "KHR_materials_specular")
    ]
    for mat in doc["materials"]:
        if mat["name"] in relief_materials:
            mat.pop("alphaMode", None)
            mat.pop("alphaCutoff", None)
            mat.setdefault("extensions", {})["ROCKS_parallax"] = {}
            if "ROCKS_parallax" not in used:
                used.append("ROCKS_parallax")
        if mat["name"] in ("Alder", "SilverFir", "Bermuda"):
            mat.setdefault("extensions", {})["ROCKS_wind_foliage"] = {}
            if "ROCKS_wind_foliage" not in used:
                used.append("ROCKS_wind_foliage")
        if mat["name"] == "WindCloth":
            mat.setdefault("extensions", {})["ROCKS_wind_cloth"] = {}
            used.append("ROCKS_wind_cloth")
    if used:
        doc["extensionsUsed"] = used
    else:
        doc.pop("extensionsUsed", None)
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    data = raw[20 + length :]
    path.write_bytes(
        struct.pack("<4sIII4s", b"glTF", 2, 20 + len(text) + len(data), len(text), b"JSON")
        + text
        + data
    )


export()
finalize_materials(OUTPUT / "SM_Citadel.glb")
finalize_materials(OUTPUT / "SM_Wilds.glb")
