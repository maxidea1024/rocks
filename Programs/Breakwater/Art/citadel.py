"""The Vale of Rowan. Standalone Blender asset authoring, in metres (+Y north)."""

import json
import struct
import random
import sys
from math import cos, hypot, pi, sin, sqrt, tau
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
from station import OUTPUT, export, material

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


def mapped(asset, name, size, tint):
    mat = material(name, (1, 1, 1), 0.85)
    scales[mat] = size
    for key, channel in (("Diffuse", "Base Color"), ("Rough", "Roughness"), ("nor_gl", "Normal")):
        img = bpy.data.images.load(str(MAPS / (asset + "_" + key + ".jpg")), check_existing=True)
        if key == "Diffuse":
            img = packed(name + " Albedo", pixels(img)[:, :, :3] * np.array(tint))
        else:
            img.colorspace_settings.name = "Non-Color"
        texture(mat, channel, img)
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
rock = mapped("rock_face_03", "Granite", 7, (0.48, 0.72, 0.96))
moss = mapped("grass_ground", "Heath", 3.8, (0.45, 0.65, 0.34))
moor = mapped("aerial_grass_rock", "Moor", 28, (0.13, 0.22, 0.196))
gold = surface("Birch", (0.76, 0.319, 0.026), 0.72, 2, "grass")
rust = surface("Rowan", (0.447, 0.067, 0.018), 0.74, 2, "grass")
water = surface("River", (0.013, 0.095, 0.118), 0.123, 8, "water", 0.27, 1024)
road = mapped("grassy_cobblestone", "Setts", 3, (0.88, 0.99, 1.07))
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
    sedge, "Base Color", packed("Rush", blades[:, :, :3] * (0.68, 0.75, 0.44), pixels(alpha)[:, :, 0])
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


def beam(p, q, r, m, n=5, r2=None):
    a, b = Vector(p), Vector(q)
    t = (b - a).normalized()
    u = t.orthogonal().normalized()
    v = t.cross(u)
    dirs = [u * cos(tau * i / n) + v * sin(tau * i / n) for i in range(n)]
    lo, hi = [
        g.points([tuple(c + axis * s) for axis in dirs])
        for c, s in ((a, r), (b, r if r2 is None else r2))
    ]
    for j in range(1, n - 1):
        g.face([lo[0], lo[j + 1], lo[j]], m)
        g.face([hi[0], hi[j], hi[j + 1]], m)
    for j in range(n):
        g.face([lo[j - 1], lo[j], hi[j], hi[j - 1]], m)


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


def flag(x, y, z, s):
    beam((x, y, z - 0.4), (x, y, z + 2.8 * s), 0.055, brass)
    last = None
    for i in range(13):
        t = i / 12
        u = 2.95 * t * s
        top = z + (2.6 - 0.14 * sin(t * 4)) * s
        h = (1.42 - 0.33 * t - 0.34 * max(0, 4 * t - 3)) * s
        pair = g.points([(x + u, y + s * 0.31 * sin(t * 9) * t, top - k * h) for k in (1, 0)])
        if last:
            g.face(
                [last[0], pair[0], pair[1], last[1]],
                banner,
                [(t - 1 / 12, 0), (t, 0), (t, 1), (t - 1 / 12, 1)],
                True,
            )
        last = pair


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
                outline(i, r, -0.02),
                outline(i, r * 1.29, -0.02),
                outline(i + 1, r * 1.29, -0.02),
                outline(i + 1, r, -0.02),
            ]
            prism(ring, (0.16 * sin(a), -0.16 * cos(a), 0), trim if i % 3 else stone)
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
        (base + spire * t, r * (1.24 * (1 - t) ** 1.55 + 0.018)) for t in (0, 0.14, 0.32, 0.53, 0.76, 1)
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


def land():
    n = 143
    rows = []
    for j in range(n):
        y = j * 1.55 - 110
        rows.append(g.points([(x, y, elevation(x, y)) for x in (i * 1.55 - 110 for i in range(n))]))
    for j in range(1, n):
        for i in range(1, n):
            ids = [rows[j - 1][i - 1], rows[j - 1][i], rows[j][i], rows[j][i - 1]]
            x, y, z = g.vertices[ids[0]]
            g.face(
                ids,
                rock if 4.3 < z < 11.5 and hypot(x, y - 11) < 30 else moor if hypot(x, y) > 64 else moss,
                smooth=True,
            )
    block(0, 0, -0.25, 240, 240, 0.5, water)


def bridge():
    # 볼트의 속면과 그 위 석조 스팬을 단면별로 잇는다.
    for i in range(3):
        x = 0.4 + i * 11
        for k in range(22):

            def edge(t):
                return x + 4.9 * cos(t), 0.18 + 4.08 * sin(t)

            a, b = edge(pi * k / 22), edge(pi * (k + 1) / 22)
            ring = [(b[0], -39, b[1]), (a[0], -39, a[1]), (a[0], -39, 4.99), (b[0], -39, 4.99)]
            prism(ring, (0, 4, 0), stone)
            ring = [
                (b[0], -39.16, b[1]),
                (a[0], -39.16, a[1]),
                (x + (a[0] - x) * 1.106, -39.16, a[1] + 0.48),
                (x + (b[0] - x) * 1.106, -39.16, b[1] + 0.48),
            ]
            prism(ring, (0, 4.32, 0), ashlar if k % 4 else stone)
    for i in range(4):
        x = -5.1 + i * 11
        block(x, -37, 2, 1.24, 4.8, 6, damp)
        lathe(x, -37, [(-1, 2.98), (1, 2.74), (2.33, 2.35)], damp, 8, False)
        for s in (-1, 1):
            block(x, -37 + s * 2, 5.67, 1, 1, 1.54, stone)
            block(x, -37 + s * 2, 6.49, 1.21, 1.21, 0.18, trim)
            lantern(x, -37 + s * 2, 6.57)
    block(11.4, -37, 5, 34, 4, 0.24, road)
    for s in (-1, 1):
        block(11.4, -37 + s * 2, 5.51, 34, 0.47, 0.91, stone)
        block(11.4, -37 + s * 2, 6, 34, 0.58, 0.12, trim)
        for j in range(13):
            block(11.4 + s * (17.3 + 0.63 * j), -37, 3.65 - 0.16 * j, 0.63, 4, 2.92, road)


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


def cottage(x, y, a, s, loft=True):
    base = elevation(x, y)
    w, d = s * rand(5.6, 7.6), s * rand(7.6, 9.7)
    h = (5.6 if loft else 3.3) * s
    peak = w * rand(0.48, 0.76)
    wall = choice([ivory, ivory, ochre, stone])
    roof = choice([red, red, slate])

    def p(u, v, k):
        return x + cos(a) * u - sin(a) * v, y + sin(a) * u + cos(a) * v, base + k

    def box(u, v, z, dx, dy, dz, m):
        block(*p(u, v, z), dx, dy, dz, m, a)

    def timber(u, v, b, t, k, l, r=0.12):
        beam(p(u, v, b), p(t, k, l), r, wood, 4)

    box(0, 0, -0.6, w + 0.32, d + 0.32, 2.45, stone)
    box(0, 0, h * 0.5, w, d, h, wall)
    gable(x, y, base + h, w, d, peak, wall, roof, a)
    box(0.31 * w, 0.19 * d, h + peak * 0.55, 0.74, 0.79, peak * 1.41, damp)
    box(0.31 * w, 0.19 * d, h + peak * 1.26, 0.96, 0.99, 0.21, ashlar)
    for offset in (-0.17, 0.17):
        box(0.31 * w + offset, 0.19 * d, h + peak * 1.26 + 0.35, 0.25, 0.54, 0.62, stone)
        box(0.31 * w + offset, 0.19 * d, h + peak * 1.26 + 0.66, 0.29, 0.58, 0.08, shadow)
    for z in (0.62, h - 0.1, h - 2.48 * s):
        box(0, 0, z, w + 0.22, d + 0.22, 0.21, wood)
    for sign in (-1, 1):
        v = sign * (d * 0.5 + 0.04)
        for j in range(5):
            u = w * (j / 4 - 0.5)
            box(u, v, h * 0.5, 0.19, 0.2, h, wood)
            box(
                u,
                v,
                h + peak * (0.5 - abs(u / w)),
                0.15,
                0.18,
                max(0.15, peak * (1 - abs(2 * u / w))),
                wood,
            )
            if 0 < j < 4:
                box(sign * w * 0.5, d * (j / 4 - 0.5), h * 0.5, 0.19, 0.21, h, wood)
        for k in (-1, 1):
            timber(k * w * 0.5, v, h, k * w * 0.21, v, h + peak * 0.49)
            timber(k * w * 0.5, v, h - 2.48 * s, k * w * 0.25, v, h - 0.19)
            box(k * w * 0.345, v + sign * 0.12, h - 1.22 * s, 0.69 * s, 0.13, 1.19 * s, shadow)
        box(0, v, h + peak * 0.27, w * 0.76, 0.23, 0.21, wood)
        box(0, v + sign * 0.12, h + peak * 0.45, 0.77, 0.12, 0.82, shadow)
        for j in (-1, 1):
            u = j * w * 0.127
            box(u, v + sign * 0.14, h - 1.28 * s, w * 0.174, 0.14, 1.46 * s, wood)
            box(u, v + sign * 0.22, h - 1.28 * s, w * 0.137, 0.08, 1.15 * s, choice((glow, shadow)))
            box(u, v + sign * 0.28, h - 1.28 * s, 0.08, 0.06, 1.2 * s, wood)
            box(u, v + sign * 0.28, h - 1.28 * s, w * 0.143, 0.06, 0.1, wood)
            box(u, v + sign * 0.18, h - 2.04 * s, w * 0.22, 0.46, 0.12, cedar)
        for j in (-1, 0, 1):
            t = j * d * 0.25 + 0.115 * d
            box(sign * (w * 0.5 + 0.06), t, h - 1.31 * s, 0.13, 1.22 * s, 1.52 * s, wood)
            box(
                sign * (w * 0.5 + 0.14),
                t,
                h - 1.31 * s,
                0.065,
                0.89 * s,
                1.21 * s,
                choice((glow, shadow)),
            )
            box(sign * (w * 0.5 + 0.19), t, h - 1.31 * s, 0.06, 0.1, 1.27 * s, wood)
            box(sign * (w * 0.5 + 0.19), t, h - 1.31 * s, 0.06, s, 0.11, wood)
            if loft:
                timber(sign * w * 0.5, t - d * 0.115, 0.62, sign * w * 0.5, t + d * 0.115, h - 2.5 * s)
    box(0, -d / 2 - 0.18, 1.27, 1.56, 0.27, 2.54, cedar)
    for j in (-1, 1):
        box(0.8 * j, -d / 2 - 0.22, 1.29, 0.18, 0.21, 2.59, wood)
        box(0, -d / 2 - 0.35, 1.29 + 0.7 * j, 1.55, 0.12, 0.11, wood)
    if loft:
        box(0, -d / 2 - 0.74, 2.96, 3.83, 1.51, 0.18, wood)
        box(0, -d / 2 - 1.45, 3.86, 3.84, 0.14, 0.14, cedar)
        for j in range(-5, 6):
            box(j * 0.358, -d / 2 - 1.44, 3.39, 0.084, 0.1, 0.95, wood)
        for j in (-1, 1):
            timber(j * 1.5, -d / 2 - 0.1, 1.85, j * 1.5, -d / 2 - 1.42, 2.95)
    for i in range(3):
        box(0, -d / 2 - 0.56 - i * 0.32, 0.41 - i * 0.16, 2.13, 0.38, 0.26, stone)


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
        a = rand(-0.21, 0.21) + choice([0, 0, pi / 2, -pi / 2])
        cottage(x, y, a, rand(0.8, 1.18), i % 4 != 1)
    # 항구의 길과 장터.
    for i in range(99):
        x = i * 0.5 - 62
        for j in range(8):
            y = -39 + j * 0.5
            pts = [
                (u, v, elevation(u, v) + 0.078)
                for u, v in ((x, y), (x + 0.5, y), (x + 0.5, y + 0.5), (x, y + 0.5))
            ]
            g.face(g.points(pts), road)
    # 장터 위쪽의 골목과 집 사이의 좁은 도로.
    for path_x, lo, hi in ((-19, -84, -40), (-40, 22, 48), (31, -76, -58), (-35, -78, -55)):
        for j in range(lo, hi):
            for i in range(4):

                def point(m, n):
                    u = path_x + 0.79 * (m - 2) + 1.31 * sin(n * 0.172)
                    return u, n, elevation(u, n) + 0.061

                g.face(
                    g.points([point(i, j), point(i + 1, j), point(i + 1, j + 1), point(i, j + 1)]), road
                )
    for i in range(18):
        y = -35 + i * 0.42
        block(0, y, 1.61, 5.7, 0.42, 2.96, road)
        for sign in (-1, 1):
            block(2.97 * sign, y, 1.9, 0.32, 0.418, 3.67, trim)
    for i, x in enumerate((-39, -33, -27, -21, -15)):
        y = -31
        z = elevation(x, y)
        for dx in (-1.9, 1.9):
            for dy in (-1, 1):
                beam((x + dx, y + dy, z - 0.6), (x + dx, y + dy, z + 2.5 + dy * 0.3), 0.083, wood)
        block(x, y, z + 0.91, 4, 2, 0.21, cedar)
        for j in range(8):
            u = x - 2 + j * 0.5
            mat = ivory if j % 2 else (red if i % 2 else slate)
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
            lump(u + 0.26, y, z + 1.09, 0.28, 0.33, 0.23, choice([gold, rust, moss]), 5)


def spruce(x, y, z, h, detail):
    # 가지의 3차원 방향에 따라 마스크의 두 축을 잡는다. 원경에는 가지 수를 줄인다.
    beam((x, y, z - 0.65), (x, y, z + h * 0.98), 0.016 * h, wood, 6 if detail else 4, 0.008)
    count = 108 if detail else 39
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
            g.face(g.points(p), leaf, [(0.276, 0.216), (0.68, 0.216), (0.68, 0.593), (0.276, 0.593)])


def thicket(x, y, z, h):
    for j in range(12):
        t = j * 2.4
        dx, dy = cos(t), sin(t)
        l = h * rand(0.2, 0.84)
        r = h * 0.041
        height = h * rand(0.62, 1.21) - 0.36 * l
        p = [
            (x + dy * r, y - dx * r, z),
            (x - dy * r, y + dx * r, z),
            (x + dx * l - dy * r, y + dy * l + dx * r, z + height),
            (x + dx * l + dy * r, y + dy * l - dx * r, z + height),
        ]
        g.face(g.points(p), sedge, [(0.509, 0.15), (0.624, 0.15), (0.624, 0.69), (0.509, 0.69)])


def ivy():
    # 곡면에 맞춰 자라는 줄기와 덩굴 잎. 창과 인접한 구역은 비워 둔다.
    vine = random.Random(610)
    for x, y, r, z in ((-15, -2, 4.15, 22), (15, -2, 4.42, 23), (-15, 24, 3.8, 24), (15, 24, 3.8, 22)):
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
                    rad = r + 0.075 + max(0, 15.17 - h) * 0.021
                    point = (x + u * rad, y + v * rad, h)
                    if last and j % 3 == 0:
                        beam(last, point, 0.018, wood, 4)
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
    crags()
    fauna()
    ivy()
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
        (-22, -34, 9),
        (24, -43, 8),
        (18, -28, 7),
        (-27, -5, 11),
        (30, 14, 12),
        (-29, 19, 8),
        (10, -78, 8),
    ]:
        spruce(x, y, elevation(x, y), h, True)
    for i in range(2280):
        y = rand(-95, -16)
        x = channel(y) + choice((-1, 1)) * rand(8.45, 12.76)
        z = elevation(x, y) - 0.11
        h = rand(0.15, 0.68)
        thicket(x, y, z, h)
    for i in range(1740):
        x, y = rand(-23, -11), rand(-73, -56)
        thicket(x, y, elevation(x, y) - 0.075, rand(0.16, 0.49))
    for i in range(360):
        a = rand(0, tau)
        r = rand(17.5, 27)
        x, y = r * sin(a), 11 - r * cos(a)
        if abs(x) > 4:
            thicket(x, y, elevation(x, y) - 0.15, rand(0.45, 1.9))


def scan_set(asset, faces):
    # 스캔 원본의 UV, 탄젠트 공간 노멀 및 재질을 유지하면서 실시간용으로 단순화한다.
    bpy.ops.object.select_all(action="DESELECT")
    bpy.ops.import_scene.gltf(filepath=str(MAPS / asset / (asset + ".gltf")))
    result = []
    for obj in sorted(bpy.context.selected_objects, key=lambda o: o.name):
        if obj.type != "MESH":
            continue
        bpy.context.view_layer.objects.active = obj
        dec = obj.modifiers.new("Screen budget", "DECIMATE")
        dec.ratio = min(1, faces / len(obj.data.polygons))
        dec.use_collapse_triangulate = True
        bpy.ops.object.modifier_apply(modifier=dec.name)
        data = obj.data
        mat = data.materials[0]
        mat.name = asset
        mat.use_backface_culling = asset not in ("coastal_cliff_02", "rock_face_01")
        verts = [tuple(v.co) for v in data.vertices]
        uv = data.uv_layers.active.data
        polys = [(list(f.vertices), [tuple(uv[j].uv) for j in f.loop_indices]) for f in data.polygons]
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
        g.face([points[j] for j in ids], mat, uv, True)


def crags():
    rocks = scan_set("rock_moss_set_01", 420) + scan_set("rock_moss_set_02", 360)
    cliff = scan_set("coastal_cliff_02", 9200)[0]
    bluff = scan_set("rock_face_01", 1850)[0]
    for x, y, a in [(-14, -6, -0.22), (14, -6, 0.22), (-20, 10, -pi / 2), (20, 10, pi / 2), (0, 29, pi)]:
        place_scan(cliff, x, y, 7.4, 21 if y < 0 else 34, 10, 12.7, a)
    for i in range(28):
        a = i * tau / 28
        x, y = 22 * sin(a), 11 - 20 * cos(a)
        if abs(x) > 8 or y > 0:
            place_scan(bluff, x, y, 6, rand(6, 10), rand(5, 8), rand(8, 15), a + rand(-0.37, 0.37))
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
            place_scan(choice(rocks), x, y, elevation(x, y) + 1, r, r * 1.36, r * 1.21, a)


def sky():
    hdr = bpy.data.images.load(str(MAPS / "alps_field_sky.hdr"))
    data = pixels(hdr)[:, :, :3]
    data /= max(0.0001, np.percentile(data, 94))
    sky_mat = material("HighCloud", (0, 0, 0), 1, 1)
    scales[sky_mat] = 1
    shader = sky_mat.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Emission Strength"].default_value = 1450
    texture(sky_mat, "Emission Color", packed("Alps", data**1.18 * (0.78, 0.93, 1.15)))
    last = None
    for j in range(33):
        t = -0.17 + j * (pi / 2 + 0.169) / 32
        row = g.points(
            [
                (345 * cos(t) * cos(tau * i / 128), 345 * cos(t) * sin(tau * i / 128), 345 * sin(t))
                for i in range(128)
            ]
        )
        if last:
            for i in range(128):
                k = (i + 1) % 128
                v = 0.5 + (t + 0.12 * sin(2 * t)) / pi
                u = 0.5 - i / 128
                prev = t - (pi / 2 + 0.169) / 32
                dv = v - 0.5 - (prev + 0.12 * sin(2 * prev)) / pi
                g.face(
                    [last[i], row[i], row[k], last[k]],
                    sky_mat,
                    [(u, v - dv), (u, v), (u - 1 / 128, v), (u - 1 / 128, v - dv)],
                    True,
                )
        last = row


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
            ring = g.points([p(u, w * cos(j * tau / 16), k + h * sin(j * tau / 16)) for j in range(16)])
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


for name, make in (
    ("Citadel", castle),
    ("Borough", borough),
    ("Vale", land),
    ("Wilds", woodland),
    ("Horizon", horizon),
    ("Vault", sky),
):
    g = Mesh("SM_" + name)
    make()
    g.finish()


def normalize_foliage(path):
    # Blender의 혼합 재질을 실제 잎의 피복 마스크로 내보낸다. 절벽 스캔의 IOR 1.45와
    # 반사율 배율은 표준 비금속 F0(0.04)에 근접해 glTF 기본값으로 표현한다.
    raw = path.read_bytes()
    length = struct.unpack_from("<I", raw, 12)[0]
    doc = json.loads(raw[20 : 20 + length])
    for mat in doc["materials"]:
        if mat["name"] in ("SilverFir", "Sedge"):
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
    if used:
        doc["extensionsUsed"] = used
    else:
        doc.pop("extensionsUsed", None)
    text = json.dumps(doc, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    data = raw[20 + length :]
    path.write_bytes(
        struct.pack("<4sIII4s", b"glTF", 2, 20 + len(text) + len(data), len(text), b"JSON") + text + data
    )


export()
normalize_foliage(OUTPUT / "SM_Wilds.glb")
