"""Blender 4.3+. 해안 관측소를 미터 단위로 생성하고 Rocks의 단일 메시 GLB로 나눈다."""

import json
import math
import random
import struct
import sys
from math import cos, pi, sin, tau
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix, Vector

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "Station" / "Sources"
OUTPUT.mkdir(parents=True, exist_ok=True)
rng = random.Random(710)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = "METRIC"
scene.unit_settings.scale_length = 1
scene.view_settings.view_transform = "AgX"


def material(name, rgb, rough, metal=0, glow=False):
    mat = bpy.data.materials.new(name)
    mat.use_nodes = True
    mat.diffuse_color = (*rgb, 1)
    node = mat.node_tree.nodes.get("Principled BSDF")
    node.inputs["Base Color"].default_value = (*rgb, 1)
    node.inputs["Metallic"].default_value = metal
    node.inputs["Roughness"].default_value = rough
    if glow:
        node.inputs["Emission Color"].default_value = (*rgb, 1)
        node.inputs["Emission Strength"].default_value = 1
    return mat


def weather(mat, seed, strength, pattern=None):
    # 타일 경계가 이어지는 주기 노이즈로 표면 색의 얼룩과 거칠기를 서로 다르게 만든다.
    rand = np.random.default_rng(seed)
    size = 512

    def layer(w, h):
        grid = rand.standard_normal((h, w))
        x = np.arange(size) * w / size
        y = (np.arange(size) * h / size)[:, None]
        i, j = x.astype(int), y.astype(int)
        dx, dy = x - i, y - j
        low = grid[j, i] * (1 - dx) + grid[j, (i + 1) % w] * dx
        high = grid[(j + 1) % h, i] * (1 - dx) + grid[(j + 1) % h, (i + 1) % w] * dx
        return low * (1 - dy) + high * dy

    if pattern == "leaf":
        v, u = np.mgrid[0:size, 0:size] / size
        width = abs(u - 0.5) * 2
        rib = np.exp(-1500 * width**2)
        phase = v * 13 - width * (1.4 + 0.7 * v) - width**2 * 0.65
        veins = np.exp(-80 * np.sin(math.pi * phase) ** 2) * (1 - width**3)
        variation = 0.79 * rib + 0.28 * veins + 0.44 * v - 0.29 * width**3
        variation += strength * (layer(25, 42) + 0.45 * layer(136, 240))
        roughness = 0.11 * rib - 0.094 * veins + 0.037 * layer(48, 72)
    elif pattern == "polished":
        variation = strength * layer(160, 160)
        roughness = 0.003 * layer(55, 55)
    elif pattern == "brushed":
        lines = layer(7, 448)
        variation = strength * (lines + 0.24 * layer(26, 12))
        roughness = 0.023 * lines + 0.008 * layer(32, 24)
    elif pattern == "leather":
        grain = layer(174, 162) + 0.45 * layer(392, 390)
        crease = np.exp(-5 * (layer(56, 44) + 0.1 * grain) ** 2)
        variation = strength * (0.41 * grain - crease + 0.36 * layer(10, 9))
        roughness = 0.056 * grain + 0.095 * crease
    elif pattern == "oak":
        # 섬유를 따라 휘어진 연륜과 가느다란 도관을 같은 좌표에서 만든다.
        v = np.arange(size)[:, None] / size
        grain = 41 * v + 0.55 * layer(4, 7) + 0.12 * layer(7, 18)
        ring = np.cos(tau * grain)
        pores = np.maximum(layer(27, 341) - 0.85, 0)
        variation = strength * (0.37 * ring + 0.36 * layer(9, 147) - 0.57 * pores + 0.2 * layer(4, 22))
        roughness = 0.034 * ring + 0.064 * pores
    elif pattern == "weave":
        y, x = np.mgrid[0:size, 0:size]
        warp = np.cos(tau * x / 4)
        weft = np.cos(tau * y / 4)
        over = np.cos(tau * (x + y) / 8)
        yarn = (warp + weft + (warp - weft) * over) * 0.5
        variation = strength * (yarn + 0.42 * layer(256, 256) + 0.17 * layer(9, 13))
        roughness = -0.044 * yarn + 0.024 * layer(128, 128)
    elif pattern == "stone":
        mottling = 0.43 * layer(6, 6) + 0.25 * layer(28, 35) + 0.23 * layer(120, 120)
        chips = np.maximum(layer(310, 325) - 0.93, 0)
        variation = strength * (mottling - 1.6 * chips)
        roughness = 0.04 * mottling + 0.09 * chips
    elif mat == wall:
        # 벽 UV의 가로는 벽을 따라가고 세로는 높이다. 4m 타일에 거푸집 네 장을 둔다.
        x = np.arange(size)[None, :]
        panel = x // (size // 4)
        pitch = size // 4
        seam = np.minimum(x % pitch, pitch - x % pitch)
        tone = rand.uniform(-0.025, 0.025, 4)[panel]
        grain = layer(160, 12)
        streaks = np.maximum(layer(55, 3) - 0.6, 0.0)
        pores = np.maximum(layer(size, size) - 1.4, 0.0)
        variation = tone - 0.12 * np.exp(-0.5 * seam * seam)
        variation = variation + 0.035 * grain + 0.03 * layer(84, 84)
        variation -= 0.055 * streaks + 0.15 * pores
        variation *= strength
        roughness = 0.025 * layer(32, 20) + 0.018 * layer(256, 256) - 0.022 * streaks
    elif mat == iron:
        # 압연 강판의 결은 가늘고 길다. 색과 거칠기는 서로 다른 주파수로 만든다.
        grain = layer(16, 196)
        variation = strength * (0.13 * grain + 0.09 * layer(94, 86) + 0.08 * layer(512, 512))
        roughness = 0.018 * layer(12, 128) + 0.012 * layer(182, 178)
    else:
        noise = layer(6, 6) * 0.55 + layer(42, 6) * 0.28 + layer(96, 96) * 0.25 + layer(512, 512) * 0.16
        variation = strength * noise
        roughness = 0.11 * noise
    node = mat.node_tree.nodes.get("Principled BSDF")
    rgba = np.ones((size, size, 4), dtype=np.float32)
    base = np.array(mat.diffuse_color[:3])
    for channel in ("Base Color", "Roughness"):
        image = bpy.data.images.new(mat.name + "_" + channel, size, size, alpha=False)
        if channel == "Base Color":
            color = np.clip(base * np.maximum(0.18, 1 + variation[:, :, None]), 0, 1)
            rgba[:, :, :3] = np.where(
                color < 0.0031308, 12.92 * color, 1.055 * color ** (1 / 2.4) - 0.055
            )
        else:
            image.colorspace_settings.name = "Non-Color"
            rough = node.inputs[channel].default_value
            rgba[:, :, :3] = np.clip(rough + roughness[:, :, None], 0.065, 0.95)
        image.pixels.foreach_set(rgba.ravel())
        image.pack()
        tex = mat.node_tree.nodes.new("ShaderNodeTexImage")
        tex.image = image
        mat.node_tree.links.new(tex.outputs["Color"], node.inputs[channel])


wall = material("Formwork", (0.26, 0.28, 0.28), 0.71)
slab = material("Rainwashed", (0.085, 0.098, 0.106), 0.26)
iron = material("BluedSteel", (0.062, 0.079, 0.09), 0.36, 0.76)
steel = material("Machined", (0.31, 0.34, 0.35), 0.27, 0.84)
primer = material("Oxide", (0.77, 0.108, 0.021), 0.39, 0.27)
gold = material("Ochre", (0.95, 0.48, 0.032), 0.34, 0.21)
rubber = material("EPDM", (0.012, 0.015, 0.019), 0.59)
ivory = material("Enamel", (0.78, 0.81, 0.76), 0.41)
ice = material("ColdLamp", (0.67, 0.88, 1), 0.25, glow=True)
amber = material("Pilot", (1, 0.105, 0.014), 0.26, glow=True)
stone = material("Basalt", (0.047, 0.053, 0.057), 0.37)
sea = material("Atlantic", (0.012, 0.066, 0.08), 0.14, 0.27)
for i, mat in enumerate([wall, slab, iron, primer, stone]):
    weather(mat, i, [1.0, 0.62, 0.34, 0.29, 0.58][i])


class Batch:
    def __init__(self, name):
        self.name = name
        self.verts = []
        self.faces = []
        self.slots = []
        self.materials = []

    def poly(self, indices, mat):
        if mat not in self.materials:
            self.materials.append(mat)
        self.slots.append(self.materials.index(mat))
        self.faces.append(indices)

    def loft(self, a, b, mat, caps=True):
        start, n = len(self.verts), len(a)
        self.verts.extend(a)
        self.verts.extend(b)
        if caps:
            self.poly(list(range(start + n - 1, start - 1, -1)), mat)
            self.poly(list(range(start + n, start + 2 * n)), mat)
        for i in range(n):
            j = start + (i + 1) % n
            self.poly((start + i, j, j + n, start + i + n), mat)

    def box(self, center, size, mat, angle=0):
        x, y, z = center
        a, b, c = (s * 0.5 for s in size)

        def quad(h):
            return [
                (x + u * cos(angle) - v * sin(angle), y + v * cos(angle) + u * sin(angle), z + h)
                for u, v in ((-a, -b), (a, -b), (a, b), (-a, b))
            ]

        self.loft(quad(-c), quad(c), mat)

    def tube(self, a, b, radius, mat, n=12):
        axis = Vector(b) - Vector(a)
        x = axis.orthogonal().normalized() * radius
        y = axis.normalized().cross(x)
        ring = [x * cos(t * tau / n) + y * sin(t * tau / n) for t in range(n)]
        self.loft([Vector(a) + v for v in ring], [Vector(b) + v for v in ring], mat)

    def finish(self, bevel=0):
        data = bpy.data.meshes.new(self.name)
        data.from_pydata(self.verts, [], self.faces)
        for mat in self.materials:
            data.materials.append(mat)
        data.polygons.foreach_set("material_index", np.array(self.slots, dtype=np.int32))
        data.update()
        assert not data.validate(), self.name
        obj = bpy.data.objects.new(self.name, data)
        scene.collection.objects.link(obj)
        bpy.context.view_layer.objects.active = obj
        if bevel:
            mod = obj.modifiers.new("Rolled edges", "BEVEL")
            mod.width = bevel
            mod.segments = 2
            mod.use_clamp_overlap = False
            mod.angle_limit = 0.65
            bpy.ops.object.modifier_apply(modifier=mod.name)
        # glTF 접선은 삼각형과 사각형에 대해서만 계산된다. 원형 부품의 양 끝을 먼저 나눈다.
        triangles = obj.modifiers.new("Caps", "TRIANGULATE")
        triangles.min_vertices = 5
        bpy.ops.object.modifier_apply(modifier=triangles.name)

        # 주축별 미터 단위 UV 투영. 입구를 가로지르는 바닥판의 표면 밀도를 통일한다.
        data = obj.data
        uv = data.uv_layers.new()
        for face in data.polygons:
            a = max(range(3), key=lambda i: abs(face.normal[i]))
            for idx in face.loop_indices:
                co = data.vertices[data.loops[idx].vertex_index].co
                if data.materials[face.material_index] == wall and a != 2:
                    uv.data[idx].uv = (co[1 - a] / 4, co.z / 4)
                else:
                    uv.data[idx].uv = (co[(a + 1) % 3] / 4, co[(a + 2) % 3] / 4)
        return obj


def rail(g, a, b, z):
    length = (Vector(b) - Vector(a)).length
    count = math.ceil(length / 1.65)
    for i in range(count + 1):
        x, y = Vector(a).lerp(Vector(b), i / count)
        g.tube((x, y, z), (x, y, z + 1.08), 0.031, iron, 8)
        g.box((x, y, z + 0.04), (0.16, 0.16, 0.08), steel)
    for h in (0.52, 1.08):
        g.tube((*a, z + h), (*b, z + h), 0.035, gold)


def portal(g, profile, side=1, segments=128, square_rows=()):
    # 단면의 각 고리는 이웃 면과 정점을 공유한다. 평평한 벽에 방사형 베벨이 생기지 않는다.
    start = len(g.verts)
    for row, (radius, depth, _) in enumerate(profile):
        for i in range(segments):
            t = tau * i / segments
            x, z = cos(t), sin(t)
            r = radius / max(abs(x), abs(z)) if row in square_rows else radius
            g.verts.append((r * x, side * depth, 8.4 + r * z))
    for row, (_, _, mat) in enumerate(profile):
        a = start + row * segments
        b = start + ((row + 1) % len(profile)) * segments
        for i in range(segments):
            j = (i + 1) % segments
            face = (a + i, a + j, b + j, b + i)
            g.poly(face if side > 0 else face[::-1], mat)


def shutter_seat(g, side):
    # 바깥쪽에서 실내로 갈수록 넓어지는 패킹과 금속 테를 한 단면으로 잇는다.
    # 얇은 원통 여러 개를 포개면 역광에서 모서리 사이로 밝은 면이 번갈아 드러난다.
    front = 7.60 if side < 0 else 8.08
    back = 7.78 if side < 0 else 7.90
    profile = [
        (front, 1.03, steel),
        (front + 0.17, 1.03, iron),
        (front + 0.21, 0.945, primer),
        (8.90, 0.945, iron),
        (8.98, 0.945, primer),
        (9.00, 0.91, primer),
        (9.00, 0.61, primer),
        (back, 0.61, rubber),
    ]
    portal(g, profile, side, 256)


def station():
    g = Batch("SM_Shell")
    portal(
        g,
        [(8, 0.725, wall), (8.4, 0.725, wall), (8.4, -0.725, wall), (8, -0.725, wall)],
        square_rows=(1, 2),
    )
    for x, w in [(-15.7, 14.6), (9.95, 3.1), (19.25, 7.5)]:
        g.box((x, 0, 8.4), (w, 1.45, 16.8), wall)
    g.box((13.5, 0, 12.15), (4, 1.45, 9.3), wall)
    g.box((0, 0, 17.65), (46, 1.45, 1.7), wall)
    g.box((0, 14.6, 18.95), (46, 31, 0.9), wall)
    g.box((0, 30, 9.25), (46, 1, 18.5), wall)
    g.box((0, 14, -0.57), (46, 32, 1.1), wall)
    for side in (-1, 1):
        g.box((side * 22.55, 15, 9.25), (0.9, 30, 18.5), wall)
        for y in range(3, 30, 5):
            g.box((side * 20, y, 9.25), (1, 1.4, 18.5), wall)
            g.box((side * 20, y, 0.65), (1.6, 1.85, 1.3), iron)
        g.box((side * 19, 15, 6.8), (4.5, 28, 0.4), iron)
    for y in range(3, 30, 5):
        g.box((0, y, 17.75), (44, 0.7, 1.5), iron)
    g.finish(0.027)

    g = Batch("SM_Deck")
    for x in range(-22, 22, 2):
        for y in range(0, 30, 3):
            g.box((x + 1, y + 1.5, -0.04), (1.994, 2.994, 0.08), slab)
    for side in (-1, 1):
        for y in range(1, 30, 2):
            g.box((side * 3, y, 0.002), (0.075, 1.38, 0.003), gold)
        for y in range(30):
            g.box((side * 10, y + 0.5, 0.002), (0.45, 0.99, 0.003), iron)
            for k in range(8):
                g.box((side * 10, y + 0.06 + k * 0.12, 0.005), (0.38, 0.05, 0.004), rubber)
    g.finish()

    g = Batch("SM_Collar")
    for side in (-1, 1):
        shutter_seat(g, side)
        for i in range(96):
            t = tau * i / 96
            x, z = 8.68 * cos(t), 8.4 + 8.68 * sin(t)
            g.tube((x, side * 0.93, z), (x, side * 1.05, z), 0.082, iron, 6)
            if i % 12 == 0:
                g.box((x, side * 1.03, z), (0.52, 0.28, 0.52), primer)
                g.tube((x, side * 1.14, z), (x, side * 1.28, z), 0.16, steel)
        for x in (-9.45, 9.45):
            g.box((x, side * 0.87, 3), (0.45, 0.25, 0.98), iron)
            g.box((x, side * 1.025, 3), (0.28, 0.1, 0.75), amber)
            for z in (2.73, 3.0, 3.27):
                g.box((x, side * 1.09, z), (0.32, 0.05, 0.025), rubber)
    rail(g, (-5, -1.28), (5, -1.28), 0.05)
    g.finish()
    # 양쪽 모두 같은 세 레일을 쓴다. 베벨과 UV를 만든 뒤 정점을 반사해 양쪽을 일치시킨다.
    west = ("West", "WestMiddle", "WestOuter")
    width = 8.2 / 3
    for index, name in enumerate(("East", "Middle", "Outer")):
        g = Batch("SM_Shutter" + name)
        center = width * (index + 0.5)
        depth = (1 - index) * 0.40
        # 40cm 레일 간격을 덮고 열린 상태에서 11.5m 출입구를 침범하지 않는다.
        overlap = 0.48 if index < 2 else 0.0
        # 선두 강판을 패킹 뒤로 물려 수직 단면이 역광에 드러나지 않게 한다.
        inset = 0.14 if index == 0 else 0
        g.box((center + (overlap + inset) / 2, depth, 8.4), (width + overlap - inset, 0.16, 16.4), iron)
        if index == 0:
            # 중심면에서 맞닿는 패킹이다. 반대편 문짝까지 넘어가지 않는다.
            lip = [(0, 0.205), (0.16, 0.205), (0.16, 0.59), (0.125, 0.59), (0, 0.245)]
            g.loft([(x, y, 0.2) for x, y in lip], [(x, y, 16.6) for x, y in lip], rubber)
        # 가로 패킹과 체결부는 수직 금속 띠 바깥에서 시작한다. 양쪽 바깥면의
        # 깊이가 같은 교차부가 남으면 시간 지터에 따라 보이는 재질이 뒤바뀐다.
        rail_start = inset + 0.35 if index == 0 else 0
        for face in (-1, 1):
            for j in range(8):
                z = 1.26 + j * 2.04
                g.box((center + inset / 2, depth + face * 0.1, z), (width - 0.04 - inset, 0.045, 2.01), iron)
                for edge in (-1, 1):
                    x = rail_start + 0.18 if edge < 0 else width - 0.18
                    g.tube(
                        (x, depth + face * 0.12, z + 0.85),
                        (x, depth + face * 0.16, z + 0.85),
                        0.056,
                        steel,
                        6,
                    )
            for z in (4.3, 8.4, 12.5):
                g.box(
                    (center + rail_start / 2, depth + face * 0.15, z),
                    (width - rail_start, 0.06, 0.19),
                    rubber,
                )
            if index == 0:
                g.box((0.12 + inset, depth + face * 0.14, 8.4), (0.23, 0.08, 16.4), steel)
                g.box((0.29 + inset, depth + face * 0.13, 8.4), (0.085, 0.06, 16.4), gold)
        east = g.finish(0.009)
        mesh = east.data.copy()
        mesh.transform(Matrix.Diagonal((-1, 1, 1, 1)))
        mesh.flip_normals()
        mesh.update()
        mesh.name = "SM_Shutter" + west[index]
        scene.collection.objects.link(bpy.data.objects.new(mesh.name, mesh))


def equipment():
    g = Batch("SM_Gantry")
    for side in (-1, 1):
        rail(g, (side * 16.85, 1.2), (side * 16.85, 29), 7)
        for z, r in [(2, 0.38), (3.2, 0.29), (4.05, 0.21), (5.4, 0.09)]:
            x = 18.2 * side
            g.tube((x, 1, z), (x, 29, z), r, iron, 24)
            for y in range(2, 29, 3):
                g.tube((x, y, z), (x, y + 0.135, z), r + 0.078, steel, 24)
                g.tube((x, y + 0.14, z), (x, y + 0.215, z), r + 0.05, primer, 24)
        for y in range(3, 30, 5):
            x = side * 13
            g.box((x, y, 12.38), (2.45, 0.63, 0.32), iron)
            g.box((x, y, 12.20), (2.26, 0.51, 0.063), ice)
            for end in (-1, 1):
                g.tube((x + end, y, 12.45), (x + end, y, 17.41), 0.031, steel)
        g.box((side * 14.5, 15, 14), (0.25, 28, 0.75), gold)
    for y in (10, 11.25):
        g.box((0, y, 14.8), (30, 0.53, 0.89), gold)
        g.box((0, y, 14.31), (30, 0.72, 0.1), iron)
    for z in (3.6, 4, 4.4):
        g.tube((-20, 1, z), (-10, 1, z), 0.096, steel)
    for x in (11.26, 15.74):
        g.box((x, 0, 3.75), (0.43, 1.73, 7.5), iron)
        for z in (0.4, 1.36, 2.32, 3.28):
            g.box((x, 0.89, z), (0.42, 0.065, 0.33), gold)
    g.box((13.5, 0, 7.5), (4.96, 1.74, 0.39), iron)
    g.box((13.5, -0.91, 7.5), (2.4, 0.08, 0.13), ice)
    # 관측소 정면의 패널 줄눈, 콘크리트 긴결재, 수직 리브와 상부 점검로.
    for side in (-1, 1):
        for x in (10.5, 16.5, 19.5, 22.5):
            g.box((x * side, -0.89, 9.23), (0.39, 0.53, 18.46), wall)
            g.box((x * side, -1.18, 9.23), (0.145, 0.08, 18.46), iron)
            for h in range(1, 19, 3):
                g.box((x * side, -1.22, h), (0.28, 0.10, 0.11), steel)
        for h in range(1, 19, 2):
            start = 15.8 if side > 0 and h < 8 else 9.2
            g.box((side * (23 + start) / 2, -0.733, h), (23 - start, 0.028, 0.024), iron)
            for x in range(10, 23, 2):
                if x >= start:
                    g.tube(
                        (side * x, -0.722, h - 0.22), (side * x, -0.748, h - 0.22), 0.058, iron, 12
                    )
        rail(g, (side * 9.1, -1.6), (side * 22.9, -1.6), 17.63)
        g.box((side * 16, -1.07, 17.55), (13.95, 1.36, 0.16), iron)
        for h in (8.15, 8.45, 8.75):
            g.tube((side * 9.45, -1.42, h), (side * 23, -1.42, h), 0.105, iron, 18)
            for x in range(10, 23, 2):
                g.tube((side * x, -1.42, h), (side * (x + 0.08), -1.42, h), 0.135, steel)
        for x in (10, 16, 20, 22):
            g.box((x * side, -1.15, 8.45), (0.11, 0.88, 1.04), primer)
    g.box((0, -0.92, 18.49), (46, 0.36, 0.22), iron)
    rail(g, (-22.9, -0.61), (22.9, -0.61), 19.4)
    # 벽면 숫자는 실제 돌출된 법랑 판으로 양쪽에서 읽게 둔다.
    for face in (-1, 1):
        for segment, x in [("abcdef", -12.2), ("abc", -14.6)]:
            for key, z in [("a", 12.7), ("d", 9.3)]:
                if key in segment:
                    g.box((x * face, 0.76 * face, z), (1.84, 0.062, 0.31), ivory)
            for key, dx, z in [
                ("b", 0.78, 11.85),
                ("c", 0.78, 10.15),
                ("e", -0.78, 10.15),
                ("f", -0.78, 11.85),
            ]:
                if key in segment:
                    g.box(((x - dx) * face, 0.76 * face, z), (0.29, 0.062, 1.42), ivory)
    g.finish()

    g = Batch("SM_Console")
    g.box((4.4, 14, 0.52), (0.9, 0.59, 1.04), iron)
    g.box((4.4, 14, 1.05), (1.14, 0.75, 0.18), gold)
    g.box((4.23, 14, 1.15), (0.65, 0.45, 0.03), rubber)
    g.box((4.23, 14, 1.172), (0.57, 0.39, 0.021), ice)
    for i in range(4):
        g.tube((4.7, 13.78 + i * 0.14, 1.14), (4.7, 13.78 + i * 0.14, 1.18), 0.045, amber)
    path = [
        (13.95, -8, 0.05),
        (13.95, 1, 0.05),
        (13, 4, 0.05),
        (8, 7, 0.05),
        (6, 11, 0.05),
        (4.4, 14, 0.05),
    ]
    for a, b in zip(path, path[1:]):
        g.tube(a, b, 0.047, primer)
    g.finish()


def landscape():
    g = Batch("SM_Causeway")
    path = [(-25, -42), (-13, -31), (7.6, -14.6), (13.5, -5), (13.5, 0)]
    # 굴절점의 좌우 가장자리와 난간이 같은 각의 이등분선에서 만나도록 자른다.
    points = [Vector(p) for p in path]
    normals = []
    for a, b in zip(points, points[1:]):
        tangent = (b - a).normalized()
        normals.append(Vector((-tangent.y, tangent.x)))
    joints = [normals[0]]
    for a, b in zip(normals, normals[1:]):
        joints.append((a + b) / (1 + a.dot(b)))
    joints.append(normals[-1])
    for i, (a, b) in enumerate(zip(points, points[1:])):
        left, right = joints[i], joints[i + 1]
        corners = [a - 2.1 * left, b - 2.1 * right, b + 2.1 * right, a + 2.1 * left]
        g.loft([(*v, -0.53) for v in corners], [(*v, -0.01) for v in corners], slab)
        for side in (-1, 1):
            start, end = a + left * (side * 1.92), b + right * (side * 1.92)
            rail(g, start, end, 0)
            spans = math.ceil((end - start).length / 4)
            for j in range(spans):
                x, y = start.lerp(end, j / spans)
                g.tube((x, y, -12), (x, y, -0.28), 0.22, iron)
                g.box((x, y, 1.1), (0.13, 0.13, 0.11), amber)
    g.finish()

    g = Batch("SM_Headland")
    g.box((0, 14, -6), (46, 31, 10), stone)
    for side in (-1, 1):
        for i in range(145):
            x = rng.uniform(24, 63)
            y = rng.uniform(-6, 48)
            high = min(33, (x - 23) * 0.7 + y * 0.39) + rng.uniform(-1, 3)
            g.tube((side * x, y, -14), (side * x, y, high), rng.uniform(1, 2.3), stone, 6)
    for cx, cy, h in [(-32, -43, 3), (31, -60, 6), (-37, -93, 13), (55, -144, 18), (-80, -210, 23)]:
        for i in range(84):
            r = rng.uniform(0, 12)
            t = rng.random() * tau
            x, y = cx + r * cos(t), cy + r * sin(t)
            g.tube(
                (x, y, -14),
                (x + 0.6, y, h - r * 1.2 + rng.uniform(-2, 1)),
                rng.uniform(0.8, 1.9),
                stone,
                6,
            )
    g.finish(0.042)

    g = Batch("SM_Atlantic")
    # 근경 파형은 더 촘촘하게 표본화하고 수평선 방향으로 간격을 넓힌다.
    count = 160
    for j in range(count + 1):
        y = 36 - 3200 * (j / count) ** 3 - 72 * j / count
        for i in range(-count, count + 1):
            x = 3200 * (i / count) ** 3 + 66 * i / count
            fade = min(1, 200 / max(1, abs(x), abs(y)))
            z = -8 + fade * (
                0.15 * sin(2 * x + y) + 0.29 * sin(0.44 * y - 0.24 * x) + 0.07 * sin(3 * y)
            )
            g.verts.append((x, y, z))
            if j and i > -count:
                k = len(g.verts) - 1
                n = count * 2 + 1
                g.poly((k - 1, k, k - n, k - 1 - n), sea)
    ocean = g.finish()
    for poly in ocean.data.polygons:
        poly.use_smooth = True


def gi_room():
    # 간접광 비교실. 창을 제외한 외벽 두께는 50 cm, 계단 옆 칸막이는 25 cm다.
    plaster = material("Limewash", (0.72, 0.71, 0.68), 0.88)
    floor = material("Sandstone", (0.32, 0.30, 0.28), 0.23)
    timber = material("Oak", (0.30, 0.15, 0.064), 0.58)
    clay = material("Terracotta", (0.57, 0.13, 0.05), 0.76)
    g = Batch("SM_GiRoom")
    # 베벨과 그림자 깊이 보정으로 틈이 생기지 않도록 외피의 접합부를 매립한다.
    g.box((0, 0, -0.25), (11.2, 11.2, 0.5), floor)
    g.box((0, 0, 5.45), (11.2, 11.2, 0.5), plaster)
    for side in (-1, 1):
        g.box((0, side * 5.25, 2.6), (11.1, 0.5, 5.6), plaster)
    g.box((5.25, 0, 2.6), (0.5, 10.4, 5.6), plaster)

    # 창틀은 안쪽과 바깥쪽 고리를 연결해 이음매 없는 벽체로 만든다.
    start = len(g.verts)
    for x in (-5.5, -5.0):
        for y0, y1, z0, z1 in ((-5.2, 5.2, -0.2, 5.4), (-2, 4, 0.9, 4.4)):
            g.verts.extend([(x, y0, z0), (x, y1, z0), (x, y1, z1), (x, y0, z1)])
    for i in range(4):
        a, b = start + i, start + (i + 1) % 4
        g.poly((a, a + 4, b + 4, b), plaster)
        g.poly((a + 8, b + 8, b + 12, a + 12), plaster)
        g.poly((a, b, b + 8, a + 8), plaster)
        g.poly((a + 4, a + 12, b + 12, b + 4), plaster)
    for x in (-5.0, -4.86):
        g.box((x, 1, 0.9), (0.13, 6, 0.09), timber)
    for y in (-0.5, 1, 2.5):
        g.box((-5, y, 2.65), (0.13, 0.07, 3.5), timber)
    for i in range(19):
        g.box((-4.6 + 0.51 * i, 0, 5.07), (0.14, 10.16, 0.26), timber)
    # 계단 옆 수직면을 한 번에 돌출해 층판과 난간 사이에 베벨 틈이 생기지 않게 한다.
    landing = [(1.1, -0.1), (5.1, -0.1), (5.1, 2.36), (1.35, 2.36), (1.35, 3.04), (1.1, 3.04)]
    g.loft([(x, 5.1, z) for x, z in landing], [(x, -0.8, z) for x, z in landing], plaster)
    g.box((3.95, 2, 2.7), (2.3, 0.25, 0.68), plaster)

    # 디딤판과 수직면이 모서리를 공유하도록 계단 단면을 한 번에 돌출한다.
    profile = [(0.075, -0.08), (5.1, -0.08), (5.1, 2.36)]
    for i in reversed(range(14)):
        y = 0.075 + i * 0.31
        profile.append((y, 2.36 * (i + 1) / 14))
        if i:
            profile.append((y, 2.36 * i / 14))
    g.loft([(-0.18, y, z) for y, z in profile], [(1.1, y, z) for y, z in profile], plaster)
    from office import furnish

    return furnish(g, Batch, material, weather, plaster, floor, timber, clay)


def export():
    for obj in list(scene.objects):
        if obj.type != "MESH":
            continue
        bpy.ops.object.select_all(action="DESELECT")
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        path = OUTPUT / (obj.name + ".glb")
        bpy.ops.export_scene.gltf(
            filepath=str(path),
            export_format="GLB",
            use_selection=True,
            export_yup=True,
            export_tangents=True,
            export_animations=False,
        )
        with path.open("rb") as f:
            magic, version, size, length, kind = struct.unpack("<4sIIII", f.read(20))
            doc = json.loads(f.read(length))
        assert magic == b"glTF" and version == 2 and size == path.stat().st_size
        assert not doc.get("extensionsRequired") and len(doc["meshes"]) == 1
        assert not any(k in doc["nodes"][0] for k in ["matrix", "translation", "scale", "rotation"])
        for prim in doc["meshes"][0]["primitives"]:
            assert prim.get("mode", 4) == 4 and "NORMAL" in prim["attributes"]
            assert "TANGENT" in prim["attributes"] and "TEXCOORD_0" in prim["attributes"]
            assert doc["accessors"][prim["indices"]]["count"] % 3 == 0
        print("Verified", obj.name, len(obj.data.polygons), size)


if __name__ == "__main__":
    station()
    equipment()
    landscape()
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    room = gi_room()
    export()
    # 별도 월드의 비교실이 관측소 원본과 겹치지 않게 한다.
    room.hide_render = True
    room.hide_set(True)
    from keeper import keeper

    keeper(Batch, material, OUTPUT)
    bpy.ops.wm.save_as_mainfile(filepath=str(OUTPUT.parent / "Station.blend"))
