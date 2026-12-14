"""비교실 안의 가구와 마감재. 좌표 단위는 m, 정면은 -Y다."""

import math
import random
from math import cos, sin, tau

import bpy
from mathutils import Vector


def furnish(shell, Batch, material, weather, wall, floor, oak, clay):
    rng = random.Random(712)
    graphite = material("Graphite", (0.028, 0.034, 0.042), 0.38, 0.43)
    brass = material("Champagne", (0.84, 0.56, 0.24), 0.22, 0.92)
    chrome = material("Chrome", (0.86, 0.90, 0.94), 0.072, 1)
    # 닫힌 크롬 부품은 바깥 면만 그린다. 구 중심의 반사 캡처에서도 실내가 보여야 한다.
    chrome.use_backface_culling = True
    enamel = material("Porcelain", (0.85, 0.82, 0.73), 0.24)
    glass = material("BlackGlass", (0.017, 0.032, 0.041), 0.085, 0.26)
    fabric = material("Petrol", (0.043, 0.19, 0.20), 0.89)
    linen = material("Linen", (0.56, 0.45, 0.33), 0.93)
    leaf = material("Laurel", (0.063, 0.256, 0.046), 0.54)
    stem = material("Petiole", (0.095, 0.188, 0.033), 0.72)
    soil = material("PottingMix", (0.065, 0.036, 0.017), 0.94)
    weather(leaf, 212, 0.086, "leaf")
    weather(stem, 213, 0.21, "oak")
    weather(soil, 214, 0.86, "stone")
    blade_uv = {}
    cap_offset = {}
    light = material("Opal", (1, 0.83, 0.59), 0.32, glow=True)
    cyan = material("Display", (0.38, 0.78, 1), 0.27, glow=True)
    weather(oak, 201, 0.34, "oak")
    weather(fabric, 202, 0.16, "weave")
    weather(linen, 204, 0.18, "weave")
    weather(floor, 203, 0.17, "stone")
    weather(chrome, 231, 0.008, "polished")
    for seed, m in enumerate((brass, graphite, glass), 232):
        weather(m, seed, 0.032, "brushed")
    for seed, m in enumerate((wall, clay, enamel, light, cyan), 241):
        weather(m, seed, 0.036 if m != clay else 0.18, "stone")
    # 얇은 철물은 외피의 베벨을 적용하지 않는다.
    detail = Batch("OfficeDetails")
    wood = Batch("Joinery")
    soft = Batch("Upholstery")
    box = detail.box
    leather = material("SaddleLeather", (0.395, 0.115, 0.036), 0.36)
    weather(leather, 208, 0.115, "leather")
    stitching = Batch("SaddleStitch")
    pads = Batch("LeatherPanels")
    trim = Batch("BentOak")
    chairs = (-2.89, -1.47)

    def rod(a, b, r, mat=graphite, n=8):
        detail.tube(a, b, r, mat, n)

    curved_uv = {}

    def disc(x, y, z, r, h, mat, n=32):
        if r > 0.1:
            n = max(n, 96)
        start = len(detail.verts)
        rod((x, y, z), (x, y, z + h), r, mat, n)
        for j in range(n):
            curved_uv[start + j] = (j / n, 0)
            curved_uv[start + n + j] = (j / n, h / (tau * r))

    def sphere(x, y, z, r, mat):
        # 극점을 공유하고 UV 이음매에 관계없이 정점 법선을 매끄럽게 잇는다.
        start = len(detail.verts)
        detail.verts.append((x, y, z - r))
        curved_uv[start] = (None, 0)
        n = 128
        for i in range(1, n // 2):
            a = math.pi * (2 * i / n - 0.5)
            for j in range(n):
                t = tau * j / n
                curved_uv[len(detail.verts)] = (j / n, 2 * i / n)
                detail.verts.append((x + r * cos(a) * cos(t), y + r * cos(a) * sin(t), z + r * sin(a)))
        end = len(detail.verts)
        curved_uv[end] = (None, 1)
        detail.verts.append((x, y, z + r))
        for j in range(n):
            u, v = start + 1 + j, start + 1 + (j + 1) % n
            detail.poly((start, v, u), mat)
            for _ in range(n // 2 - 2):
                detail.poly((u, v, v + n, u + n), mat)
                u, v = u + n, v + n
            detail.poly((u, v, end), mat)

    def planter(x, y, z, s):
        disc(x, y, z, 0.215 * s, 0.41 * s, enamel)
        disc(x, y, z + 0.403 * s, 0.191 * s, 0.021 * s, soil, 48)
        disc(x, y, z + 0.391 * s, 0.221 * s, 0.021 * s, brass, 48)
        disc(x, y, z + 0.04 * s, 0.218 * s, 0.028 * s, brass)
        base = Vector((x, y, z + 0.4 * s))
        # 작은 화분은 실루엣이 겹치는 가는 줄기보다 굵은 잎자루를 넓게 배치한다.
        count = 19 if s >= 1 else 11 if s > 0.5 else 8
        for i in range(19):
            a = 2.4 * i
            along = Vector((cos(a), sin(a), 0)) * s
            side = Vector((-sin(a), cos(a), 0)) * s
            up = Vector((0, 0, s))
            height = rng.uniform(0.32, 1.08)
            if i >= count:
                continue
            root = base + up * height + along * (1.2 - height) * 0.29
            foot = base + along * (0.043 + 0.095 * math.sqrt((i + 0.5) / count))
            # 잎자루를 바깥으로 휘어지게 하고 잎에 닿는 쪽은 가늘게 만든다.
            start = len(detail.verts)
            for k in range(6):
                t = k / 5
                p = foot.lerp(root, t) - along * (0.12 * t * (1 - t))
                r = max(0.009, 0.017 * min(1, s + 0.25)) * (1 - 0.29 * t)
                for j in range(8):
                    a = tau * j / 8
                    detail.verts.append(p + (along * cos(a) + side * sin(a)) * (r / s))
                if k:
                    for j in range(8):
                        u = start + (k - 1) * 8 + j
                        v = start + (k - 1) * 8 + (j + 1) % 8
                        detail.poly((u, v, v + 8, u + 8), stem)
            detail.poly(list(reversed(range(start, start + 8))), stem)
            detail.poly(list(range(start + 40, start + 48)), stem)
            # 아래로 휘는 잎의 양면에 같은 잎맥을 맞춰 놓는다.
            rings = []
            start = len(detail.verts)
            for k in range(13):
                f = k / 12
                w = 0.005 + (0.088 if s >= 1 else 0.106) * sin(math.pi * f) ** 0.82 * (1.17 - 0.38 * f)
                arch = 0.42 * f - (1.42 - height) * f * f * 0.58
                mid = root + along * (0.46 * f) + up * arch + side * (0.051 * sin(i) * f**2)
                tilt = side * w + up * (w * sin(i + 3 * f) * 0.45)
                ring = [mid + tilt, mid + up * (0.24 * w), mid - tilt, mid - up * 0.002]
                for j, u in enumerate((0.995, 0.5, 0.005, 0.5)):
                    cap_offset[start + 4 * k + j] = (0, 0.004, 0, -0.004)[j]
                    blade_uv[start + 4 * k + j] = (u, 0.006 + f * 0.988)
                rings.append(ring)
                detail.verts.extend(ring)
            detail.poly([start + j for j in (3, 2, 1, 0)], leaf)
            for k in range(len(rings) - 1):
                for j in range(4):
                    a = start + k * 4 + j
                    b = start + k * 4 + (j + 1) % 4
                    detail.poly((a, b, b + 4, a + 4), leaf)
            detail.poly(list(range(len(detail.verts) - 4, len(detail.verts))), leaf)

    # 석재 바닥의 줄눈과 벽 하단의 걸레받이.
    for i in range(-4, 5):
        box((i * 1.15, 0, 0.001), (0.005, 10, 0.002), graphite)
        box((0, i * 1.15, 0.001), (10, 0.005, 0.002), graphite)
    for k in (-1, 1):
        box((0, 4.98 * k, 0.052), (10, 0.04, 0.104), oak)
        box((4.98 * k, 0, 0.052), (0.04, 10, 0.104), oak)

    # 업무용 책상, 케이블 덕트, 모니터와 입력 장치.
    wood.box((-2.18, -0.13, 0.765), (3.04, 1.05, 0.055), oak)
    box((-2.18, 0.13, 0.67), (2.78, 0.23, 0.13), graphite)
    for x in (-3.57, -0.79):
        for y in (-0.54, 0.26):
            box((x, y, 0.37), (0.052, 0.052, 0.74), graphite)
        box((x, -0.14, 0.035), (0.055, 0.85, 0.065), graphite)
    for x in chairs:
        box((x, 0.15, 0.804), (0.31, 0.19, 0.02), chrome)
        box((x, 0.174, 1.02), (0.066, 0.047, 0.42), chrome)
        wood.box((x, 0.11, 1.171), (0.79, 0.062, 0.456), graphite)
        box((x, 0.076, 1.179), (0.756, 0.009, 0.411), glass)
        box((x, 0.069, 1.353), (0.718, 0.003, 0.009), cyan)
        for j in range(12):
            w = rng.uniform(0.054, 0.24)
            box((x - 0.34 + w / 2, 0.068, 1.318 - j * 0.026), (w, 0.002, 0.008),
                clay if j % 4 == 0 else cyan)
        for j in range(9):
            h = rng.uniform(0.04, 0.26)
            box((x + j * 0.038, 0.068, 1.036 + h / 2), (0.023, 0.002, h), cyan if j < 6 else light)
        box((x, -0.349, 0.797), (0.85, 0.383, 0.008), fabric)
        box((x - 0.061, -0.35, 0.82), (0.41, 0.15, 0.03), graphite)
        for row in range(5):
            for col in range(13):
                box((x - 0.24 + col * 0.03, -0.41 + row * 0.03, 0.839),
                    (0.026, 0.025, 0.009), enamel)
        wood.box((x + 0.274, -0.353, 0.822), (0.068, 0.104, 0.038), enamel)
        # 오발 캐스터와 회전축, 천으로 감싼 등받이와 팔걸이.
        y = -1.15
        disc(x, y, 0.093, 0.032, 0.33, chrome)
        disc(x, y, 0.095, 0.047, 0.148, graphite)
        disc(x, y, 0.24, 0.048, 0.011, brass)
        for j in range(5):
            a = j * tau / 5
            tip = Vector((x + 0.30 * cos(a), y + 0.30 * sin(a), 0.035))
            axle = Vector((-sin(a), cos(a), 0))
            rod((x, y, 0.143), tip + Vector((0, 0, 0.053)), 0.018, chrome, 12)
            disc(*tip, 0.014, 0.059, graphite)
            rod(tip - axle * 0.032, tip + axle * 0.032, 0.014, chrome, 16)
            for side in (-1, 1):
                rod(tip + axle * side * 0.005, tip + axle * side * 0.028, 0.034, graphite, 20)
        soft.box((x, y, 0.45), (0.529, 0.505, 0.105), leather)
        trim.box((x, y, 0.394), (0.515, 0.492, 0.033), oak)
        trim.box((x, y - 0.258, 0.792), (0.483, 0.046, 0.623), oak)
        for i in range(6):
            h = 0.546 + i * 0.099
            pads.box((x, y - 0.216, h), (0.501, 0.109, 0.098), leather)
            # 양쪽 가장자리의 상침도 등판과 같은 곡률을 적용한다.
            for sign in (-1, 1):
                for stitch in range(8):
                    p = (x + sign * 0.218, y - 0.1614, h - 0.032 + stitch * 0.009)
                    stitching.tube(p, (p[0], p[1], p[2] + 0.005), 0.0008, linen, 5)
        for side in (-1, 1):
            foot = (x + side * 0.16, y - 0.17, 0.38)
            end = (x + side * 0.153, y - 0.267, 0.725)
            rod(foot, end, 0.016, chrome, 16)
            rod(end, (end[0], end[1] + 0.049, end[2]), 0.025, brass, 20)
            arm = x + side * 0.296
            for d in (-1, 1):
                rod((x + side * 0.215, y, 0.389), (arm, y + d * 0.117, 0.664), 0.013, chrome, 16)
            wood.box((arm, y, 0.661), (0.068, 0.316, 0.019), brass)
            pads.box((arm, y, 0.69), (0.077, 0.323, 0.055), leather)
    planter(-2.18, 0.14, 0.796, 0.36)
    planter(-4.18, 0.82, 0, 1.22)

    # 서가와 창가 샘플 바. 구의 크기와 간격을 맞춰 반사 분포를 비교한다.
    wood.box((-2.74, 4.64, 0.43), (3.74, 0.58, 0.84), oak)
    wood.box((-2.74, 4.63, 0.88), (3.81, 0.65, 0.06), enamel)
    for i in range(6):
        x = -4.29 + i * 0.62
        wood.box((x, 4.34, 0.46), (0.608, 0.037, 0.72), oak)
        box((x, 4.305, 0.72), (0.20, 0.029, 0.015), brass)
    for i in range(4):
        x = -4.56 + i * 0.79
        box((x, 4.73, 1.83), (0.038, 0.42, 1.86), graphite)
        if i == 3:
            break
        for k in range(4):
            z = 0.98 + k * 0.58
            box((x + 0.395, 4.73, z), (0.76, 0.4, 0.036), oak)
            if i == 1 and k == 1:
                planter(x + 0.39, 4.71, z + 0.02, 0.32)
            elif k < 3:
                for j in range(rng.randint(5, 10)):
                    h = rng.uniform(0.237, 0.364)
                    m = rng.choice([clay, linen, enamel, fabric, graphite])
                    bx = x + 0.08 + j * 0.062
                    box((bx, 4.692, z + 0.02 + h / 2), (0.059, 0.268, h), m)
                    box((bx, 4.555, z + h * 0.8), (0.05, 0.006, 0.019), brass)
    for i, m in enumerate([graphite, chrome, brass, enamel]):
        x = -4.12 + 0.66 * i
        disc(x, 2.87, 0, 0.223, 0.876, oak)
        disc(x, 2.87, 0.876, 0.23, 0.032, brass)
        disc(x, 2.87, 0.908, 0.23, 0.035, graphite)
        sphere(x, 2.87, 1.145, 0.203, m)
    planter(-1.45, 4.57, 0.911, 0.76)

    # 중층 난간과 계단 손스침, 앞 코 미끄럼 방지 금속.
    for i in range(14):
        z = 2.36 * (i + 1) / 14
        box((0.461, 0.109 + 0.31 * i, z + 0.003), (1.23, 0.022, 0.006), brass)
    for i in range(6):
        y = 0.212 + i * 0.806
        z = 2.36 * (y - 0.075) / 4.34
        rod((-0.142, y, z - 0.05), (-0.142, y, z + 1.018), 0.018, graphite)
    for h in (0.38, 0.67, 1.02):
        rod((-0.142, 0.08, h), (-0.142, 4.41, h + 2.354), 0.032 if h > 1 else 0.011,
            brass if h > 1 else graphite, 12)
    # 광택이 다른 바닥과 투명 난간의 경계는 금속 클램프로 마감한다.
    pane = material("SmokedPartition", (0.12, 0.28, 0.31), 0.1)
    pane.node_tree.nodes.get("Principled BSDF").inputs["Alpha"].default_value = 0.21
    weather(pane, 256, 0.009, "brushed")
    pane.surface_render_method = "BLENDED"
    for i in range(3):
        x = 1.97 + i * 1.176
        box((x, -0.736, 2.905), (1.15, 0.017, 1.08), pane)
        for side in (-1, 1):
            box((x + side * 0.41, -0.736, 2.431), (0.072, 0.069, 0.15), chrome)
    rod((1.37, -0.736, 3.463), (4.99, -0.736, 3.463), 0.027, brass, 12)
    # 소파 뒤 목재 흡음벽, 매입 사인과 황동 줄눈.
    for i in range(47):
        box((1.17 + i * 0.082, -0.827, 1.18), (0.055, 0.05, 2.36), oak)
    wood.box((3.0, -0.88, 1.684), (2.78, 0.075, 0.734), graphite)
    box((3, -0.925, 1.39), (2.6, 0.012, 0.012), brass)
    letters = {
        "F": [[(0, 0), (0, 1), (0.7, 1)], [(0, 0.51), (0.52, 0.51)]],
        "O": [[(0, 0.16), (0, 0.84), (0.15, 1), (0.55, 1), (0.7, 0.84),
               (0.7, 0.16), (0.55, 0), (0.15, 0), (0, 0.16)]],
        "R": [[(0, 0), (0, 1), (0.55, 1), (0.7, 0.86), (0.7, 0.64),
               (0.55, 0.51), (0, 0.51)], [(0.32, 0.51), (0.72, 0)]],
        "M": [[(0, 0), (0, 1), (0.38, 0.4), (0.76, 1), (0.76, 0)]],
        "7": [[(0, 1), (0.7, 1), (0.18, 0)]],
    }
    for i, letter in enumerate("FORMO7"):
        x = 1.86 + 0.37 * i + (0.18 if i >= 4 else 0)
        for path in letters[letter]:
            pts = [(x + a * 0.327, -0.948, 1.535 + b * 0.327) for a, b in path]
            for a, b in zip(pts, pts[1:]):
                rod(a, b, 0.019, light if i < 4 else cyan, 12)

    # 패브릭 라운지, 테두리를 짠 러그와 낮은 유리 테이블.
    box((2.94, -2.58, 0.009), (3.55, 2.9, 0.018), linen)
    for side in (-1, 1):
        for d in (0.09, 0.135):
            box((2.94, -2.58 + side * (1.45 - d), 0.019), (3.42, 0.018, 0.002), fabric)
    for x in (1.685, 4.22):
        for y in (-1.26, -1.84):
            disc(x, y, 0.02, 0.043, 0.2, brass, 12)
    soft.box((2.95, -1.55, 0.251), (2.89, 1.01, 0.214), fabric)
    for i in range(3):
        x = 2.135 + i * 0.813
        soft.box((x, -1.622, 0.431), (0.804, 0.796, 0.19), fabric)
        soft.box((x, -1.17, 0.674), (0.807, 0.242, 0.667), fabric)
    for i, x in enumerate((1.61, 4.29)):
        soft.box((x, -1.56, 0.519), (0.221, 0.984, 0.493), fabric)
        soft.box((x + (0.36 if not i else -0.36), -1.47, 0.738),
                 (0.444, 0.205, 0.442), clay if not i else linen, -0.34 if not i else 0.34)
    disc(2.93, -2.94, 0.02, 0.375, 0.053, brass)
    disc(2.93, -2.94, 0.073, 0.24, 0.319, graphite)
    disc(2.93, -2.94, 0.392, 0.69, 0.032, brass, 64)
    disc(2.93, -2.94, 0.424, 0.686, 0.024, glass, 64)
    for i, m in enumerate((enamel, clay, fabric)):
        z = 0.465 + i * 0.034
        angle = i * 0.12
        box((3.163, -2.8, z), (0.262, 0.351, 0.027), linen, angle)
        for side in (-1, 1):
            box((3.163, -2.8, z + side * 0.015), (0.273, 0.36, 0.003), m, angle)
        box((3.163 - 0.133 * cos(angle), -2.8 - 0.133 * sin(angle), z),
            (0.007, 0.36, 0.028), m, angle)
    planter(3.32, -3.12, 0.449, 0.28)
    planter(4.537, -2.637, 0.02, 1.1)

    # 원형 펜던트와 직선 업무등.
    for x, y, z, radius in [(2.93, -2.91, 2.84, 0.765), (2.93, -2.91, 3.18, 0.502)]:
        for i in range(48):
            a, b = i * tau / 48, (i + 1) * tau / 48
            p = (x + radius * cos(a), y + radius * sin(a))
            q = (x + radius * cos(b), y + radius * sin(b))
            rod((*p, z), (*q, z), 0.034, brass)
            rod((*p, z - 0.034), (*q, z - 0.034), 0.018, light)
            if i % 16 == 0:
                rod((*p, z), (*p, 5.2), 0.006, graphite, 5)
    for x in (-3.29, -1.07):
        rod((x, -0.13, 2.52), (x, -0.13, 5.2), 0.007, graphite)
    box((-2.18, -0.13, 2.51), (2.866, 0.116, 0.10), graphite)
    box((-2.18, -0.13, 2.449), (2.816, 0.096, 0.026), light)
    for m, intensity in [(light, 145), (cyan, 55)]:
        m.node_tree.nodes.get("Principled BSDF").inputs["Emission Strength"].default_value = intensity

    # 손잡이와 잔 몸체의 스케일을 맞추고 바닥·굽·테두리·내벽을 닫힌 단면으로 만든다.
    import numpy as np

    def porcelain(name, base, band, gloss, seed):
        m = material(name, base, gloss)
        tree = m.node_tree
        shader = tree.nodes.get("Principled BSDF")
        size = 512
        v, u = np.mgrid[0:size, 0:size] / size
        random_map = np.random.default_rng(seed)
        pores = random_map.standard_normal((size, size))
        grain = np.sin(tau * (v * 37 + 0.07 * np.sin(6 * tau * u)))
        edge = 0.664 + 0.023 * np.sin(5 * tau * u) + 0.009 * np.cos(11 * tau * u)
        mask = ((v > edge) & (v < 0.765)) | ((v > 0.79) & (v < 0.812))
        color = np.where(mask[:, :, None], band, base)
        flecks = np.maximum(pores - 2.3, 0)
        delta = 0.014 * grain - 0.33 * flecks
        color = color * np.maximum(0.12, 1 + delta[:, :, None])
        rough = np.clip(gloss + 0.009 * grain + 0.12 * flecks - 0.055 * mask, 0.06, 0.94)
        height = 0.012 * grain - 0.044 * flecks + 0.012 * mask
        dx = np.roll(height, 1, 1) - np.roll(height, -1, 1)
        dy = np.roll(height, 1, 0) - np.roll(height, -1, 0)
        normal = np.stack((dx, dy, np.ones_like(dx)), axis=2)
        normal /= np.linalg.norm(normal, axis=2, keepdims=True)
        for channel, pixels in [("Base Color", color), ("Roughness", rough[:, :, None]),
                                ("Normal", normal * 0.5 + 0.5)]:
            image = bpy.data.images.new(name + "_" + channel, size, size, alpha=False)
            rgba = np.ones((size, size, 4), dtype=np.float32)
            if channel == "Base Color":
                rgba[:, :, :3] = np.clip(1.055 * pixels ** (1 / 2.4) - 0.055, 0, 1)
            else:
                image.colorspace_settings.name = "Non-Color"
                rgba[:, :, :3] = pixels
            image.pixels.foreach_set(rgba.ravel())
            image.pack()
            tex = tree.nodes.new("ShaderNodeTexImage")
            tex.image = image
            output = tex.outputs["Color"]
            if channel == "Normal":
                bump = tree.nodes.new("ShaderNodeNormalMap")
                tree.links.new(output, bump.inputs["Color"])
                output = bump.outputs["Normal"]
            tree.links.new(output, shader.inputs[channel])
        return m

    white = porcelain("CobaltGlaze", (0.92, 0.88, 0.76), (0.018, 0.117, 0.322), 0.16, 11)
    celadon = porcelain("Celadon", (0.102, 0.38, 0.352), (0.85, 0.63, 0.303), 0.32, 12)

    coffee = material("Espresso", (0.045, 0.013, 0.004), 0.15)
    weather(coffee, 323, 0.19, "stone")
    saucers = Batch("Saucer")

    def mug(x, y, z, m, side):
        # 받침의 굽에서 가장자리까지 얇게 말아 올려 띠 모양 하이라이트를 만든다.
        rim = [(0.046, 0), (0.051, 0.003), (0.081, 0.011), (0.089, 0.016),
               (0.089, 0.018), (0.087, 0.019), (0.075, 0.014), (0.051, 0.008)]
        start = len(saucers.verts)
        n = 64
        for i, (r, h) in enumerate(rim):
            for j in range(n):
                a = tau * j / n
                saucers.verts.append((x + r * cos(a), y + r * sin(a), z + h))
            if i:
                k = start + (i - 1) * n
                for j in range(n):
                    a, b = k + j, k + (j + 1) % n
                    saucers.poly((a, b, b + n, a + n), brass if i == 4 else enamel)
        saucers.poly(list(reversed(range(start, start + n))), enamel)
        saucers.poly(list(range(len(saucers.verts) - n, len(saucers.verts))), enamel)
        z += 0.008
        cup = Batch("Cup")
        profile = [(0.033, 0), (0.039, 0.002), (0.043, 0.012), (0.048, 0.094),
                   (0.0477, 0.098), (0.046, 0.099), (0.044, 0.098), (0.0437, 0.095),
                   (0.039, 0.016), (0.035, 0.009)]
        n = 48
        for r, h in profile:
            for j in range(n):
                a = tau * j / n
                cup.verts.append((x + r * cos(a), y + r * sin(a), z + h))
        for i in range(len(profile) - 1):
            for j in range(n):
                a, b = i * n + j, i * n + (j + 1) % n
                cup.poly((a, b, b + n, a + n), m)
        cup.poly(list(reversed(range(n))), m)
        cup.poly(list(range(len(cup.verts) - n, len(cup.verts))), m)
        start = len(cup.verts)
        for i in range(21):
            a = math.pi * (i / 20 - 0.5)
            for j in range(10):
                b = tau * j / 10
                r = 0.031 + 0.0065 * cos(b)
                cup.verts.append((x + side * (0.041 + r * cos(a)), y + side * 0.0065 * sin(b),
                                  z + 0.052 + r * sin(a)))
        for i in range(20):
            for j in range(10):
                a, b = start + i * 10 + j, start + i * 10 + (j + 1) % 10
                cup.poly((a, b, b + 10, a + 10), m)
        cup.poly(list(reversed(range(start, start + 10))), m)
        cup.poly(list(range(start + 200, start + 210)), m)
        obj = cup.finish()
        mesh = obj.data
        uv = mesh.uv_layers.active.data
        for face in mesh.polygons:
            face.use_smooth = True
            coords = [mesh.vertices[mesh.loops[j].vertex_index].co for j in face.loop_indices]
            angles = [math.atan2(p.y - y, p.x - x) / tau % 1 for p in coords]
            seam = max(angles) - min(angles) > 0.5
            for j, p, a in zip(face.loop_indices, coords, angles):
                if mesh.loops[j].vertex_index >= start:
                    # 손잡이의 호 길이와 둘레를 각각 U, V로 편다. 양 끝의 마개는 평면 투영한다.
                    ring, segment = divmod(mesh.loops[j].vertex_index - start, 10)
                    if len(coords) == 3:
                        uv[j].uv = ((p.y - y) * 4, (p.z - z) * 4)
                    else:
                        if segment == 0 and any((mesh.loops[k].vertex_index - start) % 10 == 9
                                                for k in face.loop_indices):
                            segment = 10
                        uv[j].uv = (ring / 60, segment * 0.04 + 0.12)
                elif abs(face.normal.z) > 0.99:
                    uv[j].uv = ((p.x - x) * 4 + 0.3, (p.y - y) * 4 + 0.3)
                else:
                    uv[j].uv = (a + int(seam and a < 0.5), (p.z - z) * 9.85)
        disc(x, y, z + 0.078, 0.0434, 0.003, coffee, 48)
        return obj

    cups = [mug(-3.398, -0.301, 0.794, white, -1), mug(-0.954, -0.316, 0.794, celadon, 1),
            mug(2.67, -3.1, 0.449, white, -1), mug(2.83, -2.8, 0.449, celadon, 1)]
    room = shell.finish(0.012)
    couch = soft.finish(0.044)
    plates = saucers.finish()
    for obj in (couch, plates):
        for face in obj.data.polygons:
            face.use_smooth = True
    fittings = detail.finish()
    objects = [room, wood.finish(0.008), couch, plates, fittings, *cups]
    # 목재 셸과 가죽 패널을 같은 곡면으로 휘고 등받이를 뒤로 기울인다.
    for obj in (trim.finish(0.014), pads.finish(0.024), stitching.finish()):
        for vertex in obj.data.vertices:
            p = vertex.co
            if p.y < -1.29 and p.z > 0.47 and min(abs(p.x - x) for x in chairs) < 0.26:
                dx = min(abs(p.x - x) for x in chairs)
                p.y += 1.12 * dx * dx - 0.17 * (p.z - 0.49)
        obj.data.update()
        objects.append(obj)
    for obj in objects:
        mesh = obj.data
        for face in mesh.polygons:
            m = mesh.materials[face.material_index]
            if m == leaf:
                face.use_smooth = True
                indices = [mesh.loops[j].vertex_index for j in face.loop_indices]
                cap = len({blade_uv[v][1] for v in indices}) == 1
                for j, index in zip(face.loop_indices, indices):
                    u, v = blade_uv[index]
                    if cap:
                        # 단면의 위아래 꼭짓점이 같은 UV에 겹치지 않도록 펼친다.
                        v += cap_offset[index]
                    mesh.uv_layers.active.data[j].uv = (u, v)
            if m == stem and abs(face.normal.z) < 0.9:
                face.use_smooth = True
            if m in (stem, soil):
                for j in face.loop_indices:
                    mesh.uv_layers.active.data[j].uv *= 14
            if m == leather:
                face.use_smooth = True
                for j in face.loop_indices:
                    mesh.uv_layers.active.data[j].uv *= 13
            if m in (oak, fabric, linen, floor):
                scale = 4 if m in (fabric, linen) else 1.5
                for j in face.loop_indices:
                    mesh.uv_layers.active.data[j].uv *= scale
            if obj == fittings and mesh.loops[face.loop_start].vertex_index in curved_uv:
                coords = [curved_uv[mesh.loops[j].vertex_index] for j in face.loop_indices]
                if len({v for _, v in coords}) == 1:
                    continue  # 원통의 평평한 뚜껑은 평면 투영과 분리된 법선을 유지한다.
                face.use_smooth = True
                # 마지막 열은 U=0 대신 1로 잇고 극점은 양옆 경도의 중간에 둔다.
                columns = [u for u, _ in coords if u is not None]
                wrap = max(columns) - min(columns) > 0.5
                columns = [1 if wrap and u == 0 else u for u in columns]
                for j, (u, v) in zip(face.loop_indices, coords):
                    if u is None:
                        u = sum(columns) / len(columns)
                    elif wrap and u == 0:
                        u = 1
                    mesh.uv_layers.active.data[j].uv = (u, v)
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = room
    bpy.ops.object.join()
    return room
