#!/usr/bin/env python3
# 머티리얼 쇼케이스 콘텐츠 생성기다(Docs/Design/MaterialSystem/20-Showcase.ko.md 20.5절).
#
# 이 폴더에 메시 glb·텍스처 png·머티리얼 원천(Materials/*.rmaterial)·임포트 명령
# (import_showcase.sh)을 만든다. 출력은 입력이 같으면 byte까지 같다(id는 이름에서 uuid5로 정한다).
#
# 사용: python Programs/Sandbox/TestContent/Sources/Showcase/make_showcase.py
#       bash Programs/Sandbox/TestContent/Sources/Showcase/import_showcase.sh
# 필요: Python 3.10+, Pillow(이름표·타일 이미지).

import json
import math
import os
import struct
import sys
import uuid

try:
    from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont
except ImportError:
    sys.exit("make_showcase.py: Pillow is required (pip install pillow)")

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
FONT_DIR = os.path.join(REPO, "Engine", "Source", "ThirdParty", "TestFontRoboto",
                        "roboto-3-classic-v3.016", "hinted", "static")

# id 이름 공간이다. 에셋·노드·파라미터 id는 모두 이 공간의 uuid5라서 다시 만들어도 같다.
ID_NAMESPACE = uuid.UUID("5c0e6a3e-7d21-4b8e-9a51-2f6c0e5d1a00")

# 로직 경로 뿌리다. 맵 코드(MaterialShowcase.cpp)가 같은 경로로 찾는다.
GAME_ROOT = "/Game/Showcase"

# SubsurfaceProfile 에셋(TestContent/Content/Profiles/SP_SkinDefault — UE 기본값)이다.
SKIN_PROFILE_ID = "13278c43-2001-4393-a826-0fbb311c7d4b"

# 빗금 texture의 한 변, 줄 수, 잉크 세기다.
HATCHING_SIZE = 256
HATCHING_LINES = 6
HATCHING_INK = 0.9

# 메시 해상도다.
SPHERE_RADIUS_M = 0.5
SPHERE_SEGMENTS = 96
SPHERE_RINGS = 48
PEDESTAL_SEGMENTS = 64
PLAQUE_WIDTH_M = 1.2
PLAQUE_HEIGHT_M = 0.3
PLAQUE_DEPTH_M = 0.02

# 이름표 atlas: 4열 × 16행, 칸 1024 × 256(가로 4:1 — 이름표 판과 같은 비). 채널마다 mask 하나다:
# R 제목 글자, G 그림자(제목·부제 글자를 옮겨 흐린 것), B 부제 글자. 선형(sRGB 끔)으로 가져온다.
LABEL_COLUMNS = 5
LABEL_ROWS = 26
LABEL_CELL_W = 768
LABEL_CELL_H = 192
LABEL_TITLE_PX = 78
LABEL_SUBTITLE_PX = 38
LABEL_MARGIN_PX = 36
LABEL_TITLE_Y = 26
LABEL_SUBTITLE_Y = 120
LABEL_SHADOW_OFFSET_PX = (5, 5)
LABEL_SHADOW_BLUR_PX = 4

# 타일 텍스처다(줄 6 M_Tiles·M_Parallax·M_Triplanar).
TILE_TEXTURE_SIZE = 512
TILE_COUNT = 4
TILE_GROUT_PX = 6
TILE_BEVEL_PX = 14
TILE_NORMAL_STRENGTH = 3.0

# 바닥 텍스처(M_ShowcaseFloor)다: 한 장이 바닥 2 × 2칸(한 칸 100 cm)이고, 격자 선은 칸 경계 양쪽
# 2 cm씩이다. 수식 격자는 먼 곳에서 선이 화소보다 가늘어져 자글거리므로 밉맵 있는 텍스처로 굽는다.
FLOOR_TEXTURE_SIZE = 1024
FLOOR_TEXTURE_CELLS = 2
FLOOR_CELL_CM = 100.0
FLOOR_LINE_HALF_CM = 2.0
# 칸 명암 둘(바둑 무늬)과 선 색이다(선형).
FLOOR_TONES = (0.05, 0.065)
FLOOR_LINE_COLOR = (0.16, 0.165, 0.175)
# 화소 하나를 축마다 나누어 평균하는 표본 수다(밉 0의 선 가장자리 계단을 없앤다).
FLOOR_SUPERSAMPLES = 8

# 도입 터널(20.14절) 천장 가운데 발광 띠의 간격·길이·폭(cm)과 밝기(선형 HDR — 어두운 터널에서
# 리듬이 보이게)다. 터널 치수는 MaterialShowcaseLayout.h에 있고, 띠 수치는 이 머티리얼에만 있다.
TUNNEL_LAMP_SPACING_CM = 300.0
TUNNEL_LAMP_LENGTH_CM = 30.0
TUNNEL_LAMP_HALF_WIDTH_CM = 30.0
TUNNEL_LAMP_COLOR = (4.0, 3.2, 2.2)

# 먼 곳 무늬 거르기(20.15절)다. 무늬 좌표(한 주기 = 1)의 pixel당 주기 × detail이 START보다 작으면
# 무늬 그대로, END보다 크면 한 주기 평균이다(주기 4 pixel → 2 pixel, Nyquist 0.5).
PATTERN_FADE_START = 0.25
PATTERN_FADE_END = 0.5
# detail은 한 주기 안의 날카로운 변화 배수다.
BAND_DETAIL = 2.0
ABS_SINE_DETAIL = 2.0
CRT_TRIAD_DETAIL = 3.0
THIN_LINE_DETAIL = 4.0
NOISE_STREAK_DETAIL = 4.0
CARBON_WEAVE_DETAIL = 6.0
# 한 주기 평균(수치 적분 — 무늬 식을 2048 × 2048 표본으로 잰 값)이다.
ABS_SINE_MEAN = 0.637
HALF_BAND_MEAN = 0.5
NOISE_MEAN = 0.5
DENIM_TWILL_MEAN = 0.666
HOLOGRAM_SCAN_MEAN = 0.55
TARTAN_WIDE_MEAN = 0.510
TARTAN_THIN_MEAN = 0.116
TARTAN_CROSS_MEAN = 0.090
LEAF_VEINS_MEAN = 0.033
GRID_LINE_MEAN = 0.135
CRT_TRIAD_MEAN = (0.33, 0.33, 0.34)
BRICK_MORTAR_MEAN = 0.194
HEX_GROUT_MEAN = 0.225
TRUCHET_LINE_MEAN = 0.267
POLKA_DOT_MEAN = 0.238
SCALES_RIM_MEAN = 0.679
CIRCUIT_COPPER_MEAN = 0.174

# 구 둘레에 무늬 두 칸(UV 2 × 1)을 놓는 머티리얼의 U 밀기다. 구 UV 이음매를 카메라 반대쪽으로
# 돌려 두었으므로 카메라 정면이 u 0.5, 곧 두 칸의 경계(2u = 1)에 온다. 반 칸 밀어 한 칸의 가운데가
# 정면에 오게 한다(그러지 않으면 무늬가 정면에서 반으로 갈라져 보인다 — 사용자 발견 2026-12-11).
FRONT_TILE_SHIFT = (0.5, 0.0)

# 반사 환경 cube(줄 6 M_Cubemap)의 면 한 변이다.
CUBE_FACE_SIZE = 256
# 텍스처 배열(M_TextureArray)의 층 수와 한 변이다.
ARRAY_LAYERS = 4
ARRAY_SIZE = 256
# 볼륨 텍스처(M_VolumeTexture)의 한 변(조각 수)과 조각을 늘어놓은 격자다(가로 8 × 세로 8).
VOLUME_SIZE = 64
VOLUME_TILES_PER_ROW = 8

# Transmission SubsurfaceProfile(TestContent/Content/Profiles/SP_Transmission)이다.
TRANSMISSION_PROFILE_ID = "1ebc265f-574d-44d9-9672-9e2a9f86460e"

# 맵 코드가 쓰는 전시물 표 헤더다(make_showcase.py가 쓴다).
EXHIBITS_HEADER = os.path.join(REPO, "Programs", "Sandbox", "Private",
                               "MaterialShowcaseExhibits.h")


def asset_id(name):
    return str(uuid.uuid5(ID_NAMESPACE, "asset:" + name))


def guid(*parts):
    return str(uuid.uuid5(ID_NAMESPACE, ":".join(str(p) for p in parts)))


# ---------------------------------------------------------------------------
# glb 쓰기
# ---------------------------------------------------------------------------

def write_glb(path, name, positions, normals, uvs, indices):
    """한 primitive(POSITION·NORMAL·TEXCOORD_0·uint32 index)짜리 glb를 쓴다. 단위 m, Y 위.
    glTF 머티리얼은 두지 않는다(임포터가 머티리얼 에셋을 따로 만들지 않게 — 맵이 머티리얼을 준다)."""
    count = len(positions)
    assert len(normals) == count and len(uvs) == count
    # 아래 생성 함수는 앞면을 +Z로 만든다. 임포터(UE와 같은 축 (x, z, y))는 파일의 +X를 엔진 앞(+X)으로
    # 옮기므로 수직축으로 돌려, 만든 앞면이 엔진 -X(보는 사람 쪽)를 향하게 한다.
    positions = [(-z, y, x) for x, y, z in positions]
    normals = [(-z, y, x) for x, y, z in normals]
    pos_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
    nrm_bytes = b"".join(struct.pack("<3f", *n) for n in normals)
    uv_bytes = b"".join(struct.pack("<2f", *t) for t in uvs)
    idx_bytes = b"".join(struct.pack("<I", i) for i in indices)
    views = []
    blob = b""
    for data in (pos_bytes, nrm_bytes, uv_bytes, idx_bytes):
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data)})
        blob += data
        blob += b"\0" * ((4 - len(blob) % 4) % 4)
    lo = [min(p[i] for p in positions) for i in range(3)]
    hi = [max(p[i] for p in positions) for i in range(3)]
    doc = {
        "asset": {"version": "2.0", "generator": "Rocks make_showcase.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": name}],
        "meshes": [{"name": name, "primitives": [{
            "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
            "indices": 3}]}],
        "buffers": [{"byteLength": len(blob)}],
        "bufferViews": [dict(views[0], target=34962), dict(views[1], target=34962),
                        dict(views[2], target=34962), dict(views[3], target=34963)],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": count, "type": "VEC3",
             "min": lo, "max": hi},
            {"bufferView": 1, "componentType": 5126, "count": count, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": count, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5125, "count": len(indices), "type": "SCALAR"},
        ],
    }
    js = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    js += b" " * ((4 - len(js) % 4) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(js), 0x4E4F534A))
        f.write(js)
        f.write(struct.pack("<II", len(blob), 0x004E4942))
        f.write(blob)


def make_sphere():
    """원점 중심 UV 구다. u는 경도(0..1), v는 위(0)에서 아래(1)."""
    positions, normals, uvs, indices = [], [], [], []
    for ring in range(SPHERE_RINGS + 1):
        v = ring / SPHERE_RINGS
        theta = v * math.pi
        for seg in range(SPHERE_SEGMENTS + 1):
            u = seg / SPHERE_SEGMENTS
            phi = u * 2.0 * math.pi
            n = (math.sin(theta) * math.cos(phi), math.cos(theta), -math.sin(theta) * math.sin(phi))
            normals.append(n)
            positions.append(tuple(SPHERE_RADIUS_M * c for c in n))
            uvs.append((u, v))
    stride = SPHERE_SEGMENTS + 1
    for ring in range(SPHERE_RINGS):
        for seg in range(SPHERE_SEGMENTS):
            a = ring * stride + seg
            b = a + stride
            # 바깥에서 보아 반시계(glTF 앞면)다.
            if ring != 0:
                indices += [a, b, a + 1]
            if ring != SPHERE_RINGS - 1:
                indices += [a + 1, b, b + 1]
    return positions, normals, uvs, indices


# 받침대 단면(반지름 m, 높이 m)이다. 위에서 아래로 내려가는 바깥 윤곽이고, 구간마다 법선이 따로라
# 모서리가 또렷하다.
PEDESTAL_PROFILE = [
    (0.0, 0.30), (0.40, 0.30), (0.42, 0.285), (0.42, 0.265), (0.33, 0.245),
    (0.25, 0.215), (0.23, 0.09), (0.30, 0.065), (0.44, 0.045), (0.46, 0.03),
    (0.46, 0.0), (0.0, 0.0),
]


def make_pedestal():
    positions, normals, uvs, indices = [], [], [], []
    total = sum(math.dist(PEDESTAL_PROFILE[i], PEDESTAL_PROFILE[i + 1])
                for i in range(len(PEDESTAL_PROFILE) - 1))
    walked = 0.0
    for i in range(len(PEDESTAL_PROFILE) - 1):
        (r0, y0), (r1, y1) = PEDESTAL_PROFILE[i], PEDESTAL_PROFILE[i + 1]
        length = math.dist((r0, y0), (r1, y1))
        # 단면 진행 방향(dr, dy)의 바깥 법선은 (-dy, dr)이다(위에서 아래로 도는 윤곽).
        nr, ny = (y0 - y1) / length, (r1 - r0) / length
        if r0 == 0.0 and r1 == 0.0:
            continue
        base = len(positions)
        v0, v1 = walked / total, (walked + length) / total
        for seg in range(PEDESTAL_SEGMENTS + 1):
            u = seg / PEDESTAL_SEGMENTS
            phi = u * 2.0 * math.pi
            c, s = math.cos(phi), -math.sin(phi)
            for r, y, v in ((r0, y0, v0), (r1, y1, v1)):
                positions.append((r * c, y, r * s))
                normals.append((nr * c, ny, nr * s))
                uvs.append((u, v))
        for seg in range(PEDESTAL_SEGMENTS):
            a = base + seg * 2
            # 축 위 점(반지름 0)에서는 두 삼각형 중 하나가 넓이 0이라 빼고 부채꼴로 둔다.
            if r0 != 0.0:
                indices += [a, a + 1, a + 2]
            if r1 != 0.0:
                indices += [a + 2, a + 1, a + 3]
        walked += length
    return positions, normals, uvs, indices


def make_plaque():
    """이름표 판이다. 앞면(+Z)에 글자 칸 UV 0..1(u 왼→오, v 위→아래), 나머지 면은 칸 가장자리의
    바탕색 한 점을 읽는다."""
    w, h, d = PLAQUE_WIDTH_M / 2, PLAQUE_HEIGHT_M / 2, PLAQUE_DEPTH_M / 2
    edge_uv = (0.004, 0.5)
    faces = [
        # (법선, 네 모서리(왼아래·오아래·오위·왼위), 앞면 여부)
        ((0, 0, 1), [(-w, -h, d), (w, -h, d), (w, h, d), (-w, h, d)], True),
        ((0, 0, -1), [(w, -h, -d), (-w, -h, -d), (-w, h, -d), (w, h, -d)], False),
        ((1, 0, 0), [(w, -h, d), (w, -h, -d), (w, h, -d), (w, h, d)], False),
        ((-1, 0, 0), [(-w, -h, -d), (-w, -h, d), (-w, h, d), (-w, h, -d)], False),
        ((0, 1, 0), [(-w, h, d), (w, h, d), (w, h, -d), (-w, h, -d)], False),
        ((0, -1, 0), [(-w, -h, -d), (w, -h, -d), (w, -h, d), (-w, -h, d)], False),
    ]
    positions, normals, uvs, indices = [], [], [], []
    for normal, corners, front in faces:
        base = len(positions)
        corner_uvs = [(0, 1), (1, 1), (1, 0), (0, 0)] if front else [edge_uv] * 4
        for p, t in zip(corners, corner_uvs):
            positions.append(p)
            normals.append(normal)
            uvs.append(t)
        indices += [base, base + 1, base + 2, base, base + 2, base + 3]
    return positions, normals, uvs, indices


# ---------------------------------------------------------------------------
# 이미지
# ---------------------------------------------------------------------------

def write_label_atlas(path, exhibits):
    """R 제목·B 부제 글자 mask와 G 그림자 mask를 담은 atlas다(M_ShowcaseLabel이 판·그림자·부제·제목
    순으로 섞는다)."""
    title_font = ImageFont.truetype(os.path.join(FONT_DIR, "Roboto-Bold.ttf"), LABEL_TITLE_PX)
    sub_font = ImageFont.truetype(os.path.join(FONT_DIR, "Roboto-Regular.ttf"), LABEL_SUBTITLE_PX)
    size = (LABEL_COLUMNS * LABEL_CELL_W, LABEL_ROWS * LABEL_CELL_H)
    title = Image.new("L", size, 0)
    subtitle = Image.new("L", size, 0)
    title_draw = ImageDraw.Draw(title)
    subtitle_draw = ImageDraw.Draw(subtitle)
    limit = LABEL_CELL_W - 2 * LABEL_MARGIN_PX - LABEL_SHADOW_OFFSET_PX[0]
    for exhibit in exhibits:
        for text, font in ((exhibit["title"], title_font), (exhibit["subtitle"], sub_font)):
            width = title_draw.textlength(text, font=font)
            if width > limit:
                sys.exit(f"make_showcase.py: label text '{text}' is {width:.0f} px wide; the cell "
                         f"allows {limit} px (shorten it)")
        col, row = exhibit["cell"]
        x = col * LABEL_CELL_W + LABEL_MARGIN_PX
        y = row * LABEL_CELL_H
        title_draw.text((x, y + LABEL_TITLE_Y), exhibit["title"], font=title_font, fill=255)
        subtitle_draw.text((x, y + LABEL_SUBTITLE_Y), exhibit["subtitle"], font=sub_font,
                           fill=255)
    # 그림자: 두 글자 mask를 합쳐 오른쪽 아래로 옮기고 흐린다. 칸 여백(36 px)이 옮김·흐림보다 넓어
    # 이웃 칸으로 번지지 않는다.
    shadow = ImageChops.lighter(title, subtitle)
    shadow = ImageChops.offset(shadow, *LABEL_SHADOW_OFFSET_PX)
    shadow = shadow.filter(ImageFilter.GaussianBlur(LABEL_SHADOW_BLUR_PX))
    Image.merge("RGB", (title, shadow, subtitle)).save(path, optimize=False)


def tile_height(px, py):
    """타일 높이(0 줄눈 .. 1 타일 윗면)다. 가장자리는 경사(bevel)다."""
    cell = TILE_TEXTURE_SIZE / TILE_COUNT
    fx, fy = px % cell, py % cell
    edge = min(fx, fy, cell - 1 - fx, cell - 1 - fy)
    if edge < TILE_GROUT_PX:
        return 0.0
    return min(1.0, (edge - TILE_GROUT_PX) / TILE_BEVEL_PX)


def floor_line_coverage(index):
    """바닥 텍스처 한 축의 화소 index가 격자 선에 덮이는 비율(0..1)이다(화소 안 균등 표본 평균)."""
    cell_px = FLOOR_TEXTURE_SIZE / FLOOR_TEXTURE_CELLS
    covered = 0
    for sample in range(FLOOR_SUPERSAMPLES):
        position = (index + (sample + 0.5) / FLOOR_SUPERSAMPLES) / cell_px
        fraction = position - math.floor(position)
        edge_cm = min(fraction, 1.0 - fraction) * FLOOR_CELL_CM
        if edge_cm < FLOOR_LINE_HALF_CM:
            covered += 1
    return covered / FLOOR_SUPERSAMPLES


def write_floor_texture(path):
    """RGB는 칸 명암(바둑)과 격자 선 색(sRGB), A는 선 mask(선형 — roughness를 고른다)다."""
    size = FLOOR_TEXTURE_SIZE
    cell_px = size // FLOOR_TEXTURE_CELLS
    coverage = [floor_line_coverage(i) for i in range(size)]
    image = Image.new("RGBA", (size, size))
    pixels = image.load()
    for y in range(size):
        for x in range(size):
            # 두 축 선의 합집합 덮임이다.
            line = coverage[x] + coverage[y] - coverage[x] * coverage[y]
            tone = FLOOR_TONES[((x // cell_px) + (y // cell_px)) % 2]
            rgb = tuple(to_srgb8(tone + (c - tone) * line) for c in FLOOR_LINE_COLOR)
            pixels[x, y] = rgb + (int(round(line * 255)),)
    image.save(path, optimize=False)


def write_tile_textures(albedo_path, normal_path, height_path):
    size = TILE_TEXTURE_SIZE
    cell = size // TILE_COUNT
    heights = [[tile_height(x, y) for x in range(size)] for y in range(size)]
    albedo = Image.new("RGB", (size, size))
    normal = Image.new("RGB", (size, size))
    height = Image.new("L", (size, size))
    tints = [(176, 112, 74), (160, 98, 64), (186, 124, 84), (150, 92, 60)]
    ap = albedo.load()
    np_ = normal.load()
    hp = height.load()
    for y in range(size):
        for x in range(size):
            hgt = heights[y][x]
            hp[x, y] = int(round(hgt * 255))
            tint = tints[((x // cell) + 3 * (y // cell)) % len(tints)]
            if hgt <= 0.0:
                ap[x, y] = (70, 66, 60)
            else:
                ap[x, y] = tint
            dx = heights[y][(x + 1) % size] - heights[y][(x - 1) % size]
            dy = heights[(y + 1) % size][x] - heights[(y - 1) % size][x]
            # UE식(DirectX) normal map이다: 녹색 +는 이미지 아래(+v) 방향이다.
            nx, ny, nz = -dx * TILE_NORMAL_STRENGTH, -dy * TILE_NORMAL_STRENGTH, 1.0
            inv = 1.0 / math.sqrt(nx * nx + ny * ny + nz * nz)
            np_[x, y] = tuple(int(round((c * inv * 0.5 + 0.5) * 255)) for c in (nx, ny, nz))
    albedo.save(albedo_path, optimize=False)
    normal.save(normal_path, optimize=False)
    height.save(height_path, optimize=False)


def to_srgb8(c):
    c = max(0.0, min(1.0, c))
    s = c * 12.92 if c <= 0.0031308 else 1.055 * c ** (1.0 / 2.4) - 0.055
    return int(round(s * 255))


def environment_color(d):
    """반사 환경(Z 위 월드 방향 d)의 선형 색이다: 하늘 기울기, 따뜻한 지평선, 어두운 바닥, 사각
    softbox 둘과 작은 해."""
    x, y, z = d
    if z >= 0.0:
        t = min(1.0, z * 1.6)
        sky = tuple(h + (zn - h) * t for h, zn in zip((0.95, 0.62, 0.36), (0.12, 0.28, 0.75)))
    else:
        t = min(1.0, -z * 6.0)
        sky = tuple(h + (g - h) * t for h, g in zip((0.35, 0.25, 0.18), (0.04, 0.035, 0.03)))
    # softbox: 방위각·고도로 정한 사각 창(카메라 쪽 −X에서 보면 구체 양옆 위에 비친다).
    azimuth = math.degrees(math.atan2(y, x))
    elevation = math.degrees(math.asin(max(-1.0, min(1.0, z))))
    for center_az, center_el, half_az, half_el in ((140.0, 25.0, 18.0, 10.0),
                                                   (-150.0, 35.0, 10.0, 16.0)):
        delta = (azimuth - center_az + 180.0) % 360.0 - 180.0
        if abs(delta) < half_az and abs(elevation - center_el) < half_el:
            return (4.0, 3.9, 3.7)
    sun = (-0.5, 0.35, 0.79)
    if x * sun[0] + y * sun[1] + z * sun[2] > 0.9985:
        return (8.0, 7.0, 5.5)
    return sky


# D3D·Vulkan cube 면의 (u, v) → 방향이다(s, t는 −1..1, t는 아래로). 면 순서 px·nx·py·ny·pz·nz.
CUBE_FACES = [
    ("px", lambda s, t: (1.0, -t, -s)),
    ("nx", lambda s, t: (-1.0, -t, s)),
    ("py", lambda s, t: (s, 1.0, t)),
    ("ny", lambda s, t: (s, -1.0, -t)),
    ("pz", lambda s, t: (s, -t, 1.0)),
    ("nz", lambda s, t: (-s, -t, -1.0)),
]


def write_cube_faces(prefix):
    """cube 면 여섯(prefix_px.png …)을 쓰고 (면 이름, 파일 이름) 목록을 돌려준다. 방향은 cube를
    읽는 셰이더 벡터 그대로(월드, Z 위)다."""
    size = CUBE_FACE_SIZE
    files = []
    for face, direction in CUBE_FACES:
        image = Image.new("RGB", (size, size))
        px = image.load()
        for j in range(size):
            t = (j + 0.5) / size * 2.0 - 1.0
            for i in range(size):
                s = (i + 0.5) / size * 2.0 - 1.0
                dx, dy, dz = direction(s, t)
                inv = 1.0 / math.sqrt(dx * dx + dy * dy + dz * dz)
                color = environment_color((dx * inv, dy * inv, dz * inv))
                px[i, j] = tuple(to_srgb8(c) for c in color)
        name = f"{prefix}_{face}.png"
        image.save(os.path.join(HERE, name), optimize=False)
        files.append((face, name))
    return files


def write_array_layers(prefix):
    """텍스처 배열 층 넷: 점·줄·바둑·고리 무늬를 층마다 다른 색으로 그린다."""
    size = ARRAY_SIZE
    colors = [((240, 190, 40), (40, 30, 70)), ((40, 200, 220), (20, 40, 60)),
              ((230, 70, 110), (250, 240, 230)), ((120, 220, 90), (30, 60, 30))]
    files = []
    for layer in range(ARRAY_LAYERS):
        image = Image.new("RGB", (size, size))
        px = image.load()
        fg, bg = colors[layer]
        for y in range(size):
            for x in range(size):
                u, v = x / size, y / size
                if layer == 0:
                    on = math.hypot((u * 8) % 1 - 0.5, (v * 8) % 1 - 0.5) < 0.3
                elif layer == 1:
                    on = (u * 10 + v * 10) % 1 < 0.5
                elif layer == 2:
                    on = (int(u * 8) + int(v * 8)) % 2 == 0
                else:
                    on = (math.hypot(u - 0.5, v - 0.5) * 12) % 1 < 0.45
                px[x, y] = fg if on else bg
        name = f"{prefix}{layer}.png"
        image.save(os.path.join(HERE, name), optimize=False)
        files.append(name)
    return files


def write_hatching_texture(path):
    """그림자 빗금(ToonProfile hatchingTexture) 네 채널이다. R이 가장 옅고 A가 가장 진하다. 진할수록 같은
    자리에 선을 더하고 두껍게 해 단계가 바뀌어도 선이 이어진다. 네 방향으로 이어 붙는다."""
    size = HATCHING_SIZE
    # 채널마다 (오른쪽 위로 가는 선의 폭, 오른쪽 아래로 가는 선의 폭)이다. 폭은 줄 간격에 대한 비율이다.
    widths = ((0.16, 0.0), (0.28, 0.0), (0.32, 0.24), (0.42, 0.4))
    image = Image.new("RGBA", (size, size))
    px = image.load()
    for y in range(size):
        for x in range(size):
            distances = []
            for sign in (1, -1):
                phase = (x + sign * y) * HATCHING_LINES / size % 1.0
                distances.append(min(phase, 1.0 - phase))
            value = []
            for pair in widths:
                ink = 0.0
                for distance, width in zip(distances, pair):
                    # 선 가장자리를 texel 하나쯤으로 부드럽게 한다.
                    edge = (width * 0.5 - distance) * size / HATCHING_LINES + 0.5
                    ink = max(ink, min(max(edge, 0.0), 1.0) if width > 0.0 else 0.0)
                value.append(round(255 * (1.0 - ink * HATCHING_INK)))
            px[x, y] = tuple(value)
    image.save(path, optimize=False)


def write_volume_tiles(path):
    """볼륨 텍스처 조각(z)을 가로 VOLUME_TILES_PER_ROW개씩 늘어놓은 한 장이다. 무늬는 gyroid
    면(sin x cos y + sin y cos z + sin z cos x = 0) 둘레의 껍질이고 색은 z를 따라 바뀐다."""
    n = VOLUME_SIZE
    per_row = VOLUME_TILES_PER_ROW
    image = Image.new("RGB", (n * per_row, n * (n // per_row)))
    px = image.load()
    k = 2.0 * math.pi * 2.0 / n
    for z in range(n):
        ox, oy = (z % per_row) * n, (z // per_row) * n
        hue = z / n
        shell_color = tuple(0.5 + 0.5 * math.cos(2.0 * math.pi * (hue + o)) for o in (0.0, 0.33, 0.67))
        for y in range(n):
            for x in range(n):
                g = (math.sin(x * k) * math.cos(y * k) + math.sin(y * k) * math.cos(z * k) +
                     math.sin(z * k) * math.cos(x * k))
                shell = max(0.0, 1.0 - abs(g) / 0.35)
                color = tuple(0.03 + (c - 0.03) * shell for c in shell_color)
                px[ox + x, oy + y] = tuple(to_srgb8(c) for c in color)
    image.save(path, optimize=False)


# ---------------------------------------------------------------------------
# 머티리얼 그래프
# ---------------------------------------------------------------------------

class Pin:
    def __init__(self, node, name):
        self.node = node
        self.name = name


class Node:
    def __init__(self, graph, node_id):
        self.graph = graph
        self.id = node_id

    def __getitem__(self, pin):
        return Pin(self, pin)


class Graph:
    """rocks.material-source 문서 하나를 짓는다. 숫자·튜플 인자는 상수 노드가 된다."""

    def __init__(self, name):
        self.name = name
        self.nodes = []
        self.edges = []
        self.graph_id = guid(name, "graph")
        self.output = self.add("Material.Output")

    def add(self, node_type, props_type=None, value=None):
        node_id = guid(self.name, "node", len(self.nodes))
        node = {"id": node_id, "type": node_type, "typeVersion": 1}
        if props_type is not None:
            node["properties"] = {"type": props_type, "value": value}
        self.nodes.append(node)
        return Node(self, node_id)

    def pin(self, value):
        if isinstance(value, Pin):
            return value
        if isinstance(value, Node):
            return value["Result"]
        if isinstance(value, (int, float)):
            return self.add("Material.Constant", "ConstantProperties", {"r": float(value)})["Result"]
        if isinstance(value, tuple) and len(value) == 2:
            return self.add("Material.Constant2", "Constant2Properties",
                            {"r": float(value[0]), "g": float(value[1])})["Result"]
        if isinstance(value, tuple) and len(value) == 3:
            return self.add("Material.Constant3", "Constant3Properties",
                            {"constant": {"r": float(value[0]), "g": float(value[1]),
                                          "b": float(value[2]), "a": 1.0}})["Result"]
        raise TypeError(f"{self.name}: unsupported graph value {value!r}")

    def link(self, value, node, pin):
        source = self.pin(value)
        self.edges.append({"from": [source.node.id, source.name], "to": [node.id, pin]})

    def op(self, node_type, props_type=None, value=None, **inputs):
        node = self.add(node_type, props_type, value)
        for pin, source in inputs.items():
            if source is not None:
                self.link(source, node, pin)
        return node["Result"]

    # 수학
    def mul(self, a, b):
        return self.op("Material.Multiply", A=a, B=b)

    def add_(self, a, b):
        return self.op("Material.Add", A=a, B=b)

    def sub(self, a, b):
        return self.op("Material.Subtract", A=a, B=b)

    def div(self, a, b):
        return self.op("Material.Divide", A=a, B=b)

    def lerp(self, a, b, alpha):
        return self.op("Material.LinearInterpolate", A=a, B=b, Alpha=alpha)

    def sin(self, x, period=1.0):
        return self.op("Material.Sine", "SineProperties", {"period": period}, Input=x)

    def frac(self, x):
        return self.op("Material.Frac", Input=x)

    def abs_(self, x):
        return self.op("Material.Abs", Input=x)

    def saturate(self, x):
        return self.op("Material.Saturate", Input=x)

    def one_minus(self, x):
        return self.op("Material.OneMinus", Input=x)

    def power(self, base, exponent):
        return self.op("Material.Power", Base=base, Exponent=exponent)

    def min_(self, a, b):
        return self.op("Material.Min", A=a, B=b)

    def smoothstep(self, lo, hi, value):
        return self.op("Material.SmoothStep", Min=lo, Max=hi, Value=value)

    def mask(self, x, channels):
        value = {c: (c in channels) for c in "rgba"}
        return self.op("Material.ComponentMask", "ComponentMaskProperties", value, Input=x)

    def append(self, a, b):
        return self.op("Material.Append", A=a, B=b)

    def length(self, x):
        return self.op("Material.Length", Input=x)

    def distance(self, a, b):
        return self.op("Material.Distance", A=a, B=b)

    def cos(self, x, period=1.0):
        return self.op("Material.Cosine", "CosineProperties", {"period": period}, Input=x)

    def floor(self, x):
        return self.op("Material.Floor", Input=x)

    def max_(self, a, b):
        return self.op("Material.Max", A=a, B=b)

    def ddx(self, x):
        return self.op("Material.Ddx", Value=x)

    def ddy(self, x):
        return self.op("Material.Ddy", Value=x)

    def dot(self, a, b):
        return self.op("Material.DotProduct", A=a, B=b)

    def step(self, y, x):
        """HLSL step(y, x)다: x >= y면 1, 아니면 0."""
        return self.op("Material.Step", Y=y, X=x)

    def fmod(self, a, b):
        return self.op("Material.Fmod", A=a, B=b)

    def atan2(self, y, x):
        return self.op("Material.Arctangent2", Y=y, X=x)

    def normalize(self, x):
        return self.op("Material.Normalize", VectorInput=x)

    def desaturation(self, x, fraction):
        return self.op("Material.Desaturation", "DesaturationProperties", {}, Input=x,
                       Fraction=fraction)

    def black_body(self, temperature):
        return self.op("Material.BlackBody", Temp=temperature)

    def sphere_mask(self, a, b, radius, hardness):
        return self.op("Material.SphereMask", A=a, B=b, Radius=radius, Hardness=hardness)

    def depth_fade(self, opacity, distance):
        return self.op("Material.DepthFade", InOpacity=opacity, FadeDistance=distance)

    def scene_color(self, offset_fraction):
        node = self.add("Material.SceneColor", "SceneColorProperties",
                        {"inputMode": "OffsetFraction"})
        self.link(offset_fraction, node, "Input")
        return node["RGB"]

    def rotate_about_axis(self, axis, angle, pivot, position):
        return self.op("Material.RotateAboutAxis", "RotateAboutAxisProperties", {"period": 1.0},
                       NormalizedRotationAxis=axis, RotationAngle=angle, PivotPoint=pivot,
                       Position=position)

    def rotator(self, coordinate, speed):
        return self.op("Material.Rotator", "RotatorProperties", {"speed": speed},
                       Coordinate=coordinate)

    def bump_offset(self, coordinate, height, ratio):
        return self.op("Material.BumpOffset", "BumpOffsetProperties", {"referencePlane": 0.5},
                       Coordinate=coordinate, Height=height, HeightRatioInput=ratio)

    def vector_noise(self, position, function, quality=1):
        return self.op("Material.VectorNoise", "VectorNoiseProperties",
                       {"noiseFunction": function, "quality": quality}, Position=position)

    def custom(self, description, code, output_type, **inputs):
        """Custom Hlsl 노드다. 입력 이름이 핀 키이자 HLSL 인자 이름이다."""
        value = {"code": code, "outputType": output_type, "description": description,
                 "inputs": [{"inputName": name} for name in inputs]}
        return self.op("Material.CustomHlsl", "CustomHlslProperties", value, **inputs)

    # 입력
    def time(self):
        return self.op("Material.Time", "TimeProperties", {})

    def uv(self, u_tiling=1.0, v_tiling=1.0):
        return self.op("Material.TextureCoordinate", "TextureCoordinateProperties",
                       {"uTiling": u_tiling, "vTiling": v_tiling})

    def local_position(self):
        return self.add("Material.LocalPosition", "LocalPositionProperties", {})["XYZ"]

    def world_position(self):
        return self.add("Material.WorldPosition", "WorldPositionProperties", {})["XYZ"]

    def vertex_normal(self):
        return self.op("Material.VertexNormal")

    def object_position(self):
        return self.op("Material.ObjectPosition", "ObjectPositionProperties", {})

    def camera_vector(self):
        return self.op("Material.CameraVector")

    def transform_vector(self, value, source, destination):
        """UE Transform 노드(TransformVector)다. source·destination은 VectorTransformSource·
        VectorTransformDestination 이름(Tangent·Local·World·View·Camera)이다."""
        return self.op("Material.TransformVector", "TransformVectorProperties",
                       {"transformSourceType": source, "transformType": destination}, Input=value)

    def tangent_output(self, value):
        node = self.add("Material.TangentOutput")
        self.link(value, node, "Input")

    def reflection_vector(self):
        return self.op("Material.ReflectionVector", "ReflectionVectorProperties", {})

    def two_sided_sign(self):
        return self.op("Material.TwoSidedSign")

    def fresnel(self, exponent, base_reflect):
        return self.op("Material.Fresnel", ExponentIn=exponent, BaseReflectFractionIn=base_reflect)

    def panner(self, coordinate, speed):
        return self.op("Material.Panner", "PannerProperties", {}, Coordinate=coordinate,
                       Speed=speed)

    def noise(self, position, function, scale, levels=1, turbulence=False, out_min=0.0,
              out_max=1.0, quality=1):
        value = {"scale": scale, "quality": quality, "noiseFunction": function,
                 "turbulence": turbulence, "levels": levels, "outputMin": out_min,
                 "outputMax": out_max}
        return self.op("Material.Noise", "NoiseProperties", value, Position=position)

    def texture(self, texture_name, coordinates, sampler_type="Color", texture_class="Texture2D"):
        value = {"texture": {"assetId": asset_id(texture_name), "expectedClass": texture_class},
                 "samplerType": sampler_type, "samplerSource": "FromTextureAsset"}
        node = self.add("Material.TextureSample", "TextureSampleProperties", value)
        if coordinates is not None:
            self.link(coordinates, node, "Coordinates")
        return node

    def scalar_param(self, name, default):
        value = {"parameterName": name, "parameterId": param_id(self.name, name),
                 "defaultValue": float(default)}
        return self.op("Material.ScalarParameter", "ScalarParameterProperties", value)

    def vector_param(self, name, rgb):
        value = {"parameterName": name, "parameterId": param_id(self.name, name),
                 "defaultValue": {"r": rgb[0], "g": rgb[1], "b": rgb[2], "a": 1.0}}
        return self.add("Material.VectorParameter", "VectorParameterProperties", value)["RGB"]

    # 표면·출력
    def surface(self, shading_model, profile=None, **inputs):
        value = {"shadingModelOverride": shading_model}
        if profile is not None:
            value["subsurfaceProfile"] = {"assetId": profile, "expectedClass": "SubsurfaceProfile"}
        node = self.add("Material.SurfaceFromShadingModel", "SurfaceFromShadingModelProperties",
                        value)
        for pin, source in inputs.items():
            self.link(source, node, pin)
        self.link(node, self.output, "Surface")
        return node

    def toon_surface(self, profile, **inputs):
        node = self.add("Material.SurfaceToon", "SurfaceToonProperties",
                        {"toonProfile": {"assetId": asset_id(profile),
                                         "expectedClass": "ToonProfile"}})
        for pin, source in inputs.items():
            self.link(source, node, pin)
        self.link(node, self.output, "Surface")
        return node

    def out(self, **inputs):
        for pin, source in inputs.items():
            self.link(source, self.output, pin)

    def document(self, comment, properties):
        props = {"usage.vertexInputs": "StaticMesh"}
        props.update(properties)
        doc = {
            "format": "rocks.material-source", "formatVersion": 1, "properties": props,
            "graph": {
                "format": "rocks.graph-document", "formatVersion": 1, "domain": "Material",
                "documentFormatVersion": 1, "mainGraph": self.graph_id,
                "graphs": [{"id": self.graph_id, "role": "Main", "nodes": self.nodes,
                            "edges": self.edges, "comments": [], "bookmarks": []}],
            },
        }
        return "// " + comment + "\n" + json.dumps(doc, indent=2, ensure_ascii=False) + "\n"


def param_id(material, name):
    return guid(material, "param", name)


# ---------------------------------------------------------------------------
# 머티리얼 정의(20.4절 표)
# ---------------------------------------------------------------------------

LIGHT_TRANSLUCENCY = {"traits.blendMode": "Translucent",
                      "traits.translucency.lightingMode": "SurfacePerPixelLighting"}


def m_standard(g):
    g.surface("DefaultLit",
              BaseColor=g.vector_param("BaseColor", (0.5, 0.5, 0.5)),
              Metallic=g.scalar_param("Metallic", 0.0),
              Roughness=g.scalar_param("Roughness", 0.5),
              Specular=g.scalar_param("Specular", 0.5))
    return ("Showcase parent: DefaultLit with BaseColor, Metallic, Roughness and Specular "
            "parameters (row 1 instances and the pedestals).", {})


def m_label(g):
    # 칸 UV = 판 UV × (1/열, 1/행) + (LabelColumn/열, LabelRow/행).
    cell = g.mul(g.uv(), (1.0 / LABEL_COLUMNS, 1.0 / LABEL_ROWS))
    offset = g.append(g.div(g.scalar_param("LabelColumn", 0.0), float(LABEL_COLUMNS)),
                      g.div(g.scalar_param("LabelRow", 0.0), float(LABEL_ROWS)))
    masks = g.texture("T_ShowcaseLabels", g.add_(cell, offset), "LinearColor")
    title, shadow, subtitle = masks["R"], masks["G"], masks["B"]
    # 판 → 그림자 → 부제 → 제목 순으로 덮는다(그림자는 판보다 어두운 검정 번짐).
    color = g.lerp((0.035, 0.038, 0.045), (0.0, 0.0, 0.0), shadow)
    color = g.lerp(color, (0.6, 0.64, 0.68), subtitle)
    color = g.lerp(color, (0.95, 0.95, 0.92), title)
    glow = g.add_(g.mul(title, 0.6), g.mul(subtitle, 0.25))
    g.surface("DefaultLit",
              BaseColor=color,
              Roughness=0.6,
              EmissiveColor=g.mul(glow, (1.0, 1.0, 0.97)))
    return ("Showcase label plaque: reads cell (LabelColumn, LabelRow) of T_ShowcaseLabels "
            "(R title, G drop shadow, B subtitle); slate plate, shadowed light text.", {})


def pattern_fade(g, coords, detail, channels=None):
    """먼 곳 무늬 거르기 비율(20.15절)이다: 0은 무늬 그대로, 1은 평균.

    coords는 무늬 좌표(한 주기 = 1)이고, channels가 "rg"면 2D 좌표의 두 성분 중 큰 폭을 쓴다.
    """
    width = g.add_(g.abs_(g.ddx(coords)), g.abs_(g.ddy(coords)))
    if channels == "rg":
        width = g.max_(g.mask(width, "r"), g.mask(width, "g"))
    return g.smoothstep(PATTERN_FADE_START, PATTERN_FADE_END, g.mul(width, detail))


def band_limit(g, pattern, mean, fade):
    """무늬 값을 fade만큼 한 주기 평균 쪽으로 옮긴다(20.15절)."""
    return g.lerp(pattern, mean, fade)


def m_floor(g):
    # 월드 XY 100 cm 격자(T_ShowcaseFloor — 한 장이 2 × 2칸, 밉맵으로 먼 곳이 부드럽다)다. 선은 A
    # mask로 더 매끈하다(roughness 0.4, 칸은 0.7).
    uv = g.div(g.mask(g.world_position(), "rg"), FLOOR_CELL_CM * FLOOR_TEXTURE_CELLS)
    floor = g.texture("T_ShowcaseFloor", uv)
    g.surface("DefaultLit",
              BaseColor=floor["RGB"],
              Roughness=g.lerp(0.7, 0.4, floor["A"]),
              Specular=0.4)
    return "Showcase floor: 100 cm grid texture (mipmapped) mapped by world position.", {}


def m_tunnel(g):
    # 어두운 콘크리트(albedo 약 0.035)에 발광 띠 사이 가운데마다 이음 줄이고, 천장(아래를 보는 면)
    # 가운데 TUNNEL_LAMP_SPACING_CM마다 따뜻한 발광 띠다(월드 X·Y로 잰다).
    p = g.world_position()
    x = g.mask(p, "r")
    phase = g.frac(g.div(x, TUNNEL_LAMP_SPACING_CM))
    grain = g.noise(p, "GradientALU", 0.02, levels=3)
    joint = g.one_minus(g.smoothstep(0.004, 0.008, g.abs_(g.sub(phase, 0.5))))
    concrete = g.mul(g.mul((0.035, 0.034, 0.032), g.lerp(0.7, 1.2, grain)),
                     g.lerp(1.0, 0.45, joint))
    ceiling = g.step(0.5, g.mul(g.mask(g.vertex_normal(), "b"), -1.0))
    along = g.one_minus(g.step(TUNNEL_LAMP_LENGTH_CM / TUNNEL_LAMP_SPACING_CM, phase))
    across = g.one_minus(g.step(TUNNEL_LAMP_HALF_WIDTH_CM, g.abs_(g.mask(p, "g"))))
    lamp = g.mul(g.mul(ceiling, along), across)
    g.surface("DefaultLit",
              BaseColor=concrete,
              Roughness=0.9,
              Specular=0.2,
              EmissiveColor=g.mul(lamp, TUNNEL_LAMP_COLOR))
    return ("Showcase intro tunnel: dark concrete with joints and warm ceiling lamp strips every "
            "300 cm (world position).", {})


def m_car_paint(g):
    flakes = g.noise(g.local_position(), "VoronoiALU", 1.2, quality=1)
    sparkle = g.power(g.one_minus(flakes), 8.0)
    g.surface("ClearCoat",
              BaseColor=g.lerp((0.32, 0.015, 0.03), (0.9, 0.25, 0.2), sparkle),
              Metallic=0.65,
              Roughness=g.lerp(0.45, 0.2, sparkle),
              ClearCoat=1.0,
              ClearCoatRoughness=0.04)
    return "ClearCoat car paint: Voronoi metal flakes under a smooth clear coat.", {}


def m_jade(g):
    g.surface("Subsurface",
              BaseColor=(0.08, 0.38, 0.2),
              Roughness=0.22,
              SubSurfaceColor=(0.25, 0.85, 0.45),
              Opacity=0.7)
    return "Subsurface jade: green scattering through a glossy surface.", {}


def m_skin(g):
    g.surface("SubsurfaceProfile", profile=SKIN_PROFILE_ID,
              BaseColor=(0.78, 0.52, 0.42),
              Roughness=0.45,
              Opacity=1.0)
    return "SubsurfaceProfile skin with SP_SkinDefault (screen-space diffusion).", {}


def m_velvet(g):
    g.surface("Cloth",
              BaseColor=(0.22, 0.01, 0.06),
              Roughness=0.85,
              SubSurfaceColor=(0.55, 0.2, 0.32),
              ClearCoat=0.8)
    return "Cloth velvet: fuzz color on the rim (SubSurfaceColor = fuzz, ClearCoat = cloth).", {}


def m_leaf(g):
    phase = g.mul(g.mask(g.uv(), "g"), 24.0)
    veins = band_limit(g, g.abs_(g.sin(phase)), ABS_SINE_MEAN,
                       pattern_fade(g, phase, ABS_SINE_DETAIL))
    g.surface("TwoSidedFoliage",
              BaseColor=g.lerp((0.08, 0.3, 0.03), (0.2, 0.45, 0.06), veins),
              Roughness=0.55,
              SubSurfaceColor=(0.45, 0.75, 0.1),
              Opacity=0.8)
    return ("TwoSidedFoliage leaf: light passes through to the back side.",
            {"traits.twoSided": True})


def m_neon(g):
    pulse = g.add_(6.0, g.mul(g.sin(g.mul(g.time(), 0.5)), 2.0))
    g.surface("Unlit", EmissiveColor=g.mul((0.1, 0.55, 1.0), pulse))
    return "Unlit neon: HDR emissive pulsing over Time (blooms).", {}


def m_glass(g):
    edge = g.fresnel(4.0, 0.04)
    # 맑은 유리: diffuse는 0 근처, 모습은 반사(Specular·Fresnel)로 낸다.
    g.surface("DefaultLit",
              BaseColor=(0.02, 0.025, 0.03),
              Metallic=0.0,
              Roughness=0.04,
              Specular=0.5,
              Opacity=g.lerp(0.12, 0.6, edge))
    g.out(Refraction=(1.5, 0.0, 0.0))
    props = dict(LIGHT_TRANSLUCENCY)
    props.update({"traits.usesDistortion": True, "traits.refractionMethod": "IndexOfRefraction"})
    return "Lit translucent glass: Fresnel opacity and refraction (IOR 1.5).", props


def m_tinted_glass(g):
    g.surface("Unlit", EmissiveColor=g.lerp((1.0, 0.5, 0.15), (1.0, 0.92, 0.75), g.fresnel(3.0, 0.0)))
    return "Modulate tinted glass: multiplies the scene behind it.", {
        "traits.blendMode": "Modulate"}


def m_hologram(g):
    rim = g.fresnel(2.5, 0.0)
    phase = g.sub(g.div(g.mask(g.world_position(), "b"), 6.0), g.mul(g.time(), 0.4))
    scan = band_limit(g, g.smoothstep(0.4, 0.5, g.frac(phase)), HOLOGRAM_SCAN_MEAN,
                      pattern_fade(g, phase, BAND_DETAIL))
    glow = g.add_(g.mul(rim, 3.0), g.mul(scan, 0.6))
    g.surface("Unlit", EmissiveColor=g.mul((0.1, 0.8, 1.0), glow))
    return "Additive hologram: Fresnel rim and moving scan lines (world Z, Time).", {
        "traits.blendMode": "Additive"}


def m_perforated(g):
    holes = g.distance(g.frac(g.uv(24.0, 12.0)), (0.5, 0.5))
    g.surface("DefaultLit",
              BaseColor=(0.75, 0.75, 0.77),
              Metallic=1.0,
              Roughness=0.35)
    g.out(OpacityMask=g.mul(holes, 2.2))
    return "Masked two-sided perforated metal: holes from UV distance.", {
        "traits.blendMode": "Masked", "traits.twoSided": True}


def m_dissolve(g):
    n = g.noise(g.local_position(), "GradientALU", 0.04, levels=3, out_min=0.0, out_max=1.0)
    threshold = g.add_(0.5, g.mul(g.sin(g.mul(g.time(), 0.12)), 0.48))
    above = g.sub(n, threshold)
    edge = g.one_minus(g.saturate(g.div(above, 0.06)))
    g.surface("DefaultLit",
              BaseColor=(0.2, 0.21, 0.25),
              Metallic=0.8,
              Roughness=0.3,
              EmissiveColor=g.mul(edge, (12.0, 3.5, 0.6)))
    g.out(OpacityMask=g.add_(above, 0.3333))
    return "Masked dissolve: noise threshold over Time with a glowing edge.", {
        "traits.blendMode": "Masked", "traits.twoSided": True}


def m_smoke(g):
    drift = g.add_(g.local_position(), g.mul(g.time(), (0.0, 0.0, -6.0)))
    puff = g.noise(drift, "GradientALU", 0.03, levels=4, turbulence=True, out_min=0.0,
                   out_max=1.0)
    soft = g.one_minus(g.fresnel(1.5, 0.0))
    # DepthFade(25 cm)로 받침대·바닥과 만나는 곳을 부드럽게 지운다(반투명 패스 scene depth 공급).
    g.surface("Unlit",
              EmissiveColor=g.mul(puff, (0.55, 0.58, 0.62)),
              Opacity=g.depth_fade(g.saturate(g.mul(g.mul(puff, soft), 1.6)), 25.0))
    return ("Translucent smoke: turbulent noise drifting over Time, soft Fresnel edge, "
            "DepthFade 25 cm."), {"traits.blendMode": "Translucent"}


def m_marble(g):
    p = g.local_position()
    turb = g.noise(p, "GradientTex", 0.02, levels=4, turbulence=True, out_min=0.0, out_max=1.0)
    veins = g.power(g.abs_(g.sin(g.add_(g.mul(g.mask(p, "r"), 0.015), g.mul(turb, 1.8)))), 0.25)
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.12, 0.15, 0.13), (0.86, 0.86, 0.83), veins),
              Roughness=0.18,
              Specular=0.6)
    return "Marble: turbulent GradientTex noise bending sine veins.", {}


def m_lava(g):
    flow = g.add_(g.local_position(), g.mul(g.time(), (0.0, 0.0, 2.0)))
    cells = g.noise(flow, "VoronoiALU", 0.06, quality=2)
    heat = g.power(g.saturate(g.mul(cells, 1.6)), 4.0)
    g.surface("DefaultLit",
              BaseColor=(0.04, 0.03, 0.025),
              Roughness=0.9,
              EmissiveColor=g.mul(heat, (30.0, 6.0, 0.8)))
    return "Lava: Voronoi cells drifting over Time, emissive cracks.", {}


def m_tiles(g):
    uv = g.uv(4.0, 2.0)
    g.surface("DefaultLit",
              BaseColor=g.texture("T_ShowcaseTiles", uv)["RGB"],
              Roughness=0.5,
              Normal=g.texture("T_ShowcaseTilesN", uv, "Normal")["RGB"])
    return "Tiles: albedo and normal map textures (generated) tiled 4 x 2.", {}


def m_wood(g):
    p = g.local_position()
    grain = g.noise(p, "GradientALU", 0.08, levels=2, out_min=0.0, out_max=1.0)
    rings = g.frac(g.add_(g.mul(g.length(g.mask(p, "rg")), 0.12), g.mul(grain, 0.6)))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.56, 0.36, 0.18), (0.27, 0.14, 0.06), g.power(rings, 3.0)),
              Roughness=g.lerp(0.45, 0.65, rings))
    return "Wood: concentric rings from local position with noise grain.", {}


def m_wobble(g):
    p = g.local_position()
    wave = g.sin(g.add_(g.mul(g.mask(p, "b"), 0.02), g.mul(g.time(), 0.5)))
    g.surface("DefaultLit",
              BaseColor=(0.35, 0.12, 0.6),
              Roughness=0.3)
    g.out(WorldPositionOffset=g.mul(g.vertex_normal(), g.mul(wave, 5.0)))
    return "World position offset: the surface breathes along the normal over Time.", {}


def m_stripes(g):
    moving = g.panner(g.uv(8.0, 1.0), (0.25, 0.0))
    band = g.smoothstep(0.45, 0.55, g.frac(g.mask(moving, "r")))
    band = band_limit(g, band, HALF_BAND_MEAN, pattern_fade(g, g.mask(moving, "r"), BAND_DETAIL))
    g.surface("DefaultLit",
              BaseColor=(0.05, 0.05, 0.06),
              Roughness=0.4,
              EmissiveColor=g.lerp((0.0, 0.0, 0.0), (4.0, 0.4, 2.5), band))
    return "Panner: emissive stripes scrolling along U over Time.", {}


def hue_wheel(g, phase):
    """phase(스칼라)에서 무지개 색(0.5 + 0.5 cos 2π(phase + (0, 1/3, 2/3)))을 만든다."""
    return g.add_(g.mul(g.cos(g.add_(phase, (0.0, 0.33, 0.67))), 0.5), 0.5)


def m_pearl(g):
    fres = g.fresnel(3.0, 0.0)
    sheen = hue_wheel(g, g.mul(fres, 1.5))
    g.surface("ClearCoat",
              BaseColor=g.lerp((0.93, 0.9, 0.86), sheen, g.mul(fres, 0.7)),
              Metallic=0.25,
              Roughness=0.28,
              ClearCoat=1.0,
              ClearCoatRoughness=0.06)
    return "ClearCoat pearl: Fresnel-driven rainbow sheen (Cosine hue wheel).", {}


def m_wax(g):
    g.surface("SubsurfaceProfile", profile=TRANSMISSION_PROFILE_ID,
              BaseColor=(0.9, 0.72, 0.42),
              Roughness=0.35,
              Opacity=1.0)
    return "SubsurfaceProfile candle wax with SP_Transmission (thin-part transmission).", {}


def m_carbon_fiber(g):
    uv = g.uv(24.0, 12.0)
    cell = g.floor(uv)
    # 칸마다 씨실·날실을 번갈아(바둑 parity 0 또는 1) 짠다.
    parity = g.mul(g.frac(g.mul(g.add_(g.mask(cell, "r"), g.mask(cell, "g")), 0.5)), 2.0)
    f = g.frac(uv)
    along_u = g.abs_(g.sin(g.mul(g.mask(f, "g"), 3.0)))
    along_v = g.abs_(g.sin(g.mul(g.mask(f, "r"), 3.0)))
    weave = g.lerp(along_u, along_v, parity)
    weave = band_limit(g, weave, ABS_SINE_MEAN, pattern_fade(g, uv, CARBON_WEAVE_DETAIL, "rg"))
    g.surface("ClearCoat",
              BaseColor=g.lerp((0.008, 0.008, 0.01), (0.08, 0.085, 0.09), weave),
              Metallic=0.4,
              Roughness=g.lerp(0.55, 0.3, weave),
              ClearCoat=1.0,
              ClearCoatRoughness=0.03)
    return "ClearCoat carbon fiber: woven checker of strands under a glossy coat.", {}


REFRACTION_IOR = {"traits.usesDistortion": True, "traits.refractionMethod": "IndexOfRefraction"}


def m_water(g):
    t = g.time()
    uv = g.uv()
    u, v = g.mask(uv, "r"), g.mask(uv, "g")
    # 물결 두 겹(Sine)의 기울기로 접선 공간 법선을 만든다.
    nx = g.add_(g.mul(g.sin(g.add_(g.mul(u, 7.0), g.mul(t, 0.25))), 0.12),
                g.mul(g.sin(g.sub(g.mul(v, 11.0), g.mul(t, 0.3))), 0.06))
    ny = g.add_(g.mul(g.sin(g.add_(g.mul(v, 6.0), g.mul(t, 0.2))), 0.12),
                g.mul(g.sin(g.add_(g.mul(u, 9.0), g.mul(t, 0.35))), 0.06))
    edge = g.fresnel(5.0, 0.02)
    g.surface("DefaultLit",
              BaseColor=(0.03, 0.16, 0.2),
              Roughness=0.03,
              Specular=0.5,
              Normal=g.normalize(g.append(g.append(nx, ny), 1.0)),
              Opacity=g.lerp(0.25, 0.75, edge))
    g.out(Refraction=(1.33, 0.0, 0.0))
    props = dict(LIGHT_TRANSLUCENCY)
    props.update(REFRACTION_IOR)
    return "Lit translucent water: rippling normal over Time bends the refraction (IOR 1.33).", props


# 간유리(M_Frosted)의 SceneColor 표본 자리(화면 비율 오프셋)와 noise 흔들림 폭이다.
FROSTED_TAPS = [(0.012, 0.0), (-0.012, 0.0), (0.0, 0.012), (0.0, -0.012)]
FROSTED_JITTER = 0.016


def m_frosted(g):
    # 뒤 장면 색(SceneColor, 화면 비율 오프셋)을 대각선 네 점에서 읽어 평균한다 — 굴절 없이 흐리게
    # 비치는 간유리. 점마다 표면 noise로 흔들어 서리 낀 결을 낸다.
    p = g.local_position()
    jitter_x = g.noise(p, "GradientALU", 0.35, out_min=-1.0, out_max=1.0)
    jitter_y = g.noise(g.add_(p, (37.0, 11.0, 5.0)), "GradientALU", 0.35, out_min=-1.0,
                       out_max=1.0)
    jitter = g.mul(g.append(jitter_x, jitter_y), FROSTED_JITTER)
    total = None
    for tap in FROSTED_TAPS:
        color = g.scene_color(g.add_(jitter, tap))
        total = color if total is None else g.add_(total, color)
    blurred = g.mul(total, 1.0 / len(FROSTED_TAPS))
    rim = g.fresnel(3.0, 0.04)
    g.surface("Unlit",
              EmissiveColor=g.add_(g.mul(blurred, (0.86, 0.92, 1.0)), g.mul(rim, 0.35)),
              Opacity=1.0)
    return ("Frosted glass: SceneColor read at four jittered screen offsets and averaged "
            "(no refraction)."), {"traits.blendMode": "Translucent"}


def m_heat_haze(g):
    drift = g.add_(g.local_position(), g.mul(g.time(), (0.0, 0.0, -25.0)))
    nx = g.noise(drift, "GradientALU", 0.06, levels=2, out_min=-1.0, out_max=1.0)
    ny = g.noise(g.add_(drift, (37.0, 11.0, 5.0)), "GradientALU", 0.06, levels=2, out_min=-1.0,
                 out_max=1.0)
    rim = g.fresnel(3.0, 0.0)
    g.surface("Unlit",
              EmissiveColor=g.mul(rim, (0.6, 0.25, 0.05)),
              Opacity=g.mul(rim, 0.15))
    g.out(Refraction=g.append(g.mul(g.append(nx, ny), 0.12), 0.0))
    return ("Heat haze: noise drifting over Time pushes the scene behind it (2D offset "
            "refraction).", {"traits.blendMode": "Translucent", "traits.usesDistortion": True,
                             "traits.refractionMethod": "Offset2D"})


def m_ghost(g):
    rim = g.fresnel(2.0, 0.05)
    swirl = g.noise(g.add_(g.local_position(), g.mul(g.time(), (0.0, 0.0, 8.0))), "GradientALU",
                    0.05, levels=2)
    alpha = g.saturate(g.add_(g.mul(rim, 0.9), g.mul(swirl, 0.25)))
    g.surface("Unlit",
              EmissiveColor=g.mul(alpha, (0.8, 0.5, 1.5)),
              Opacity=alpha)
    return "AlphaComposite ghost: premultiplied rim glow with drifting noise.", {
        "traits.blendMode": "AlphaComposite"}


def m_chainlink(g):
    uv = g.uv(16.0, 8.0)
    u, v = g.mask(uv, "r"), g.mask(uv, "g")
    da = g.abs_(g.sub(g.frac(g.add_(u, v)), 0.5))
    db = g.abs_(g.sub(g.frac(g.sub(u, v)), 0.5))
    wire = g.min_(da, db)
    g.surface("DefaultLit",
              BaseColor=(0.62, 0.64, 0.66),
              Metallic=1.0,
              Roughness=0.4)
    g.out(OpacityMask=g.one_minus(g.smoothstep(0.05, 0.09, wire)))
    return "Masked chain-link fence with alpha to coverage (soft wire edges).", {
        "traits.blendMode": "Masked", "traits.twoSided": True, "traits.alphaToCoverage": True}


def m_spikes(g):
    cells = g.vector_noise(g.mul(g.local_position(), 0.07), "VoronoiALU")
    spike = g.power(g.saturate(g.sub(1.0, g.mul(g.mask(cells, "a"), 2.5))), 2.0)
    pulse = g.add_(0.75, g.mul(g.sin(g.mul(g.time(), 0.25)), 0.25))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.02, 0.05, 0.07), (0.1, 0.7, 0.9), spike),
              Metallic=0.6,
              Roughness=0.3,
              EmissiveColor=g.mul(g.power(spike, 4.0), (0.3, 2.0, 3.0)))
    g.out(WorldPositionOffset=g.mul(g.vertex_normal(), g.mul(spike, g.mul(pulse, 16.0))))
    return "World position offset spikes from Voronoi VectorNoise, pulsing over Time.", {}


def m_twist(g):
    z = g.mask(g.local_position(), "b")
    angle = g.mul(g.mul(z, 0.006), g.sin(g.mul(g.time(), 0.15)))
    phase = g.mul(g.mask(g.uv(), "r"), 12.0)
    band = band_limit(g, g.smoothstep(0.45, 0.55, g.frac(phase)), HALF_BAND_MEAN,
                      pattern_fade(g, phase, BAND_DETAIL))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.9, 0.86, 0.8), (0.8, 0.08, 0.06), band),
              Roughness=0.25)
    g.out(WorldPositionOffset=g.rotate_about_axis((0.0, 0.0, 1.0), angle, g.object_position(),
                                                  g.world_position()))
    return "RotateAboutAxis twist: height-dependent rotation over Time turns stripes to spirals.", {}


def m_cutaway(g):
    z = g.mask(g.local_position(), "b")
    cut = g.add_(10.0, g.mul(g.sin(g.mul(g.time(), 0.1)), 15.0))
    front = g.saturate(g.two_sided_sign())
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.05, 0.02, 0.01), (0.8, 0.82, 0.85), front),
              Roughness=0.35,
              EmissiveColor=g.mul(g.one_minus(front), (6.0, 1.6, 0.3)))
    g.out(OpacityMask=g.sub(cut, z))
    return "Cutaway: masked plane moving over Time, TwoSidedSign lights the inside.", {
        "traits.blendMode": "Masked", "traits.twoSided": True}


def m_scanner(g):
    lift = g.mul(g.sin(g.mul(g.time(), 0.2)), 45.0)
    center = g.add_(g.object_position(), g.append((0.0, 0.0), lift))
    band = g.sphere_mask(g.world_position(), center, 30.0, 0.85)
    uv = g.uv(24.0, 12.0)
    grid = g.smoothstep(0.9, 0.96, g.max_(g.mask(g.frac(uv), "r"), g.mask(g.frac(uv), "g")))
    grid = band_limit(g, grid, GRID_LINE_MEAN, pattern_fade(g, uv, THIN_LINE_DETAIL, "rg"))
    glow = g.add_(g.mul(band, 1.5), g.mul(g.mul(grid, band), 6.0))
    g.surface("DefaultLit",
              BaseColor=(0.05, 0.05, 0.06),
              Metallic=0.8,
              Roughness=0.35,
              EmissiveColor=g.mul(glow, (0.1, 1.0, 0.6)))
    return "SphereMask scanner: a glowing grid sphere sweeping up and down over Time.", {}


def m_cellnoise(g):
    cells = g.vector_noise(g.mul(g.local_position(), 0.06), "CellnoiseALU")
    g.surface("DefaultLit",
              BaseColor=g.mul(g.mask(cells, "rgb"), 0.85),
              Roughness=g.lerp(0.2, 0.7, g.mask(cells, "r")))
    return "Cellnoise VectorNoise: a random color per 3D cell.", {}


def m_black_body(g):
    height = g.saturate(g.add_(g.mul(g.mask(g.local_position(), "b"), 0.01), 0.5))
    temperature = g.add_(800.0, g.mul(height, 11200.0))
    # BlackBody 밝기는 (0.0004 T)^4로 커진다 — 색만 보이게 나눈다.
    brightness = g.power(g.mul(temperature, 0.0004), 4.0)
    g.surface("Unlit", EmissiveColor=g.mul(g.div(g.black_body(temperature), brightness), 0.9))
    return "BlackBody: 800 K at the bottom to 12000 K at the top (normalized brightness).", {}


def m_swirl(g):
    f = g.frac(g.add_(g.uv(2.0, 1.0), FRONT_TILE_SHIFT))
    turned = g.rotator(f, 0.15)
    stripes = g.smoothstep(0.4, 0.6, g.abs_(g.sin(g.mul(g.mask(turned, "r"), 4.0))))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.9, 0.75, 0.1), (0.05, 0.05, 0.08), stripes),
              Roughness=0.4)
    return "Rotator: stripes turning around the UV center over Time.", {}


def m_parallax(g):
    uv = g.uv(4.0, 2.0)
    height = g.texture("T_ShowcaseTilesH", uv, "LinearGrayscale")["R"]
    shifted = g.bump_offset(uv, height, 0.06)
    stone = g.desaturation(g.texture("T_ShowcaseTiles", shifted)["RGB"], 0.75)
    g.surface("DefaultLit",
              BaseColor=g.mul(stone, (0.85, 0.9, 1.0)),
              Roughness=0.55,
              Normal=g.texture("T_ShowcaseTilesN", shifted, "Normal")["RGB"])
    return "Parallax tiles: BumpOffset from a height map, Desaturation to stone.", {}


def m_triplanar(g):
    wp = g.world_position()
    weights = g.power(g.abs_(g.vertex_normal()), 4.0)
    weights = g.div(weights, g.dot(weights, (1.0, 1.0, 1.0)))
    color = None
    for plane, axis in (("gb", "r"), ("rb", "g"), ("rg", "b")):
        sample = g.texture("T_ShowcaseTiles", g.div(g.mask(wp, plane), 60.0))["RGB"]
        term = g.mul(sample, g.mask(weights, axis))
        color = term if color is None else g.add_(color, term)
    g.surface("DefaultLit",
              BaseColor=g.mul(color, (0.55, 0.9, 0.7)),
              Roughness=0.5)
    return "Triplanar: three world-aligned projections blended by the normal.", {}


def m_cubemap(g):
    env = g.texture("TC_ShowcaseStudio", g.reflection_vector(), "Color", "TextureCube")
    g.surface("DefaultLit",
              BaseColor=(0.01, 0.01, 0.01),
              Roughness=0.6,
              Specular=0.1,
              EmissiveColor=g.mul(env["RGB"], 0.9))
    return "Cubemap: a studio TextureCube read along the ReflectionVector.", {}


def m_texture_array(g):
    band = g.floor(g.mul(g.mask(g.uv(), "r"), 8.0))
    layer = g.floor(g.add_(g.mul(g.frac(g.mul(band, 0.25)), 4.0), 0.5))
    coords = g.append(g.uv(8.0, 4.0), layer)
    layers = g.texture("TA_ShowcaseLayers", coords, "Color", "Texture2DArray")
    g.surface("DefaultLit", BaseColor=layers["RGB"], Roughness=0.45)
    return "Texture2DArray: each vertical band reads one of four layers.", {}


def m_volume(g):
    coords = g.add_(g.add_(g.mul(g.local_position(), 0.012), 0.5),
                    g.mul(g.time(), (0.0, 0.0, 0.02)))
    volume = g.texture("TV_ShowcaseGyroid", coords, "Color", "VolumeTexture")
    g.surface("DefaultLit",
              BaseColor=volume["RGB"],
              Roughness=0.35,
              EmissiveColor=g.mul(volume["RGB"], 0.6))
    return "Volume texture: 64^3 gyroid shells sampled by local position, drifting over Time.", {}


MANDELBROT_HLSL = """float2 seed = (frac(UV) - float2(0.5, 0.5)) * float2(3.0, 3.0) + float2(-0.6, 0.0);
float2 z = float2(0.0, 0.0);
float n = 0.0;
[loop]
for (int i = 0; i < 48; ++i)
{
    z = float2(z.x * z.x - z.y * z.y, 2.0 * z.x * z.y) + seed;
    if (dot(z, z) > 16.0)
    {
        break;
    }
    n += 1.0;
}
float t = n / 48.0;
return (0.5 + 0.5 * cos(6.28318 * (sqrt(t) * 1.6 + float3(0.0, 0.33, 0.67)))) * step(t, 0.999);"""


def m_custom_hlsl(g):
    fractal = g.custom("Mandelbrot", MANDELBROT_HLSL, "Float3", UV=g.add_(g.uv(2.0, 1.0), FRONT_TILE_SHIFT))
    g.surface("DefaultLit",
              BaseColor=g.mul(fractal, 0.5),
              Roughness=0.3,
              EmissiveColor=g.mul(fractal, 0.8))
    return "Custom HLSL: a Mandelbrot set computed in the node's own loop.", {}


def m_soap_bubble(g):
    fres = g.fresnel(2.0, 0.02)
    swirl = g.noise(g.add_(g.local_position(), g.mul(g.time(), (0.0, 0.0, 3.0))), "GradientALU",
                    0.04, levels=2)
    film = hue_wheel(g, g.add_(g.mul(fres, 2.0), g.mul(swirl, 0.8)))
    g.surface("DefaultLit",
              BaseColor=g.mul(film, 0.6),
              Roughness=0.02,
              Specular=0.8,
              EmissiveColor=g.mul(film, g.mul(fres, 0.8)),
              Opacity=g.add_(0.06, g.mul(fres, 0.55)))
    return "Soap bubble: thin-film rainbow from Fresnel and noise, lit translucent.", dict(
        LIGHT_TRANSLUCENCY)


# ---------------------------------------------------------------------------
# 갤러리 12줄 확장(20.13절 — SC13): 줄 7–12
# ---------------------------------------------------------------------------

# 스타일 줄(줄 10)의 고정 광원 방향이다(카메라 쪽 왼쪽 위 — 장면 해와 무관하게 같은 그림).
NPR_LIGHT = tuple(c / math.sqrt(0.6 ** 2 + 0.35 ** 2 + 0.72 ** 2) for c in (-0.6, -0.35, 0.72))


def npr_lambert(g):
    """정점 법선과 NPR_LIGHT의 N·L을 0..1로 편다(half Lambert)."""
    return g.saturate(g.add_(g.mul(g.dot(g.vertex_normal(), NPR_LIGHT), 0.5), 0.5))


# 줄 7: 금속 마감.
def m_brushed_steel(g):
    uv = g.uv()
    streak = g.append(g.append(g.mul(g.mask(uv, "r"), 6.0), g.mul(g.mask(uv, "g"), 900.0)), 0.0)
    lines = g.noise(streak, "GradientALU", 1.0, levels=2)
    lines = band_limit(g, lines, NOISE_MEAN, pattern_fade(g, g.mask(streak, "g"), NOISE_STREAK_DETAIL))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.5, 0.51, 0.52), (0.66, 0.67, 0.68), lines),
              Metallic=1.0,
              Roughness=g.lerp(0.22, 0.42, lines))
    return "Brushed steel: noise stretched along V gives fine streaks in color and roughness.", {}


def m_hammered_copper(g):
    cells = g.vector_noise(g.mul(g.local_position(), 0.06), "VoronoiALU")
    ridge = g.saturate(g.mul(g.mask(cells, "a"), 1.4))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.5, 0.22, 0.1), (0.95, 0.6, 0.45), ridge),
              Metallic=1.0,
              Roughness=g.lerp(0.45, 0.18, ridge))
    return "Hammered copper: Voronoi VectorNoise distance shades the dents and polishes ridges.", {}


def m_rusted_iron(g):
    p = g.local_position()
    rust = g.smoothstep(0.45, 0.62, g.noise(p, "GradientALU", 0.025, levels=4))
    fleck = g.noise(p, "GradientALU", 0.15, levels=2)
    rust_color = g.lerp((0.25, 0.07, 0.02), (0.55, 0.22, 0.06), fleck)
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.52, 0.53, 0.55), rust_color, rust),
              Metallic=g.one_minus(rust),
              Roughness=g.lerp(0.3, 0.92, rust))
    return "Rusted iron: a noise mask blends bare metal into rough dielectric rust.", {}


def m_patina_bronze(g):
    patina = g.smoothstep(0.52, 0.68, g.noise(g.local_position(), "GradientALU", 0.04, levels=3))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.78, 0.52, 0.26), (0.22, 0.55, 0.45), patina),
              Metallic=g.one_minus(patina),
              Roughness=g.lerp(0.3, 0.8, patina))
    return "Patina bronze: verdigris spreads over polished bronze through a noise mask.", {}


def m_titanium(g):
    film = hue_wheel(g, g.add_(g.mul(g.fresnel(2.0, 0.0), 0.9), 0.55))
    g.surface("DefaultLit",
              BaseColor=g.lerp(film, (0.62, 0.62, 0.64), 0.15),
              Metallic=1.0,
              Roughness=0.22)
    return "Anodized titanium: the oxide film hue shifts with the view angle (Fresnel).", {}


def m_gold_leaf(g):
    leaf = g.smoothstep(0.42, 0.46, g.noise(g.local_position(), "GradientALU", 0.05, levels=3))
    g.surface("ClearCoat",
              BaseColor=g.lerp((0.12, 0.01, 0.012), (1.0, 0.77, 0.34), leaf),
              Metallic=leaf,
              Roughness=g.lerp(0.35, 0.18, leaf),
              ClearCoat=1.0,
              ClearCoatRoughness=0.04)
    return "Gold leaf: torn gold flakes over red lacquer under a clear coat.", {}


def m_damascus(g):
    p = g.local_position()
    warp = g.noise(p, "GradientALU", 0.02, levels=3, out_min=-1.0, out_max=1.0)
    bands = g.abs_(g.sin(g.add_(g.mul(g.mask(p, "b"), 0.12), g.mul(warp, 3.0))))
    layer = g.smoothstep(0.3, 0.7, bands)
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.22, 0.22, 0.23), (0.7, 0.7, 0.72), layer),
              Metallic=1.0,
              Roughness=g.lerp(0.4, 0.22, layer))
    return "Damascus steel: layered bands bent by noise.", {}


def m_galvanized(g):
    cells = g.vector_noise(g.mul(g.local_position(), 0.05), "CellnoiseALU")
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.45, 0.47, 0.5), (0.78, 0.8, 0.82), g.mask(cells, "r")),
              Metallic=1.0,
              Roughness=g.lerp(0.12, 0.5, g.mask(cells, "g")))
    return "Galvanized zinc: Cellnoise crystals with their own brightness and roughness.", {}


# 줄 8: 자연·유기.
def m_moss_stone(g):
    p = g.local_position()
    stone = g.lerp((0.22, 0.22, 0.21), (0.48, 0.47, 0.44),
                   g.noise(p, "GradientALU", 0.05, levels=4))
    up = g.mask(g.vertex_normal(), "b")
    jitter = g.mul(g.sub(g.noise(p, "GradientALU", 0.12, levels=2), 0.5), 0.6)
    moss = g.smoothstep(0.15, 0.45, g.add_(up, jitter))
    g.surface("DefaultLit",
              BaseColor=g.lerp(stone, (0.12, 0.28, 0.04), moss),
              Roughness=g.lerp(0.75, 0.98, moss),
              Specular=g.lerp(0.4, 0.2, moss))
    return "Moss stone: moss grows where the vertex normal faces up (with a noise edge).", {}


def m_sand(g):
    p = g.local_position()
    arg = g.add_(g.mul(g.mask(p, "r"), 0.03), g.mul(g.noise(p, "GradientALU", 0.03, levels=2), 0.7))
    ripple = g.sin(arg)
    grain = g.noise(p, "GradientALU", 0.9)
    tone = g.mul(g.lerp(0.85, 1.0, g.add_(g.mul(ripple, 0.5), 0.5)), g.lerp(0.92, 1.05, grain))
    g.surface("DefaultLit",
              BaseColor=g.mul((0.78, 0.62, 0.4), tone),
              Roughness=0.95,
              Specular=0.3,
              Normal=g.normalize(g.append(g.append(g.mul(g.cos(arg), 0.35), 0.0), 1.0)))
    return "Sand: wind ripples (Sine slope as the normal) with fine grain noise.", {}


def m_snow(g):
    glint = g.power(g.noise(g.local_position(), "GradientALU", 1.2), 24.0)
    g.surface("Subsurface",
              BaseColor=(0.9, 0.92, 0.96),
              Roughness=0.55,
              SubSurfaceColor=(0.55, 0.72, 0.95),
              Opacity=0.7,
              EmissiveColor=g.mul(glint, (3.0, 3.2, 3.6)))
    return "Snow: blue subsurface scattering with sparse emissive glints.", {}


def m_ice(g):
    crack = g.abs_(g.sub(g.noise(g.local_position(), "GradientALU", 0.04, levels=2), 0.5))
    cracks = g.one_minus(g.smoothstep(0.0, 0.03, crack))
    edge = g.fresnel(4.0, 0.04)
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.7, 0.86, 1.0), (0.95, 0.98, 1.0), cracks),
              Roughness=g.lerp(0.05, 0.3, cracks),
              Specular=0.5,
              Opacity=g.saturate(g.add_(g.lerp(0.2, 0.65, edge), g.mul(cracks, 0.4))))
    g.out(Refraction=(1.31, 0.0, 0.0))
    props = dict(LIGHT_TRANSLUCENCY)
    props.update(REFRACTION_IOR)
    return "Ice: lit translucent refraction (IOR 1.31) with white noise cracks.", props


def m_honey(g):
    edge = g.fresnel(4.0, 0.04)
    g.surface("DefaultLit",
              BaseColor=(1.0, 0.55, 0.06),
              Roughness=0.04,
              Specular=0.5,
              EmissiveColor=(0.25, 0.09, 0.0),
              Opacity=g.lerp(0.55, 0.85, edge))
    g.out(Refraction=(1.5, 0.0, 0.0))
    props = dict(LIGHT_TRANSLUCENCY)
    props.update(REFRACTION_IOR)
    return "Honey: dense amber refraction (IOR 1.5) with a warm inner glow.", props


def m_leather(g):
    grain = g.saturate(g.mul(g.mask(g.vector_noise(g.mul(g.local_position(), 0.2), "VoronoiALU"),
                                    "a"), 1.5))
    g.surface("ClearCoat",
              BaseColor=g.lerp((0.16, 0.07, 0.03), (0.36, 0.18, 0.08), grain),
              Roughness=g.lerp(0.7, 0.45, grain),
              ClearCoat=0.35,
              ClearCoatRoughness=0.35)
    return "Leather: Voronoi pebble grain under a thin satin coat.", {}


def m_bark(g):
    stretched = g.mul(g.local_position(), (1.0, 1.0, 0.12))
    groove = g.smoothstep(0.1, 0.6, g.noise(stretched, "GradientALU", 0.09, levels=3,
                                            turbulence=True))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.09, 0.06, 0.04), (0.36, 0.27, 0.19), groove),
              Roughness=0.92)
    return "Bark: turbulent noise stretched along the height makes vertical grooves.", {}


def m_terracotta(g):
    n = g.noise(g.local_position(), "GradientALU", 0.08, levels=3)
    g.surface("DefaultLit",
              BaseColor=g.mul((0.66, 0.3, 0.17), g.lerp(0.82, 1.05, n)),
              Roughness=0.85,
              Specular=0.3)
    return "Terracotta: rough fired clay with a low specular.", {}


# 줄 9: 직물·부드러운 표면.
def m_denim(g):
    uv = g.uv()
    phase = g.mul(g.add_(g.mask(uv, "r"), g.mask(uv, "g")), 160.0)
    twill = g.smoothstep(0.35, 0.65, g.abs_(g.sin(phase)))
    twill = band_limit(g, twill, DENIM_TWILL_MEAN, pattern_fade(g, phase, ABS_SINE_DETAIL))
    g.surface("Cloth",
              BaseColor=g.lerp((0.04, 0.07, 0.17), (0.17, 0.24, 0.42), twill),
              Roughness=0.8,
              SubSurfaceColor=(0.35, 0.42, 0.6),
              ClearCoat=0.6)
    return "Cloth denim: diagonal twill lines with a pale fuzz.", {}


def m_silk(g):
    g.surface("Cloth",
              BaseColor=(0.5, 0.03, 0.12),
              Roughness=0.3,
              SubSurfaceColor=(1.0, 0.55, 0.65),
              ClearCoat=1.0)
    return "Cloth silk: smooth fabric with a bright colored sheen.", {}


def m_knit_wool(g):
    uv = g.uv()
    vee = g.mul(g.abs_(g.sub(g.frac(g.mul(g.mask(uv, "g"), 45.0)), 0.5)), 1.2)
    knit = g.abs_(g.sin(g.add_(g.mul(g.mask(uv, "r"), 90.0), vee)))
    knit = band_limit(g, knit, ABS_SINE_MEAN,
                      pattern_fade(g, g.mul(uv, (90.0, 45.0)), ABS_SINE_DETAIL, "rg"))
    g.surface("Cloth",
              BaseColor=g.lerp((0.45, 0.36, 0.24), (0.78, 0.68, 0.52), knit),
              Roughness=0.95,
              SubSurfaceColor=(0.9, 0.85, 0.75),
              ClearCoat=0.8)
    return "Cloth knit wool: V-shaped stitches from Sine and Frac.", {}


def m_tartan(g):
    uv = g.uv(10.0, 5.0)
    fu, fv = g.frac(g.mask(uv, "r")), g.frac(g.mask(uv, "g"))

    def band(f, lo, hi, edge):
        return g.mul(g.smoothstep(lo, lo + edge, f), g.one_minus(g.smoothstep(hi, hi + edge, f)))

    wide = g.max_(band(fu, 0.55, 0.85, 0.04), band(fv, 0.55, 0.85, 0.04))
    thin = g.max_(band(fu, 0.3, 0.36, 0.02), band(fv, 0.3, 0.36, 0.02))
    cross = g.mul(band(fu, 0.55, 0.85, 0.04), band(fv, 0.55, 0.85, 0.04))
    fade = pattern_fade(g, uv, THIN_LINE_DETAIL, "rg")
    wide = band_limit(g, wide, TARTAN_WIDE_MEAN, fade)
    thin = band_limit(g, thin, TARTAN_THIN_MEAN, fade)
    cross = band_limit(g, cross, TARTAN_CROSS_MEAN, fade)
    color = g.lerp((0.04, 0.06, 0.18), (0.05, 0.25, 0.1), wide)
    color = g.lerp(color, (0.7, 0.05, 0.05), thin)
    g.surface("Cloth",
              BaseColor=g.mul(color, g.lerp(1.0, 0.7, cross)),
              Roughness=0.9,
              SubSurfaceColor=(0.5, 0.5, 0.5),
              ClearCoat=0.5)
    return "Cloth tartan: crossing wide and thin bands, darker where they overlap.", {}


def m_felt(g):
    n = g.noise(g.local_position(), "GradientALU", 0.6)
    g.surface("Cloth",
              BaseColor=g.mul((0.12, 0.38, 0.22), g.lerp(0.85, 1.1, n)),
              Roughness=1.0,
              SubSurfaceColor=(0.55, 0.85, 0.6),
              ClearCoat=0.9)
    return "Cloth felt: matte fibers with a strong soft fuzz.", {}


def m_leaf_veins(g):
    uv = g.uv()
    across = g.abs_(g.sub(g.frac(g.mul(g.mask(uv, "r"), 4.0)), 0.5))
    main = g.one_minus(g.smoothstep(0.0, 0.012, across))
    side_phase = g.frac(g.add_(g.mul(across, 3.0), g.mul(g.mask(uv, "g"), 12.0)))
    side = g.one_minus(g.smoothstep(0.0, 0.03, g.abs_(g.sub(side_phase, 0.5))))
    veins = g.max_(main, g.mul(side, 0.7))
    veins = band_limit(g, veins, LEAF_VEINS_MEAN,
                       pattern_fade(g, g.mul(uv, (4.0, 12.0)), THIN_LINE_DETAIL, "rg"))
    g.surface("TwoSidedFoliage",
              BaseColor=g.lerp((0.07, 0.26, 0.03), (0.55, 0.65, 0.18), veins),
              Roughness=0.5,
              SubSurfaceColor=(0.5, 0.8, 0.12),
              Opacity=0.85)
    return "TwoSidedFoliage leaf: main and side veins, light shining through.", {
        "traits.twoSided": True}


def m_peach(g):
    blush = g.smoothstep(0.4, 0.7, g.noise(g.local_position(), "GradientALU", 0.03, levels=2))
    g.surface("Subsurface",
              BaseColor=g.lerp((0.98, 0.62, 0.32), (0.85, 0.18, 0.12), blush),
              Roughness=0.65,
              SubSurfaceColor=(1.0, 0.45, 0.2),
              Opacity=0.6,
              EmissiveColor=g.mul(g.fresnel(3.0, 0.0), (0.18, 0.12, 0.08)))
    return "Peach: subsurface flesh, noise blush and a Fresnel fuzz.", {}


def m_onyx(g):
    p = g.local_position()
    bands = g.abs_(g.sin(g.add_(g.mul(g.mask(p, "b"), 0.05),
                                g.mul(g.noise(p, "GradientALU", 0.03, levels=3), 1.5))))
    g.surface("Subsurface",
              BaseColor=g.lerp((0.04, 0.035, 0.03), (0.95, 0.88, 0.75), g.power(bands, 3.0)),
              Roughness=0.12,
              SubSurfaceColor=(1.0, 0.75, 0.45),
              Opacity=0.5)
    return "Onyx: banded stone with warm light scattering through.", {}


# 줄 10: 스타일·NPR.
def m_toon(g):
    outline = g.smoothstep(0.55, 0.6, g.fresnel(3.0, 0.0))
    g.toon_surface("TP_ShowcaseToon",
                   BaseColor=g.lerp((1.0, 0.45, 0.2), (0.02, 0.02, 0.03), outline),
                   Roughness=0.3)
    return ("Surface Toon with TP_ShowcaseToon: the default ramps turn every light into flat steps, "
            "with a Fresnel outline.", {})


def m_gooch(g):
    color = g.lerp((0.12, 0.22, 0.7), (0.95, 0.72, 0.28), npr_lambert(g))
    highlight = g.power(g.saturate(g.dot(g.reflection_vector(), NPR_LIGHT)), 40.0)
    g.surface("Unlit", EmissiveColor=g.add_(color, highlight))
    return "Gooch: cool-to-warm technical shading by N.L with a white highlight.", {}


def m_hatching(g):
    g.toon_surface("TP_ShowcaseHatching",
                   BaseColor=(0.96, 0.93, 0.86),
                   Specular=0.0,
                   Roughness=1.0,
                   PatternUVs=g.uv(12.0, 6.0))
    return ("Surface Toon with TP_ShowcaseHatching: ink lines from a pattern texture fill the "
            "shadow.", {})


def m_halftone(g):
    radius = g.mul(g.one_minus(npr_lambert(g)), 0.62)
    uv = g.uv(48.0, 24.0)
    distance = g.distance(g.frac(uv), (0.5, 0.5))
    dots = g.one_minus(g.smoothstep(g.sub(radius, 0.04), radius, distance))
    # 먼 곳은 점이 덮는 비율(π r², 칸을 넘으면 1)로 흐린다.
    cover = g.saturate(g.mul(g.mul(radius, radius), math.pi))
    dots = band_limit(g, dots, cover, pattern_fade(g, uv, BAND_DETAIL, "rg"))
    g.surface("Unlit", EmissiveColor=g.lerp((0.98, 0.95, 0.86), (0.88, 0.12, 0.36), dots))
    return "Halftone: printed dots that grow in the shadow (N.L drives the dot size).", {}


def m_rim_light(g):
    g.surface("DefaultLit",
              BaseColor=(0.04, 0.04, 0.06),
              Roughness=0.35,
              EmissiveColor=g.mul(g.fresnel(3.0, 0.0), (0.4, 1.2, 4.0)))
    return "Rim light: a dark body with an emissive Fresnel rim.", {}


def m_matcap(g):
    r = g.reflection_vector()
    up = g.saturate(g.add_(g.mul(g.mask(r, "b"), 0.5), 0.5))
    base = g.lerp((0.12, 0.08, 0.25), (1.0, 0.82, 0.6), g.smoothstep(0.2, 0.9, up))
    highlight = g.power(g.saturate(g.dot(r, NPR_LIGHT)), 30.0)
    g.surface("Unlit", EmissiveColor=g.add_(base, g.mul(highlight, 1.5)))
    return "Matcap: a studio gradient read along the ReflectionVector (no scene lights).", {}


def m_posterize(g):
    height = g.saturate(g.add_(g.mul(g.mask(g.local_position(), "b"), 0.01), 0.5))
    band = g.div(g.floor(g.mul(height, 6.0)), 6.0)
    g.surface("DefaultLit",
              BaseColor=g.mul(hue_wheel(g, g.add_(band, 0.1)), 0.85),
              Roughness=0.35)
    return "Posterize: Floor quantizes the height into six flat color bands.", {}


def m_blueprint(g):
    uv = g.uv(32.0, 16.0)
    f = g.frac(uv)
    lines = g.max_(g.smoothstep(0.45, 0.48, g.abs_(g.sub(g.mask(f, "r"), 0.5))),
                   g.smoothstep(0.45, 0.48, g.abs_(g.sub(g.mask(f, "g"), 0.5))))
    lines = band_limit(g, lines, GRID_LINE_MEAN, pattern_fade(g, uv, THIN_LINE_DETAIL, "rg"))
    glow = g.add_(g.add_((0.04, 0.16, 0.45), g.mul(lines, (0.35, 0.55, 0.9))),
                  g.mul(g.fresnel(2.5, 0.0), (0.6, 0.85, 1.2)))
    g.surface("Unlit", EmissiveColor=glow)
    return "Blueprint: unlit grid lines and a Fresnel outline on deep blue.", {}


# 줄 11: 효과·애니메이션.
def m_force_field(g):
    p = g.local_position()
    edges = g.smoothstep(0.4, 0.55, g.mask(g.vector_noise(g.mul(p, 0.07), "VoronoiALU"), "a"))
    wave = g.smoothstep(0.7, 1.0, g.frac(g.sub(g.mul(g.mask(p, "b"), 0.02), g.mul(g.time(), 0.35))))
    glow = g.add_(g.mul(g.fresnel(2.0, 0.0), 1.6), g.mul(g.mul(edges, g.add_(0.25, wave)), 1.5))
    g.surface("Unlit", EmissiveColor=g.mul(glow, (0.15, 0.6, 1.6)))
    return "Force field: additive Fresnel shell with Voronoi cells and a rising wave.", {
        "traits.blendMode": "Additive"}


def m_fire(g):
    p = g.local_position()
    flow = g.add_(p, g.mul(g.time(), (0.0, 0.0, -45.0)))
    flame = g.noise(flow, "GradientALU", 0.035, levels=4, turbulence=True)
    height = g.saturate(g.add_(g.mul(g.mask(p, "b"), 0.01), 0.5))
    heat = g.saturate(g.sub(g.mul(flame, 1.8), g.mul(height, 1.1)))
    g.surface("Unlit",
              EmissiveColor=g.mul(g.lerp((3.0, 0.35, 0.02), (8.0, 4.5, 1.2), heat), heat))
    return "Fire: additive turbulent noise rising over Time, hotter at the bottom.", {
        "traits.blendMode": "Additive"}


def m_plasma(g):
    uv = g.uv()
    u, v, t = g.mask(uv, "r"), g.mask(uv, "g"), g.time()
    waves = g.add_(g.add_(g.sin(g.add_(g.mul(u, 6.0), g.mul(t, 0.15))),
                          g.sin(g.add_(g.mul(v, 5.0), g.mul(t, 0.2)))),
                   g.sin(g.add_(g.mul(g.add_(u, v), 4.0), g.mul(t, 0.1))))
    g.surface("Unlit",
              EmissiveColor=g.mul(hue_wheel(g, g.add_(g.mul(waves, 0.25), g.mul(t, 0.05))), 2.5))
    return "Plasma: three Sine waves interfering over Time through a hue wheel.", {}


def m_portal(g):
    f = g.frac(g.add_(g.uv(2.0, 1.0), FRONT_TILE_SHIFT))
    turned = g.rotator(f, 0.25)
    distance = g.distance(f, (0.5, 0.5))
    angle = g.atan2(g.sub(g.mask(turned, "g"), 0.5), g.sub(g.mask(turned, "r"), 0.5))
    # 팔 셋(각도 × 3 ÷ 2π)이 가운데로 휘어 든다.
    arms = g.sin(g.add_(g.mul(angle, 0.477), g.mul(distance, 6.0)))
    glow = g.mul(g.one_minus(g.smoothstep(0.1, 0.45, distance)), g.smoothstep(0.04, 0.12, distance))
    g.surface("Unlit",
              EmissiveColor=g.mul(g.mul((2.1, 0.75, 6.6), glow), g.add_(0.6, g.mul(arms, 0.4))))
    return "Portal: Arctangent2 spiral arms turning over Time around a dark core.", {}


def m_caustics(g):
    flow = g.add_(g.local_position(), g.mul(g.time(), (4.0, 2.0, 0.0)))
    light = g.power(g.saturate(g.mul(g.noise(flow, "VoronoiALU", 0.05), 1.25)), 5.0)
    g.surface("DefaultLit",
              BaseColor=(0.05, 0.25, 0.33),
              Roughness=0.15,
              EmissiveColor=g.mul(light, (0.6, 1.4, 1.5)))
    return "Caustics: moving Voronoi light lines over a pool tile color.", {}


def m_electric(g):
    flow = g.add_(g.local_position(), g.mul(g.time(), (0.0, 0.0, 60.0)))
    n = g.noise(flow, "GradientALU", 0.04, levels=2, out_min=-1.0, out_max=1.0)
    bolt = g.one_minus(g.smoothstep(0.0, 0.035, g.abs_(n)))
    flicker = g.add_(0.75, g.mul(g.sin(g.mul(g.time(), 7.0)), 0.25))
    g.surface("DefaultLit",
              BaseColor=(0.03, 0.03, 0.05),
              Metallic=0.6,
              Roughness=0.3,
              EmissiveColor=g.mul(g.mul(bolt, flicker), (1.2, 1.6, 6.0)))
    return "Electric: thin bolts where moving noise crosses zero, flickering over Time.", {}


def m_crt_screen(g):
    uv = g.uv()
    u, v = g.mask(uv, "r"), g.mask(uv, "g")
    image = hue_wheel(g, g.add_(g.mul(v, 1.5), g.mul(g.time(), 0.08)))
    scan_phase = g.mul(v, 240.0)
    scan_line = band_limit(g, g.abs_(g.sin(scan_phase)), ABS_SINE_MEAN,
                           pattern_fade(g, scan_phase, ABS_SINE_DETAIL))
    scan = g.add_(0.65, g.mul(scan_line, 0.35))
    triad_phase = g.mul(u, 220.0)
    triad = g.frac(triad_phase)
    red = g.one_minus(g.smoothstep(0.30, 0.36, triad))
    green = g.mul(g.smoothstep(0.30, 0.36, triad), g.one_minus(g.smoothstep(0.63, 0.69, triad)))
    blue = g.smoothstep(0.63, 0.69, triad)
    phosphor = g.append(g.append(red, green), blue)
    phosphor = band_limit(g, phosphor, CRT_TRIAD_MEAN,
                          pattern_fade(g, triad_phase, CRT_TRIAD_DETAIL))
    g.surface("Unlit", EmissiveColor=g.mul(g.mul(g.mul(image, phosphor), scan), 3.0))
    return "CRT screen: scan lines and RGB phosphor triads over a scrolling image.", {}


def m_pulse_rings(g):
    phase = g.frac(g.sub(g.mul(g.mask(g.local_position(), "b"), 0.025), g.mul(g.time(), 0.4)))
    ring = g.mul(g.smoothstep(0.8, 0.92, phase), g.one_minus(g.smoothstep(0.92, 1.0, phase)))
    g.surface("DefaultLit",
              BaseColor=(0.05, 0.05, 0.07),
              Metallic=0.7,
              Roughness=0.3,
              EmissiveColor=g.mul(ring, (3.0, 0.6, 4.0)))
    return "Pulse rings: emissive rings travelling up over Time.", {}


# 줄 12: 절차 패턴.
def cell_random(g, cell):
    """2D 칸 번호의 무작위 값 셋(Cellnoise VectorNoise — 칸마다 일정)이다."""
    return g.vector_noise(g.append(cell, 0.0), "CellnoiseALU")


def m_bricks(g):
    uv = g.uv(6.0, 12.0)
    row = g.floor(g.mask(uv, "g"))
    u = g.add_(g.mask(uv, "r"), g.frac(g.mul(row, 0.5)))
    f = g.frac(g.append(u, g.mask(uv, "g")))
    fx, fy = g.mask(f, "r"), g.mask(f, "g")
    # 벽돌은 가로 4 : 세로 1이라 가로 줄눈 거리에 4를 곱해 같은 두께로 본다.
    edge = g.min_(g.mul(g.min_(fx, g.one_minus(fx)), 4.0), g.min_(fy, g.one_minus(fy)))
    mortar = g.one_minus(g.smoothstep(0.06, 0.1, edge))
    mortar = band_limit(g, mortar, BRICK_MORTAR_MEAN, pattern_fade(g, uv, THIN_LINE_DETAIL, "rg"))
    tint = g.mask(cell_random(g, g.append(g.floor(u), row)), "r")
    brick = g.mul((0.55, 0.2, 0.12), g.lerp(0.75, 1.15, tint))
    g.surface("DefaultLit",
              BaseColor=g.lerp(brick, (0.55, 0.53, 0.5), mortar),
              Roughness=g.lerp(0.85, 0.95, mortar))
    return "Bricks: running bond from Floor and Frac, Cellnoise tint per brick.", {}


def m_hex_tiles(g):
    p = g.uv(12.0, 6.0)
    span = (1.0, 1.7320508)
    half = (0.5, 0.8660254)
    a = g.sub(g.fmod(p, span), half)
    b = g.sub(g.fmod(g.add_(p, half), span), half)
    # 가까운 육각 중심 쪽 좌표를 고른다(Step — If 없이).
    nearer_a = g.step(g.dot(a, a), g.dot(b, b))
    local = g.lerp(b, a, nearer_a)
    edge_distance = g.max_(g.dot(g.abs_(local), half), g.abs_(g.mask(local, "r")))
    grout = g.smoothstep(0.42, 0.46, edge_distance)
    grout = band_limit(g, grout, HEX_GROUT_MEAN, pattern_fade(g, p, THIN_LINE_DETAIL, "rg"))
    # 중심 × 2의 X가 두 격자에서 홀·짝으로 갈려 이웃 칸이 같은 Cellnoise 칸에 들지 않는다(+0.25는
    # 정수 경계에서 floor가 흔들리지 않게 비킨다).
    center = g.add_(g.mul(g.sub(p, local), 2.0), 0.25)
    tint = g.mask(cell_random(g, center), "r")
    tile = g.lerp((0.1, 0.45, 0.5), (0.9, 0.85, 0.75), tint)
    g.surface("DefaultLit",
              BaseColor=g.lerp(tile, (0.08, 0.08, 0.09), grout),
              Roughness=g.lerp(0.3, 0.8, grout))
    return "Hex tiles: a hexagon grid from two Fmod lattices, random tile colors.", {}


def m_truchet(g):
    uv = g.uv(12.0, 6.0)
    f = g.frac(uv)
    flip = g.step(0.5, g.mask(cell_random(g, g.floor(uv)), "r"))
    fx = g.mask(f, "r")
    turned = g.append(g.lerp(fx, g.one_minus(fx), flip), g.mask(f, "g"))
    near = g.min_(g.abs_(g.sub(g.distance(turned, (0.0, 0.0)), 0.5)),
                  g.abs_(g.sub(g.distance(turned, (1.0, 1.0)), 0.5)))
    line = g.one_minus(g.smoothstep(0.07, 0.1, near))
    line = band_limit(g, line, TRUCHET_LINE_MEAN, pattern_fade(g, uv, THIN_LINE_DETAIL, "rg"))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.93, 0.9, 0.82), (0.08, 0.3, 0.45), line),
              Roughness=0.4)
    return "Truchet: quarter-circle tiles flipped at random per cell form a maze.", {}


def m_polka_dots(g):
    uv = g.uv(16.0, 8.0)
    distance = g.distance(g.frac(uv), (0.5, 0.5))
    dots = g.one_minus(g.smoothstep(0.26, 0.29, distance))
    dots = band_limit(g, dots, POLKA_DOT_MEAN, pattern_fade(g, uv, BAND_DETAIL, "rg"))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.96, 0.82, 0.18), (0.82, 0.12, 0.3), dots),
              Roughness=0.3)
    return "Polka dots: UV cell distance.", {}


def m_chevron(g):
    uv = g.uv(10.0, 10.0)
    zig = g.frac(g.add_(g.mask(uv, "g"), g.abs_(g.sub(g.frac(g.mask(uv, "r")), 0.5))))
    band = g.smoothstep(0.47, 0.53, zig)
    band = band_limit(g, band, HALF_BAND_MEAN, pattern_fade(g, uv, THIN_LINE_DETAIL, "rg"))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.05, 0.35, 0.4), (0.95, 0.9, 0.8), band),
              Roughness=0.45)
    return "Chevron: zigzag bands from Abs of the cell U.", {}


def m_terrazzo(g):
    p = g.mul(g.local_position(), 0.12)
    chip = g.one_minus(g.smoothstep(0.28, 0.34, g.mask(g.vector_noise(p, "VoronoiALU"), "a")))
    chip_color = g.lerp((0.3, 0.3, 0.3), g.mask(g.vector_noise(p, "CellnoiseALU"), "rgb"), 0.8)
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.86, 0.84, 0.8), chip_color, chip),
              Roughness=g.lerp(0.25, 0.35, chip),
              Specular=0.6)
    return "Terrazzo: Voronoi stone chips with Cellnoise colors in pale cement.", {}


def m_scales(g):
    uv = g.uv(16.0, 16.0)
    row = g.floor(g.mask(uv, "g"))
    f = g.frac(g.append(g.add_(g.mask(uv, "r"), g.frac(g.mul(row, 0.5))), g.mask(uv, "g")))
    rim = g.smoothstep(0.35, 0.55, g.distance(f, (0.5, 0.0)))
    rim = band_limit(g, rim, SCALES_RIM_MEAN, pattern_fade(g, uv, BAND_DETAIL, "rg"))
    sheen = hue_wheel(g, g.add_(g.mul(g.fresnel(2.0, 0.0), 0.6), 0.35))
    g.surface("DefaultLit",
              BaseColor=g.mul(g.lerp((0.05, 0.35, 0.3), sheen, 0.5), g.lerp(1.0, 0.35, rim)),
              Metallic=0.6,
              Roughness=0.3)
    return "Scales: offset rows of round scales with a Fresnel hue sheen.", {}


def m_circuit(g):
    uv = g.uv(24.0, 12.0)
    f = g.frac(uv)
    random = cell_random(g, g.floor(uv))
    across = g.one_minus(g.smoothstep(0.06, 0.1, g.abs_(g.sub(g.mask(f, "g"), 0.5))))
    along = g.one_minus(g.smoothstep(0.06, 0.1, g.abs_(g.sub(g.mask(f, "r"), 0.5))))
    trace = g.lerp(across, along, g.step(0.5, g.mask(random, "r")))
    pad = g.mul(g.one_minus(g.smoothstep(0.16, 0.2, g.distance(f, (0.5, 0.5)))),
                g.step(0.7, g.mask(random, "g")))
    copper = g.max_(trace, pad)
    copper = band_limit(g, copper, CIRCUIT_COPPER_MEAN, pattern_fade(g, uv, THIN_LINE_DETAIL, "rg"))
    diagonal = g.add_(g.mask(uv, "r"), g.mask(uv, "g"))
    pulse = g.smoothstep(0.85, 1.0, g.frac(g.sub(g.mul(diagonal, 0.05), g.mul(g.time(), 0.3))))
    g.surface("DefaultLit",
              BaseColor=g.lerp((0.02, 0.15, 0.07), (0.85, 0.55, 0.25), copper),
              Metallic=copper,
              Roughness=g.lerp(0.6, 0.3, copper),
              EmissiveColor=g.mul(g.mul(copper, pulse), (0.4, 2.5, 1.2)))
    return "Circuit board: random traces and pads per cell, a light pulse over Time.", {}


# (이름, 생성 함수). 이름이 원천 파일·로직 경로·id를 정한다.
# 눈 줄(20.16절): 눈은 메시 회전과 상관없이 월드 -X(카메라 쪽)를 본다.
EYE_FORWARD = (0.0, -1.0, 0.0)
# 홍채 둘레·동공 경계의 smoothstep 반 폭과 둘레 고리 폭이다(구 반지름 1 기준).
EYE_IRIS_EDGE = 0.015
EYE_PUPIL_EDGE = 0.012
EYE_LIMBAL_WIDTH = 0.07
# 0으로 나누지 않게 홍채 각도 방향을 구할 때 쓰는 최소 반지름이다.
EYE_MIN_RADIUS = 0.001


def m_eye(g):
    # 물체 공간에서 그린다(20.24절 — 구체를 돌리면 눈동자가 따라 돈다): 앞은 로컬 −Y, 홍채 평면은 X·Z다.
    d = g.normalize(g.local_position())
    front = g.step(0.0, g.dot(d, EYE_FORWARD))
    uv = g.mask(d, "rb")
    r = g.lerp(1.0, g.length(uv), front)
    iris_radius = g.scalar_param("IrisRadius", 0.47)
    pupil_radius = g.scalar_param("PupilRadius", 0.16)
    # 홍채 깊이 윤곽: 가운데 1, 둘레 0(IrisDistance와 시차가 같이 쓴다).
    depth = g.saturate(g.one_minus(g.power(g.div(r, iris_radius), 2.0)))
    # 홍채 시차: 보는 방향 쪽으로 각막 아래 평면을 읽는다.
    local_camera = g.transform_vector(g.camera_vector(), "World", "Local")
    shift = g.mul(g.mask(local_camera, "rb"), g.mul(g.scalar_param("IrisParallax", 0.08), depth))
    uvi = g.sub(uv, shift)
    ri = g.lerp(1.0, g.length(uvi), front)
    # 홍채 결: 방향(cos, sin)으로 각도를 이음매 없이, 반지름으로 천천히 바뀐다.
    direction = g.div(uvi, g.max_(ri, EYE_MIN_RADIUS))
    fiber_position = g.append(g.mul(direction, 40.0), g.mul(ri, 3.0))
    fibers = g.noise(fiber_position, "GradientALU", 1.0, levels=2)
    t = g.smoothstep(pupil_radius, iris_radius, ri)
    iris = g.lerp(g.vector_param("IrisInner", (0.25, 0.12, 0.04)),
                  g.vector_param("IrisOuter", (0.12, 0.05, 0.02)), t)
    iris = g.mul(iris, g.lerp(0.6, 1.3, fibers))
    limbal = g.smoothstep(g.sub(iris_radius, EYE_LIMBAL_WIDTH), iris_radius, ri)
    iris = g.mul(iris, g.lerp(1.0, 0.15, limbal))
    stretch = g.append(g.scalar_param("PupilStretchY", 1.0), g.scalar_param("PupilStretchZ", 1.0))
    rp = g.length(g.div(uvi, stretch))
    pupil = g.one_minus(g.smoothstep(g.sub(pupil_radius, EYE_PUPIL_EDGE),
                                     g.add_(pupil_radius, EYE_PUPIL_EDGE), rp))
    iris = g.lerp(iris, (0.01, 0.01, 0.01), pupil)
    # 공막 실핏줄: turbulence noise의 0 근처 선, 홍채에서 멀수록 보인다.
    veins = g.one_minus(g.smoothstep(0.0, 0.06, g.noise(g.mul(d, 3.0), "GradientALU", 1.0,
                                                          levels=4, turbulence=True)))
    vein_weight = g.mul(veins, g.mul(0.35, g.smoothstep(g.add_(iris_radius, 0.1),
                                                        g.add_(iris_radius, 0.5), r)))
    sclera = g.lerp(g.vector_param("ScleraColor", (0.82, 0.78, 0.74)), (0.55, 0.12, 0.1),
                    vein_weight)
    iris_mask = g.one_minus(g.smoothstep(g.sub(iris_radius, EYE_IRIS_EDGE),
                                         g.add_(iris_radius, EYE_IRIS_EDGE), r))
    g.surface("Eye", profile=SKIN_PROFILE_ID,
              BaseColor=g.lerp(sclera, iris, iris_mask),
              Roughness=0.1,
              ClearCoat=iris_mask,
              ClearCoatRoughness=g.mul(depth, 0.6))
    g.tangent_output(g.transform_vector(EYE_FORWARD, "Local", "World"))
    return ("Showcase eye parent (row 13): Eye with SP_SkinDefault, procedural sclera, iris and "
            "pupil facing local -Y (the coaster track side), iris parallax from CameraVector in "
            "local space, IrisMask = iris disc, IrisDistance = 0.6 x depth, TangentOutput = local "
            "-Y in world space (iris plane normal).", {})


# 머리카락 줄(20.17절): 결 좌표의 둘레 가닥 수와, u 한 단위가 v 한 단위의 몇 배 길이인가(둘레 2πR,
# 경선 πR)다.
HAIR_STRANDS_AROUND = 160.0
HAIR_U_TO_V_LENGTH = 2.0
TWO_PI = 6.283185307179586


def m_hair(g):
    uv = g.uv()
    u = g.mask(uv, "r")
    v = g.mask(uv, "g")
    amplitude = g.scalar_param("WaveAmplitude", 0.0)
    frequency = g.scalar_param("WaveFrequency", 6.0)
    # 물결 결 좌표 u' = u + A sin(v f 2π)와 기울기 du'/dv = A f 2π cos(v f 2π)다(Sine·Cosine 노드의
    # period 1은 입력 1이 한 주기라 2π를 곱하지 않은 값을 넣는다).
    cycles = g.mul(v, frequency)
    u_wave = g.add_(u, g.mul(amplitude, g.sin(cycles)))
    slope = g.mul(g.mul(amplitude, g.mul(frequency, TWO_PI)), g.cos(cycles))
    tangent = g.normalize(g.append(g.append(g.mul(slope, HAIR_U_TO_V_LENGTH), 1.0), 0.0))
    strand_position = g.append(g.append(g.mul(u_wave, HAIR_STRANDS_AROUND),
                                        g.mul(v, g.scalar_param("StrandScaleV", 3.0))), 0.0)
    strands = g.noise(strand_position, "GradientALU", 1.0, levels=2)
    contrast = g.scalar_param("StrandContrast", 0.35)
    brightness = g.lerp(g.one_minus(contrast), g.add_(contrast, 1.0), strands)
    g.surface("Hair",
              BaseColor=g.mul(g.vector_param("HairColor", (0.0625, 0.0144, 0.0025)), brightness),
              Metallic=g.scalar_param("Scatter", 0.5),
              Specular=0.5,
              Roughness=g.scalar_param("Roughness", 0.35),
              ClearCoat=g.scalar_param("Backlit", 1.0),
              Normal=tangent)
    return ("Showcase hair parent (row 14): Hair with the strand direction combed along the sphere "
            "meridians (tangent space +Y, waved by WaveAmplitude and WaveFrequency), per-strand "
            "brightness noise, Scatter on the Metallic pin and Backlit on the ClearCoat pin.", {})


def m_thin(g):
    # 얇은 투명(20.18절): 가장자리로 갈수록 윗면 막(CoatColor)이 덮고, 뒤 장면은 TransmittanceColor로 곱해진다.
    edge = g.mul(g.fresnel(5.0, 0.04), g.scalar_param("EdgeCoat", 0.2))
    g.surface("ThinTranslucent",
              BaseColor=g.vector_param("CoatColor", (0.9, 0.9, 0.9)),
              Opacity=g.lerp(g.scalar_param("CoatOpacity", 0.05), 1.0, edge),
              Roughness=g.scalar_param("Roughness", 0.05),
              TransmittanceColor=g.vector_param("TransmittanceColor", (0.97, 0.97, 0.97)),
              ThinTranslucentSurfaceCoverage=1.0)
    return ("Showcase thin translucent parent (row 15): ThinTranslucent (Surface ForwardShading) with a "
            "Fresnel edge coat over a colored transmittance.", dict(LIGHT_TRANSLUCENCY))


# 물 줄(20.19절) 물결: 월드 X·Y 파수(라디안/cm)와 Time 속도(라디안/초)다.
WATER_RIPPLE_WAVE_X = 0.05
WATER_RIPPLE_WAVE_Y = 0.04
WATER_RIPPLE_SPEED_X = 1.3
WATER_RIPPLE_SPEED_Y = 1.0


def m_showcase_water(g):
    p = g.world_position()
    t = g.time()
    strength = g.scalar_param("RippleStrength", 0.0)
    # Cosine period 2π: 입력이 라디안이다.
    wave_x = g.cos(g.add_(g.mul(g.mask(p, "r"), WATER_RIPPLE_WAVE_X), g.mul(t, WATER_RIPPLE_SPEED_X)),
                   TWO_PI)
    wave_y = g.cos(g.add_(g.mul(g.mask(p, "g"), WATER_RIPPLE_WAVE_Y), g.mul(t, WATER_RIPPLE_SPEED_Y)),
                   TWO_PI)
    normal = g.normalize(g.append(g.append(g.mul(strength, wave_x), g.mul(strength, wave_y)), 1.0))
    g.surface("SingleLayerWater",
              BaseColor=g.vector_param("WaterColor", (0.1, 0.2, 0.3)),
              Roughness=g.scalar_param("Roughness", 0.05),
              Opacity=g.scalar_param("Coverage", 0.1),
              # 기본은 맑은 물(20.23절 — 뒷줄까지 300 cm 투과 약 0.62·0.88·0.92)이다.
              WaterScatteringCoefficients=g.vector_param("Scattering", (0.0001, 0.0002, 0.0002)),
              WaterAbsorptionCoefficients=g.vector_param("Absorption", (0.0015, 0.0004, 0.0002)),
              WaterPhaseG=g.scalar_param("PhaseG", 0.3),
              ColorScaleBehindWater=g.vector_param("BehindScale", (0.8, 0.9, 1.0)),
              Normal=normal)
    g.out(Refraction=g.append(g.append(g.scalar_param("IndexOfRefraction", 1.33), 0.0), 0.0))
    return ("Showcase water parent (row 16): SingleLayerWater (material shading model) with index of "
            "refraction, absorption and scattering coefficients per cm and optional moving ripples.",
            {"traits.shadingModel": "SingleLayerWater",
             "traits.refractionMethod": "IndexOfRefraction"})


MATERIALS = [
    ("M_ShowcaseStandard", m_standard),
    ("M_ShowcaseLabel", m_label),
    ("M_ShowcaseFloor", m_floor),
    ("M_ShowcaseTunnel", m_tunnel),
    ("M_CarPaint", m_car_paint),
    ("M_Jade", m_jade),
    ("M_Skin", m_skin),
    ("M_Velvet", m_velvet),
    ("M_Leaf", m_leaf),
    ("M_Neon", m_neon),
    ("M_Glass", m_glass),
    ("M_TintedGlass", m_tinted_glass),
    ("M_Hologram", m_hologram),
    ("M_Perforated", m_perforated),
    ("M_Dissolve", m_dissolve),
    ("M_Smoke", m_smoke),
    ("M_Marble", m_marble),
    ("M_Lava", m_lava),
    ("M_Tiles", m_tiles),
    ("M_Wood", m_wood),
    ("M_Wobble", m_wobble),
    ("M_Stripes", m_stripes),
    ("M_Pearl", m_pearl),
    ("M_Wax", m_wax),
    ("M_CarbonFiber", m_carbon_fiber),
    ("M_Water", m_water),
    ("M_Frosted", m_frosted),
    ("M_HeatHaze", m_heat_haze),
    ("M_Ghost", m_ghost),
    ("M_Chainlink", m_chainlink),
    ("M_Spikes", m_spikes),
    ("M_Twist", m_twist),
    ("M_Cutaway", m_cutaway),
    ("M_Scanner", m_scanner),
    ("M_Cellnoise", m_cellnoise),
    ("M_BlackBody", m_black_body),
    ("M_Swirl", m_swirl),
    ("M_Parallax", m_parallax),
    ("M_Triplanar", m_triplanar),
    ("M_Cubemap", m_cubemap),
    ("M_TextureArray", m_texture_array),
    ("M_VolumeTexture", m_volume),
    ("M_CustomHlsl", m_custom_hlsl),
    ("M_SoapBubble", m_soap_bubble),
    ("M_BrushedSteel", m_brushed_steel),
    ("M_HammeredCopper", m_hammered_copper),
    ("M_RustedIron", m_rusted_iron),
    ("M_PatinaBronze", m_patina_bronze),
    ("M_Titanium", m_titanium),
    ("M_GoldLeaf", m_gold_leaf),
    ("M_Damascus", m_damascus),
    ("M_Galvanized", m_galvanized),
    ("M_MossStone", m_moss_stone),
    ("M_Sand", m_sand),
    ("M_Snow", m_snow),
    ("M_Ice", m_ice),
    ("M_Honey", m_honey),
    ("M_Leather", m_leather),
    ("M_Bark", m_bark),
    ("M_Terracotta", m_terracotta),
    ("M_Denim", m_denim),
    ("M_Silk", m_silk),
    ("M_KnitWool", m_knit_wool),
    ("M_Tartan", m_tartan),
    ("M_Felt", m_felt),
    ("M_LeafVeins", m_leaf_veins),
    ("M_Peach", m_peach),
    ("M_Onyx", m_onyx),
    ("M_Toon", m_toon),
    ("M_Gooch", m_gooch),
    ("M_Hatching", m_hatching),
    ("M_Halftone", m_halftone),
    ("M_RimLight", m_rim_light),
    ("M_Matcap", m_matcap),
    ("M_Posterize", m_posterize),
    ("M_Blueprint", m_blueprint),
    ("M_ForceField", m_force_field),
    ("M_Fire", m_fire),
    ("M_Plasma", m_plasma),
    ("M_Portal", m_portal),
    ("M_Caustics", m_caustics),
    ("M_Electric", m_electric),
    ("M_CrtScreen", m_crt_screen),
    ("M_PulseRings", m_pulse_rings),
    ("M_Bricks", m_bricks),
    ("M_HexTiles", m_hex_tiles),
    ("M_Truchet", m_truchet),
    ("M_PolkaDots", m_polka_dots),
    ("M_Chevron", m_chevron),
    ("M_Terrazzo", m_terrazzo),
    ("M_Scales", m_scales),
    ("M_Circuit", m_circuit),
    ("M_ShowcaseEye", m_eye),
    ("M_ShowcaseHair", m_hair),
    ("M_ShowcaseThin", m_thin),
    ("M_ShowcaseWater", m_showcase_water),
]

# M_ShowcaseStandard 인스턴스다: (이름, BaseColor, Metallic, Roughness, Specular).
STANDARD_INSTANCES = [
    ("MI_GlossyPlastic", (0.6, 0.04, 0.035), 0.0, 0.12, 0.5),
    ("MI_RoughPlastic", (0.04, 0.22, 0.6), 0.0, 0.75, 0.5),
    ("MI_Ceramic", (0.82, 0.82, 0.8), 0.0, 0.28, 0.6),
    ("MI_Rubber", (0.02, 0.02, 0.022), 0.0, 0.9, 0.3),
    ("MI_Gold", (1.0, 0.766, 0.336), 1.0, 0.22, 0.5),
    ("MI_Copper", (0.955, 0.638, 0.538), 1.0, 0.45, 0.5),
    ("MI_Brass", (0.91, 0.78, 0.42), 1.0, 0.32, 0.5),
    ("MI_Chrome", (0.55, 0.556, 0.554), 1.0, 0.04, 0.5),
    ("MI_Pedestal", (0.11, 0.11, 0.12), 0.0, 0.5, 0.4),
]

# M_ShowcaseEye 인스턴스다(20.16절): (이름, IrisInner, IrisOuter, scalar override).
EYE_INSTANCES = [
    ("MI_BrownEye", (0.22, 0.1, 0.035), (0.09, 0.04, 0.015), {}),
    ("MI_BlueEye", (0.32, 0.45, 0.55), (0.1, 0.2, 0.38), {}),
    ("MI_GreenEye", (0.45, 0.3, 0.06), (0.08, 0.3, 0.1), {}),
    ("MI_HazelEye", (0.42, 0.24, 0.06), (0.17, 0.2, 0.07), {}),
    ("MI_GrayEye", (0.5, 0.55, 0.58), (0.28, 0.33, 0.38), {"PupilRadius": 0.11}),
    ("MI_DilatedEye", (0.22, 0.1, 0.035), (0.09, 0.04, 0.015), {"PupilRadius": 0.3}),
    ("MI_CatEye", (0.6, 0.6, 0.08), (0.3, 0.42, 0.05),
     {"IrisRadius": 0.7, "PupilStretchY": 0.22, "PupilStretchZ": 1.3}),
    ("MI_GoatEye", (0.7, 0.42, 0.08), (0.45, 0.22, 0.04),
     {"IrisRadius": 0.78, "PupilStretchY": 1.6, "PupilStretchZ": 0.35}),
]

# M_ShowcaseHair 인스턴스다(20.17절): (이름, 겉보기 색, scalar override). Hair 셰이딩은 base color를
# sqrt·지수로 써서 밝게 보이므로(UE HairShading 같음) HairColor에는 겉보기 색의 제곱을 넣는다.
HAIR_INSTANCES = [
    ("MI_BlackHair", (0.14, 0.126, 0.114), {"Scatter": 0.2}),
    ("MI_BrownHair", (0.25, 0.12, 0.05), {}),
    ("MI_BlondeHair", (0.6, 0.45, 0.25), {"Scatter": 0.8}),
    ("MI_RedHair", (0.5, 0.12, 0.04), {}),
    ("MI_SilverHair", (0.55, 0.55, 0.57), {"Roughness": 0.28}),
    ("MI_WavyHair", (0.25, 0.12, 0.05), {"WaveAmplitude": 0.01, "WaveFrequency": 6.0}),
    ("MI_CurlyHair", (0.15, 0.07, 0.03),
     {"WaveAmplitude": 0.006, "WaveFrequency": 24.0, "Roughness": 0.45}),
    ("MI_Fur", (0.55, 0.48, 0.38), {"StrandScaleV": 60.0, "Roughness": 0.6, "Scatter": 0.9}),
]


def hair_color(look):
    """겉보기 색을 HairColor 값(제곱)으로 바꾼다."""
    return tuple(round(c * c, 5) for c in look)

# M_ShowcaseThin 인스턴스다(20.18절): (이름, vector override, scalar override).
THIN_INSTANCES = [
    ("MI_ThinClear", {"TransmittanceColor": (0.97, 0.97, 0.97)}, {}),
    ("MI_ThinGreen", {"TransmittanceColor": (0.35, 0.75, 0.4)}, {}),
    ("MI_ThinAmber", {"TransmittanceColor": (0.9, 0.55, 0.15)}, {}),
    ("MI_ThinCobalt", {"TransmittanceColor": (0.2, 0.35, 0.9)}, {}),
    ("MI_ThinSmoked", {"TransmittanceColor": (0.3, 0.3, 0.32)}, {}),
    ("MI_ThinRose", {"TransmittanceColor": (0.95, 0.5, 0.6)}, {}),
    ("MI_ThinFrosted", {"CoatColor": (0.95, 0.95, 0.95), "TransmittanceColor": (0.85, 0.85, 0.85)},
     {"CoatOpacity": 0.35, "EdgeCoat": 0.8, "Roughness": 0.45}),
    ("MI_ThinCoated", {"CoatColor": (0.2, 0.4, 0.8), "TransmittanceColor": (0.9, 0.5, 0.2)},
     {"CoatOpacity": 0.25}),
]

# M_ShowcaseWater 인스턴스다(20.19절): (이름, vector override, scalar override).
WATER_INSTANCES = [
    ("MI_WaterClear", {}, {}),
    ("MI_WaterTropical", {"Scattering": (0.001, 0.008, 0.009), "Absorption": (0.008, 0.001, 0.0008)}, {}),
    ("MI_WaterOcean", {"Scattering": (0.0005, 0.001, 0.002), "Absorption": (0.02, 0.006, 0.003)}, {}),
    ("MI_WaterGlacier", {"Scattering": (0.004, 0.01, 0.012), "Absorption": (0.006, 0.0015, 0.0005)}, {}),
    ("MI_WaterMurky", {"Scattering": (0.02, 0.025, 0.01), "Absorption": (0.01, 0.008, 0.02)}, {}),
    ("MI_WaterSwamp", {"Scattering": (0.03, 0.03, 0.008), "Absorption": (0.012, 0.01, 0.03),
                       "WaterColor": (0.12, 0.14, 0.05)}, {"Coverage": 0.3}),
    ("MI_WaterRipples", {}, {"RippleStrength": 0.15}),
    ("MI_WaterNoRefraction", {}, {"IndexOfRefraction": 1.0}),
]

# 전시물 주제(더한 순서, 주제마다 8개 — 20.20절): (머티리얼, 제목, 부제). 줄은 EXHIBIT_ROWS가 최신 주제부터
# 둘씩 묶어 만든다.
EXHIBIT_THEMES = [
    # 주제 1: 표면 기본(M_ShowcaseStandard 인스턴스).
    [("MI_GlossyPlastic", "Glossy Plastic", "DefaultLit  |  instance  |  roughness 0.12"),
     ("MI_RoughPlastic", "Rough Plastic", "DefaultLit  |  instance  |  roughness 0.75"),
     ("MI_Ceramic", "Ceramic", "DefaultLit  |  instance  |  specular 0.6"),
     ("MI_Rubber", "Rubber", "instance  |  roughness 0.9  |  specular 0.3"),
     ("MI_Gold", "Gold", "metallic 1  |  roughness 0.22"),
     ("MI_Copper", "Copper", "metallic 1  |  roughness 0.45"),
     ("MI_Brass", "Brass", "metallic 1  |  roughness 0.32"),
     ("MI_Chrome", "Chrome", "metallic 1  |  roughness 0.04")],
    # 주제 2: shading model.
    [("M_CarPaint", "Car Paint", "ClearCoat  |  Voronoi flakes"),
     ("M_Pearl", "Pearl", "ClearCoat  |  Fresnel rainbow sheen"),
     ("M_CarbonFiber", "Carbon Fiber", "ClearCoat  |  procedural weave"),
     ("M_Jade", "Jade", "Subsurface"),
     ("M_Skin", "Skin", "SubsurfaceProfile  |  SSS diffusion"),
     ("M_Wax", "Candle Wax", "SubsurfaceProfile  |  transmission"),
     ("M_Velvet", "Velvet", "Cloth  |  fuzz"),
     ("M_Leaf", "Leaf", "TwoSidedFoliage  |  transmission")],
    # 주제 3: 굴절·반투명 블렌드.
    [("M_Glass", "Glass", "Refraction  |  IOR 1.5  |  Fresnel"),
     ("M_Water", "Water", "Refraction  |  IOR 1.33  |  ripples"),
     ("M_Frosted", "Frosted Glass", "SceneColor  |  4 jittered taps"),
     ("M_HeatHaze", "Heat Haze", "Refraction  |  2D offset  |  noise"),
     ("M_TintedGlass", "Tinted Glass", "Modulate blend"),
     ("M_Ghost", "Ghost", "AlphaComposite  |  premultiplied"),
     ("M_Smoke", "Smoke", "Translucent  |  turbulent noise  |  Time"),
     ("M_Hologram", "Hologram", "Additive  |  Fresnel  |  scan lines")],
    # 주제 4: 마스크·정점 애니메이션.
    [("M_Perforated", "Perforated Metal", "Masked  |  two-sided"),
     ("M_Chainlink", "Chain Link", "Masked  |  alpha to coverage"),
     ("M_Dissolve", "Dissolve", "Masked  |  noise threshold  |  Time"),
     ("M_Cutaway", "Cutaway", "Masked  |  TwoSidedSign  |  Time"),
     ("M_Wobble", "Wobble", "world position offset  |  Time"),
     ("M_Spikes", "Spikes", "WPO  |  Voronoi VectorNoise"),
     ("M_Twist", "Twist", "WPO  |  RotateAboutAxis"),
     ("M_Scanner", "Scanner", "SphereMask  |  emissive grid")],
    # 주제 5: 절차 무늬.
    [("M_Marble", "Marble", "GradientTex turbulence"),
     ("M_Wood", "Wood", "procedural rings"),
     ("M_Lava", "Lava", "Voronoi  |  emissive  |  Time"),
     ("M_Cellnoise", "Cellnoise", "VectorNoise  |  color per cell"),
     ("M_BlackBody", "Black Body", "BlackBody  |  800 K to 12000 K"),
     ("M_Stripes", "Stripes", "Panner  |  emissive"),
     ("M_Swirl", "Swirl", "Rotator  |  Time"),
     ("M_Neon", "Neon", "Unlit  |  HDR emissive  |  Time")],
    # 주제 6: 텍스처·고급 노드.
    [("M_Tiles", "Tiles", "texture + normal map"),
     ("M_Parallax", "Parallax", "BumpOffset  |  Desaturation"),
     ("M_Triplanar", "Triplanar", "world-aligned  |  3 projections"),
     ("M_Cubemap", "Cubemap", "TextureCube  |  ReflectionVector"),
     ("M_TextureArray", "Texture Array", "Texture2DArray  |  4 layers"),
     ("M_VolumeTexture", "Volume Texture", "Texture3D  |  gyroid slices"),
     ("M_CustomHlsl", "Custom HLSL", "Custom node  |  Mandelbrot"),
     ("M_SoapBubble", "Soap Bubble", "translucent  |  thin-film hue")],
    # 주제 7: 금속 마감.
    [("M_BrushedSteel", "Brushed Steel", "metallic  |  stretched noise streaks"),
     ("M_HammeredCopper", "Hammered Copper", "Voronoi VectorNoise dents"),
     ("M_RustedIron", "Rusted Iron", "noise mask  |  metal to rust"),
     ("M_PatinaBronze", "Patina Bronze", "verdigris mask  |  metallic blend"),
     ("M_Titanium", "Anodized Titanium", "Fresnel  |  oxide film hue"),
     ("M_GoldLeaf", "Gold Leaf", "ClearCoat  |  flake mask"),
     ("M_Damascus", "Damascus Steel", "noise-warped bands"),
     ("M_Galvanized", "Galvanized", "Cellnoise crystals")],
    # 주제 8: 자연·유기.
    [("M_MossStone", "Moss Stone", "VertexNormal  |  moss on top"),
     ("M_Sand", "Sand", "ripple normal  |  grain noise"),
     ("M_Snow", "Snow", "Subsurface  |  emissive glints"),
     ("M_Ice", "Ice", "Refraction  |  IOR 1.31  |  cracks"),
     ("M_Honey", "Honey", "Refraction  |  IOR 1.5  |  amber"),
     ("M_Leather", "Leather", "ClearCoat  |  Voronoi grain"),
     ("M_Bark", "Bark", "stretched turbulent noise"),
     ("M_Terracotta", "Terracotta", "rough clay  |  specular 0.3")],
    # 주제 9: 직물·부드러운 표면.
    [("M_Denim", "Denim", "Cloth  |  twill lines"),
     ("M_Silk", "Silk", "Cloth  |  colored sheen"),
     ("M_KnitWool", "Knit Wool", "Cloth  |  stitch pattern"),
     ("M_Tartan", "Tartan", "Cloth  |  crossing bands"),
     ("M_Felt", "Felt", "Cloth  |  soft fuzz"),
     ("M_LeafVeins", "Leaf Veins", "TwoSidedFoliage  |  veins"),
     ("M_Peach", "Peach", "Subsurface  |  Fresnel fuzz"),
     ("M_Onyx", "Onyx", "Subsurface  |  banded stone")],
    # 주제 10: 스타일·NPR.
    [("M_Toon", "Toon", "Surface Toon  |  ramp steps  |  outline"),
     ("M_Gooch", "Gooch", "Unlit  |  cool-to-warm N.L"),
     ("M_Hatching", "Hatching", "Surface Toon  |  shadow hatching"),
     ("M_Halftone", "Halftone", "Unlit  |  dot size by N.L"),
     ("M_RimLight", "Rim Light", "DefaultLit  |  Fresnel emissive"),
     ("M_Matcap", "Matcap", "Unlit  |  ReflectionVector"),
     ("M_Posterize", "Posterize", "Floor  |  6 color bands"),
     ("M_Blueprint", "Blueprint", "Unlit  |  grid  |  Fresnel")],
    # 주제 11: 효과·애니메이션.
    [("M_ForceField", "Force Field", "Additive  |  Voronoi  |  Time"),
     ("M_Fire", "Fire", "Additive  |  turbulence  |  Time"),
     ("M_Plasma", "Plasma", "Unlit  |  Sine interference"),
     ("M_Portal", "Portal", "Arctangent2  |  Rotator"),
     ("M_Caustics", "Caustics", "moving Voronoi light"),
     ("M_Electric", "Electric", "noise zero lines  |  flicker"),
     ("M_CrtScreen", "CRT Screen", "scan lines  |  RGB triads"),
     ("M_PulseRings", "Pulse Rings", "emissive rings  |  Time")],
    # 주제 12: 절차 패턴.
    [("M_Bricks", "Bricks", "running bond  |  Cellnoise tint"),
     ("M_HexTiles", "Hex Tiles", "Fmod  |  Step  |  hexagons"),
     ("M_Truchet", "Truchet", "random quarter circles"),
     ("M_PolkaDots", "Polka Dots", "Frac  |  Distance"),
     ("M_Chevron", "Chevron", "Abs zigzag bands"),
     ("M_Terrazzo", "Terrazzo", "Voronoi chips  |  Cellnoise"),
     ("M_Scales", "Scales", "offset rows  |  Fresnel hue"),
     ("M_Circuit", "Circuit Board", "random traces  |  pulse")],
    # 주제 13: 눈(M_ShowcaseEye 인스턴스 — 20.16절).
    [("MI_BrownEye", "Brown Eye", "Eye  |  iris parallax  |  instance"),
     ("MI_BlueEye", "Blue Eye", "Eye  |  IrisMask  |  IrisDistance"),
     ("MI_GreenEye", "Green Eye", "Eye  |  central heterochromia"),
     ("MI_HazelEye", "Hazel Eye", "Eye  |  amber to green iris"),
     ("MI_GrayEye", "Gray Eye", "Eye  |  small pupil"),
     ("MI_DilatedEye", "Dilated Eye", "Eye  |  large pupil"),
     ("MI_CatEye", "Cat Eye", "Eye  |  vertical slit pupil"),
     ("MI_GoatEye", "Goat Eye", "Eye  |  horizontal bar pupil")],
    # 주제 14: 머리카락(M_ShowcaseHair 인스턴스 — 20.17절).
    [("MI_BlackHair", "Black Hair", "Hair  |  low scatter"),
     ("MI_BrownHair", "Brown Hair", "Hair  |  instance  |  strands"),
     ("MI_BlondeHair", "Blonde Hair", "Hair  |  high scatter"),
     ("MI_RedHair", "Red Hair", "Hair  |  Backlit"),
     ("MI_SilverHair", "Silver Hair", "Hair  |  roughness 0.28"),
     ("MI_WavyHair", "Wavy Hair", "Hair  |  waved tangent"),
     ("MI_CurlyHair", "Curly Hair", "Hair  |  tight waves"),
     ("MI_Fur", "Fur", "Hair  |  short strands")],
    # 주제 15: 얇은 투명(M_ShowcaseThin 인스턴스 — 20.18절).
    [("MI_ThinClear", "Clear Pane", "ThinTranslucent  |  clear"),
     ("MI_ThinGreen", "Green Bottle", "ThinTranslucent  |  transmittance"),
     ("MI_ThinAmber", "Amber", "ThinTranslucent  |  transmittance"),
     ("MI_ThinCobalt", "Cobalt", "ThinTranslucent  |  transmittance"),
     ("MI_ThinSmoked", "Smoked", "ThinTranslucent  |  dark tint"),
     ("MI_ThinRose", "Rose", "ThinTranslucent  |  transmittance"),
     ("MI_ThinFrosted", "Frosted Film", "ThinTranslucent  |  rough coat"),
     ("MI_ThinCoated", "Coated Film", "coat color  |  transmittance")],
    # 주제 16: 물(M_ShowcaseWater 인스턴스 — 20.19절).
    [("MI_WaterClear", "Clear Water", "SingleLayerWater  |  IOR 1.33"),
     ("MI_WaterTropical", "Tropical", "SingleLayerWater  |  turquoise"),
     ("MI_WaterOcean", "Deep Ocean", "SingleLayerWater  |  strong absorption"),
     ("MI_WaterGlacier", "Glacier", "SingleLayerWater  |  milky scatter"),
     ("MI_WaterMurky", "Murky Lake", "SingleLayerWater  |  heavy scatter"),
     ("MI_WaterSwamp", "Swamp", "SingleLayerWater  |  coverage 0.3"),
     ("MI_WaterRipples", "Ripples", "SingleLayerWater  |  Time normal"),
     ("MI_WaterNoRefraction", "No Refraction", "SingleLayerWater  |  IOR 1.0")],
]


# 한 줄의 주제 수다(20.20절 — 8줄 × 16칸, 왼쪽 반이 더 새 주제).
THEMES_PER_ROW = 2

# 투명 전시물이다(20.22절): 굴절·반투명 블렌드·얇은 투명·물 주제와 낱개 셋. 주제는 첫 전시물
# 이름으로 찾는다(표가 바뀌어 다른 주제를 가리키면 멈춘다).
TRANSPARENT_THEME_FIRSTS = ("M_Glass", "MI_ThinClear", "MI_WaterClear")
TRANSPARENT_EXTRA = ("M_SoapBubble", "M_Ice", "M_Honey")


def transparent_materials():
    firsts = {theme[0][0]: theme for theme in EXHIBIT_THEMES}
    result = set()
    for first in TRANSPARENT_THEME_FIRSTS:
        if first not in firsts:
            sys.exit(f"make_showcase.py: no exhibit theme starts with {first} (transparent themes)")
        result.update(material for material, _, _ in firsts[first])
    names = {material for theme in EXHIBIT_THEMES for material, _, _ in theme}
    for extra in TRANSPARENT_EXTRA:
        if extra not in names:
            sys.exit(f"make_showcase.py: transparent exhibit {extra} is not in the exhibit themes")
        result.add(extra)
    return result


TRANSPARENT_MATERIALS = transparent_materials()


def is_transparent_theme(theme):
    return all(material in TRANSPARENT_MATERIALS for material, _, _ in theme)


# 투명 주제 줄(16칸)에서 투명이 오는 자리다(20.24절 — T O O T 반복). 전시물은 궤도 좌우를 번갈아
# 서므로(짝수 index 왼쪽) 같은 쪽 줄에서 투명·불투명이 번갈아 온다.
TRANSPARENT_SLOTS = (0, 3, 4, 7, 8, 11, 12, 15)


def interleave(transparent, opaque):
    """투명 주제를 TRANSPARENT_SLOTS 자리에, 불투명 주제를 나머지 자리에 놓는다(주제 안 순서는 그대로)."""
    slots = len(transparent) + len(opaque)
    if len(TRANSPARENT_SLOTS) != len(transparent) or max(TRANSPARENT_SLOTS) >= slots:
        sys.exit("make_showcase.py: TRANSPARENT_SLOTS does not fit a row of a transparent and an "
                 "opaque theme (20.24)")
    transparent_left = iter(transparent)
    opaque_left = iter(opaque)
    return [next(transparent_left) if slot in TRANSPARENT_SLOTS else next(opaque_left)
            for slot in range(slots)]


def exhibit_rows():
    """최신 주제부터 줄을 만든다(20.20·20.24절). 줄 첫 주제가 투명 주제면 남은 가장 새 불투명 주제를
    짝으로 데려오고, 투명 주제가 든 줄은 투명을 TRANSPARENT_SLOTS 자리에 놓는다."""
    if THEMES_PER_ROW != 2:
        sys.exit("make_showcase.py: the transparent pairing (20.22) needs two themes per row")
    if len(EXHIBIT_THEMES) % THEMES_PER_ROW != 0:
        sys.exit(f"make_showcase.py: {len(EXHIBIT_THEMES)} themes do not fill rows of "
                 f"{THEMES_PER_ROW} themes (pair the next theme or change THEMES_PER_ROW)")
    remaining = list(reversed(EXHIBIT_THEMES))
    rows = []
    while remaining:
        first = remaining.pop(0)
        if is_transparent_theme(first):
            partner = next((theme for theme in remaining if not is_transparent_theme(theme)), None)
            if partner is None:
                sys.exit("make_showcase.py: no opaque theme is left to pair with a transparent theme")
            remaining.remove(partner)
        else:
            partner = remaining.pop(0)
        transparent = [theme for theme in (first, partner) if is_transparent_theme(theme)]
        if not transparent:
            rows.append(first + partner)
            continue

        opaque = partner if transparent[0] is first else first
        rows.append(interleave(transparent[0], opaque))
    return rows


EXHIBIT_ROWS = exhibit_rows()
# 궤도를 따라 서는 순서다(줄을 이어 붙인다 — 0이 역에서 나와 처음 보는 전시물).
EXHIBIT_SEQUENCE = [exhibit for row in EXHIBIT_ROWS for exhibit in row]


# 롤러코스터 궤도(20.24절 — 단위 cm, UE 좌표). 경기장형이다: 아래 직선(y = −반지름, +X로 진행) →
# 오른쪽 반원 → 위 직선(−X로 진행) → 왼쪽 반원. 직선 길이·반원 반지름·역에서 레일 윗면 높이다.
TRACK_STRAIGHT = 12000.0
TRACK_RADIUS = 4000.0
TRACK_RAIL_HEIGHT = 20.0
# 스플라인 점 간격(경로 매개변수 기준)과 검사용 표본 간격이다.
TRACK_POINT_SPACING = 800.0
TRACK_SAMPLE_STEP = 50.0
# 역(터널): 아래 직선 왼쪽 끝에서 안쪽 끝까지, 터널 길이(MaterialShowcaseLayout.h TunnelLength와
# 같다 — 헤더가 static_assert로 맞춘다), 정차점이 출구에서 들어간 거리, 전시물을 두지 않는 역 앞뒤 여유.
TRACK_TUNNEL_START = 400.0
TUNNEL_LENGTH = 2400.0
STATION_STOP_FROM_EXIT = 1500.0
STATION_MARGIN = 600.0
# 반원 기울임(도)과 반원 양 끝에서 그 기울임까지 오르는 길이다.
TRACK_BANK_DEGREES = 15.0
TRACK_BANK_RAMP = 1500.0
# 위 직선의 좌우 S자: 진폭·파장(직선 양 끝은 sin² 창으로 0에 붙인다).
TRACK_SBEND_AMPLITUDE = 400.0
TRACK_SBEND_WAVELENGTH = 6000.0
# 언덕: (구간 0 아래 직선·2 위 직선, 구간 시작에서 언덕 시작, 길이, 높이) — sin² 모양.
TRACK_HILLS = ((0, 4000.0, 5000.0, 600.0), (2, 2000.0, 5000.0, 300.0))
# 전시물: 128개, 궤도에서 수평 옆 거리, 레일 위 구체 중심 높이(맵 코드도 이 값을 쓴다 — 헤더).
EXHIBIT_SIDE_OFFSET = 260.0
EXHIBIT_SPHERE_ABOVE_RAIL = 110.0
# 생성 검사 한계(20.24절): 궤도 두 부분 사이·전시물과 다른 궤도 부분 사이 최소 거리, 그 판정에서
# 같은 부분으로 보는 궤도 거리, 수평 곡률 반지름 하한.
TRACK_MIN_SEPARATION = 1000.0
TRACK_SEPARATION_SKIP = 3000.0
EXHIBIT_MIN_TRACK_DISTANCE = 400.0
EXHIBIT_TRACK_SKIP = 2000.0
TRACK_MIN_RADIUS = 1500.0
# 맵 코드가 쓰는 궤도 헤더다.
TRACK_HEADER = os.path.join(REPO, "Programs", "Sandbox", "Private", "MaterialShowcaseTrack.h")


def smootherstep(x):
    x = min(1.0, max(0.0, x))
    return x * x * x * (x * (x * 6.0 - 15.0) + 10.0)


def track_segments():
    """(구간 길이, 시작 u) 넷이다."""
    arc = math.pi * TRACK_RADIUS
    lengths = (TRACK_STRAIGHT, arc, TRACK_STRAIGHT, arc)
    starts = []
    u = 0.0
    for length in lengths:
        starts.append(u)
        u += length
    return lengths, starts, u


def track_base(u):
    """경로 매개변수 u의 평면 위치·진행 방향·구간과 구간 안 거리다."""
    lengths, starts, total = track_segments()
    u %= total
    half = TRACK_STRAIGHT * 0.5
    r = TRACK_RADIUS
    for segment in range(4):
        if u < starts[segment] + lengths[segment] or segment == 3:
            t = u - starts[segment]
            break
    if segment == 0:
        return (-half + t, -r), (1.0, 0.0), segment, t
    if segment == 2:
        return (half - t, r), (-1.0, 0.0), segment, t
    center = half if segment == 1 else -half
    a = (-math.pi * 0.5 if segment == 1 else math.pi * 0.5) + t / r
    return (center + r * math.cos(a), r * math.sin(a)), (-math.sin(a), math.cos(a)), segment, t


def track_point(u):
    """경로 매개변수 u의 3D 위치(레일 윗면)와 up 벡터다."""
    (x, y), (hx, hy), segment, t = track_base(u)
    lengths, _, _ = track_segments()
    lateral = 0.0
    if segment == 2:
        window = math.sin(math.pi * t / lengths[2]) ** 2
        lateral = TRACK_SBEND_AMPLITUDE * math.sin(2.0 * math.pi * t / TRACK_SBEND_WAVELENGTH) * window
    # 평면 법선(진행 방향을 수평으로 90° 돌린 쪽 — UE 오른쪽)으로 민다.
    rx, ry = -hy, hx
    x += lateral * rx
    y += lateral * ry
    z = TRACK_RAIL_HEIGHT
    for hill_segment, start, length, height in TRACK_HILLS:
        if segment == hill_segment and start <= t <= start + length:
            z += height * math.sin(math.pi * (t - start) / length) ** 2
    up = (0.0, 0.0, 1.0)
    if segment in (1, 3):
        ramp = smootherstep(min(t, lengths[segment] - t) / TRACK_BANK_RAMP)
        bank = math.radians(TRACK_BANK_DEGREES) * ramp
        center = (TRACK_STRAIGHT * 0.5 if segment == 1 else -TRACK_STRAIGHT * 0.5, 0.0)
        ix, iy = center[0] - x, center[1] - y
        inside = math.hypot(ix, iy)
        up = (math.sin(bank) * ix / inside, math.sin(bank) * iy / inside, math.cos(bank))
    return (x, y, z), up


def track_markers():
    """정차점·터널 출구·터널 안쪽 끝의 경로 매개변수다."""
    tunnel_end = TRACK_TUNNEL_START
    exit_u = tunnel_end + TUNNEL_LENGTH
    return exit_u - STATION_STOP_FROM_EXIT, exit_u, tunnel_end


def track_control_points():
    """스플라인 점이다: 정차점이 0번, 터널 출구·안쪽 끝도 점이다(맵 코드가 그 점의 거리를 읽는다).
    (경로 u 목록, 출구 점 index, 안쪽 끝 점 index)."""
    _, _, total = track_segments()
    stop, exit_u, tunnel_end = track_markers()
    count = round(total / TRACK_POINT_SPACING)
    params = [(stop + total * i / count) % total for i in range(count)]
    for marker in (exit_u, tunnel_end):
        params.append(marker % total)
    params = sorted(set(params), key=lambda u: (u - stop) % total)
    # 표식과 너무 가까운(점 간격의 4분의 1 안) 일반 점은 뺀다(짧은 구간은 CurveAuto 접선을 흔든다).
    markers = {stop % total, exit_u % total, tunnel_end % total}
    kept = []
    for u in params:
        near_marker = any(min(abs(u - m), total - abs(u - m)) < TRACK_POINT_SPACING * 0.25
                          for m in markers if m != u)
        if u in markers or not near_marker:
            kept.append(u)
    return kept, kept.index(exit_u % total), kept.index(tunnel_end % total)


def track_samples():
    """검사용 표본이다: (궤도 거리, 위치, 진행 방향 수평 단위 벡터) — 정차점에서 시작한다."""
    _, _, total = track_segments()
    stop, _, _ = track_markers()
    steps = int(total / TRACK_SAMPLE_STEP)
    samples = []
    distance = 0.0
    previous = None
    for i in range(steps + 1):
        u = stop + total * i / steps
        point, _ = track_point(u)
        if previous is not None:
            distance += math.dist(point, previous)
        samples.append((distance, point, u))
        previous = point
    return samples


def track_distance_of(samples, u_target):
    _, _, total = track_segments()
    stop, _, _ = track_markers()
    wanted = (u_target - stop) % total
    best = min(samples, key=lambda s: abs(((s[2] - stop) % total) - wanted))
    return best[0]


def exhibit_positions(samples):
    """전시물 구체 중심이다(검사용 — 맵 코드는 스플라인 거리로 같은 규칙을 쓴다)."""
    length = samples[-1][0]
    _, exit_u, tunnel_end = track_markers()
    zone_start = track_distance_of(samples, exit_u) + STATION_MARGIN
    zone_end = track_distance_of(samples, tunnel_end) - STATION_MARGIN
    spacing = (zone_end - zone_start) / len(EXHIBIT_SEQUENCE)
    positions = []
    index = 0
    for k in range(len(EXHIBIT_SEQUENCE)):
        target = zone_start + (k + 0.5) * spacing
        while index + 1 < len(samples) and samples[index + 1][0] < target:
            index += 1
        a = samples[index]
        b = samples[min(index + 1, len(samples) - 1)]
        dx, dy = b[1][0] - a[1][0], b[1][1] - a[1][1]
        norm = math.hypot(dx, dy) or 1.0
        rx, ry = -dy / norm, dx / norm
        side = -1.0 if k % 2 == 0 else 1.0
        center = (a[1][0] + side * EXHIBIT_SIDE_OFFSET * rx, a[1][1] + side * EXHIBIT_SIDE_OFFSET * ry,
                  a[1][2] + EXHIBIT_SPHERE_ABOVE_RAIL)
        positions.append((target, center))
    return positions, spacing, length


def validate_track():
    """궤도·전시물 자리를 검사한다(20.24절). 어기면 아무 파일도 쓰지 않고 멈춘다."""
    samples = track_samples()
    length = samples[-1][0]

    def cyclic(a, b):
        d = abs(a - b) % length
        return min(d, length - d)

    stride = 10
    coarse = samples[::stride]
    for i, (si, pi, _) in enumerate(coarse):
        if pi[2] < 0.0:
            sys.exit(f"make_showcase.py: the coaster track goes below the floor at {si:.0f} cm")
        for sj, pj, _ in coarse[i + 1:]:
            if cyclic(si, sj) > TRACK_SEPARATION_SKIP and math.dist(pi, pj) < TRACK_MIN_SEPARATION:
                sys.exit(f"make_showcase.py: coaster track parts at {si:.0f} and {sj:.0f} cm are "
                         f"{math.dist(pi, pj):.0f} cm apart (at least {TRACK_MIN_SEPARATION:.0f})")
    for i in range(4, len(samples) - 4, 4):
        a, b, c = samples[i - 4][1], samples[i][1], samples[i + 4][1]
        ab = math.dist(a[:2], b[:2])
        bc = math.dist(b[:2], c[:2])
        ac = math.dist(a[:2], c[:2])
        cross = abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))
        if cross > 1e-6:
            radius = ab * bc * ac / (2.0 * cross)
            if radius < TRACK_MIN_RADIUS:
                sys.exit(f"make_showcase.py: the coaster track turns with a {radius:.0f} cm radius at "
                         f"{samples[i][0]:.0f} cm (at least {TRACK_MIN_RADIUS:.0f})")
    positions, spacing, _ = exhibit_positions(samples)
    for distance, center in positions:
        for s, p, _ in coarse:
            if cyclic(s, distance) > EXHIBIT_TRACK_SKIP and math.dist(center, p) < EXHIBIT_MIN_TRACK_DISTANCE:
                sys.exit(f"make_showcase.py: the exhibit at {distance:.0f} cm stands "
                         f"{math.dist(center, p):.0f} cm from the track at {s:.0f} cm "
                         f"(at least {EXHIBIT_MIN_TRACK_DISTANCE:.0f})")
    return length, spacing


def track_header():
    """맵 코드(MaterialShowcase.cpp)가 쓰는 궤도 헤더다(20.24절)."""
    params, exit_index, tunnel_index = track_control_points()
    points = [track_point(u) for u in params]
    samples = track_samples()
    xs = [p[1][0] for p in samples]
    ys = [p[1][1] for p in samples]
    _, exit_u, tunnel_end = track_markers()
    (exit_x, axis_y), _, _, _ = track_base(exit_u)
    (inner_x, _), _, _, _ = track_base(tunnel_end)
    lines = [
        "#pragma once",
        "",
        "// Generated by Programs/Sandbox/TestContent/Sources/Showcase/make_showcase.py — do not edit.",
        "// Roller coaster track of the material showcase (Docs/Design/MaterialSystem/20-Showcase.ko.md 20.24).",
        "",
        "#include <Base/Types.h>",
        "",
        "namespace sandbox::showcase_track {",
        "",
        f"inline constexpr rocks::uint32 PointCount = {len(points)};",
        "// Spline points (cm, UE coordinates, rail top) and their up vectors (banking). Point 0 is the",
        "// station stop; the spline is a closed loop.",
        "inline constexpr double Points[PointCount][3] = {",
    ]
    for (x, y, z), _ in points:
        lines.append(f"    {{{x:.1f}, {y:.1f}, {z:.1f}}},")
    lines += ["};", "", "inline constexpr double UpVectors[PointCount][3] = {"]
    for _, (x, y, z) in points:
        lines.append(f"    {{{x:.6f}, {y:.6f}, {z:.6f}}},")
    lines += [
        "};",
        "",
        "// Spline points at the tunnel exit and at the tunnel inner end (the train enters there).",
        f"inline constexpr rocks::uint32 TunnelExitPoint = {exit_index};",
        f"inline constexpr rocks::uint32 TunnelEntryPoint = {tunnel_index};",
        "// Station tunnel axis: it runs along +X at this Y from the inner end to the exit.",
        f"inline constexpr double TunnelInnerEndX = {inner_x:.1f};",
        f"inline constexpr double TunnelExitX = {exit_x:.1f};",
        f"inline constexpr double TunnelAxisY = {axis_y:.1f};",
        f"inline constexpr double RailHeightAtStation = {TRACK_RAIL_HEIGHT:.1f};",
        "// Bounds of the course in the XY plane.",
        f"inline constexpr double CourseMinX = {min(xs):.1f};",
        f"inline constexpr double CourseMaxX = {max(xs):.1f};",
        f"inline constexpr double CourseMinY = {min(ys):.1f};",
        f"inline constexpr double CourseMaxY = {max(ys):.1f};",
        "// Exhibits: no exhibit within this distance before and after the tunnel, horizontal distance",
        "// from the track, and sphere center height above the rail top.",
        f"inline constexpr double StationMargin = {STATION_MARGIN:.1f};",
        f"inline constexpr double ExhibitSideOffset = {EXHIBIT_SIDE_OFFSET:.1f};",
        f"inline constexpr double ExhibitSphereAboveRail = {EXHIBIT_SPHERE_ABOVE_RAIL:.1f};",
        "",
        "} // namespace sandbox::showcase_track",
        "",
    ]
    return "\n".join(lines)


TEXTURES = [
    # (이름, 원천 파일, import 설정). 원천 파일이 None이면 import 설정이 원천을 준다(cube·배열).
    ("T_ShowcaseLabels", "T_ShowcaseLabels.png", ["--compressionSettings=BC7", "--srgb=false"]),
    ("T_ShowcaseFloor", "T_ShowcaseFloor.png", []),
    ("T_ShowcaseTiles", "T_ShowcaseTiles.png", []),
    ("T_ShowcaseTilesN", "T_ShowcaseTilesN.png", ["--compressionSettings=Normalmap"]),
    ("T_ShowcaseTilesH", "T_ShowcaseTilesH.png", ["--compressionSettings=Grayscale",
                                                  "--srgb=false"]),
    ("T_ShowcaseHatching", "T_ShowcaseHatching.png", ["--compressionSettings=BC7",
                                                      "--srgb=false"]),
    ("TV_ShowcaseGyroid", "TV_ShowcaseGyroid.png",
     [f"--volume-tile={VOLUME_SIZE}x{VOLUME_SIZE}"]),
]

# Surface Toon 재질의 profile이다: (이름, asset-new 대입). ramp는 비워 UE 기본 ramp를 쓴다.
TOON_PROFILES = [
    ("TP_ShowcaseToon", []),
    ("TP_ShowcaseHatching", [f"hatchingTexture={GAME_ROOT}/Textures/T_ShowcaseHatching",
                             "hatchingStrength=1", "shadowExtinction=20"]),
]

MESHES = [
    ("SM_ShowcaseSphere", "SM_ShowcaseSphere.glb", make_sphere),
    ("SM_ShowcasePedestal", "SM_ShowcasePedestal.glb", make_pedestal),
    ("SM_ShowcasePlaque", "SM_ShowcasePlaque.glb", make_plaque),
]


def label_name(material):
    """전시물 머티리얼 이름에서 이름표 인스턴스 이름을 만든다(MI_Gold → MI_Label_Gold)."""
    for prefix in ("MI_", "M_"):
        if material.startswith(prefix):
            return "MI_Label_" + material[len(prefix):]
    raise ValueError(f"make_showcase.py: unexpected material name {material}")


def validate_exhibits():
    """전시물 표를 쓰기 전에 검사한다: 줄마다 칸 수가 같고, 이름표 atlas 칸(LABEL_COLUMNS ×
    LABEL_ROWS) 안에 들어가고, 머티리얼마다 builder 함수가 다르다. 어기면 아무것도 쓰지 않고
    멈춘다(넘친 칸은 PIL이 조용히 잘라 다른 칸을 읽는 이름표가 된다. 같은 이름의 def가 둘이면
    Python이 앞 것을 조용히 덮어써 두 머티리얼이 같은 그래프가 된다)."""
    builders = {}
    for name, builder in MATERIALS:
        if builder in builders:
            sys.exit(f"make_showcase.py: {name} and {builders[builder]} share the builder "
                     f"{builder.__name__} (a later def with the same name replaced an earlier one)")
        builders[builder] = name
    theme_columns = len(EXHIBIT_THEMES[0])
    if any(len(theme) != theme_columns for theme in EXHIBIT_THEMES):
        sys.exit("make_showcase.py: every exhibit theme needs the same number of exhibits")
    columns = len(EXHIBIT_ROWS[0])
    if any(len(row) != columns for row in EXHIBIT_ROWS):
        sys.exit("make_showcase.py: every exhibit row needs the same number of columns")
    for index, (material, _, _) in enumerate(EXHIBIT_SEQUENCE):
        if material not in TRANSPARENT_MATERIALS:
            continue
        for other_index in (index - 2, index + 2):
            if 0 <= other_index < len(EXHIBIT_SEQUENCE):
                other = EXHIBIT_SEQUENCE[other_index][0]
                if other in TRANSPARENT_MATERIALS:
                    sys.exit(f"make_showcase.py: transparent exhibits {material} and {other} "
                             f"stand next to each other on the same side of the track (20.24 needs "
                             f"opaque exhibits between them)")
    count = sum(len(row) for row in EXHIBIT_ROWS)
    capacity = LABEL_COLUMNS * LABEL_ROWS
    if count > capacity:
        sys.exit(f"make_showcase.py: {count} exhibits do not fit the {LABEL_COLUMNS} x "
                 f"{LABEL_ROWS} label atlas ({capacity} cells)")


def exhibits():
    result = []
    index = 0
    for material, title, subtitle in EXHIBIT_SEQUENCE:
        result.append({"material": material, "title": title, "subtitle": subtitle,
                       "cell": (index % LABEL_COLUMNS, index // LABEL_COLUMNS)})
        index += 1
    return result


def write_text(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def import_script(items):
    lines = [
        "#!/usr/bin/env bash",
        "# Import commands generated by make_showcase.py (do not edit). Run from anywhere: it uses",
        "# RocksCommandlet from the repository root to delete and rebuild Content/Showcase. Asset ids",
        "# are fixed, so running it again gives the same assets.",
        "set -euo pipefail",
        'here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'repo="$(cd "$here/../../../../.." && pwd)"',
        'cd "$repo"',
        'tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"',
        "project=Programs/Sandbox/TestContent",
        "src=Programs/Sandbox/TestContent/Sources/Showcase",
        'run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }',
        'rm -rf "$project/Content/Showcase"',
    ]
    lines += items
    return "\n".join(lines) + "\n"


def main():
    # 표·궤도 검사가 먼저다(어기면 아무 파일도 쓰지 않는다).
    validate_exhibits()
    track_length, exhibit_spacing = validate_track()
    os.makedirs(os.path.join(HERE, "Materials"), exist_ok=True)
    commands = []
    for name, file_name, builder in MESHES:
        write_glb(os.path.join(HERE, file_name), name, *builder())
        commands.append(f'run asset-import {GAME_ROOT}/Meshes/{name} "$src/{file_name}" '
                        f"--asset-id={asset_id(name)}")

    entries = exhibits()
    write_label_atlas(os.path.join(HERE, "T_ShowcaseLabels.png"), entries)
    write_floor_texture(os.path.join(HERE, "T_ShowcaseFloor.png"))
    write_tile_textures(os.path.join(HERE, "T_ShowcaseTiles.png"),
                        os.path.join(HERE, "T_ShowcaseTilesN.png"),
                        os.path.join(HERE, "T_ShowcaseTilesH.png"))
    write_hatching_texture(os.path.join(HERE, "T_ShowcaseHatching.png"))
    write_volume_tiles(os.path.join(HERE, "TV_ShowcaseGyroid.png"))
    for name, file_name, settings in TEXTURES:
        extra = "".join(" " + s for s in settings)
        commands.append(f'run asset-import {GAME_ROOT}/Textures/{name} "$src/{file_name}" '
                        f"--asset-id={asset_id(name)}{extra}")

    # cube·배열은 원천이 여럿이라 위치 인자 원천 없이 --cube=·--array=로 준다.
    faces = write_cube_faces("TC_ShowcaseStudio")
    cube = ",".join(f"{face}:$src/{file}" for face, file in faces)
    commands.append(f'run asset-import {GAME_ROOT}/Textures/TC_ShowcaseStudio "--cube={cube}" '
                    f"--asset-id={asset_id('TC_ShowcaseStudio')}")
    layers = ",".join(f"$src/{file}" for file in write_array_layers("TA_ShowcaseLayers"))
    commands.append(f'run asset-import {GAME_ROOT}/Textures/TA_ShowcaseLayers "--array={layers}" '
                    f"--asset-id={asset_id('TA_ShowcaseLayers')}")

    # profile을 참조하는 머티리얼보다 먼저 만든다.
    for name, values in TOON_PROFILES:
        commands.append(" ".join([f"run asset-new ToonProfile {GAME_ROOT}/Profiles/{name}",
                                  f"--asset-id={asset_id(name)}"] + values))

    for name, builder in MATERIALS:
        g = Graph(name)
        comment, props = builder(g)
        write_text(os.path.join(HERE, "Materials", name + ".rmaterial"),
                   g.document("Material showcase (MaterialSystem 20.4): " + comment, props))
        commands.append(f'run asset-import {GAME_ROOT}/Materials/{name} '
                        f'"$src/Materials/{name}.rmaterial" --asset-id={asset_id(name)}')

    standard = asset_id("M_ShowcaseStandard")

    def key(i, field, name):
        return [f"'{field}[{i}]={{}}'",
                f"'{field}[{i}].key.ownerAssetId={standard}'",
                f"'{field}[{i}].key.parameterId={param_id('M_ShowcaseStandard', name)}'"]

    for name, color, metallic, roughness, specular in STANDARD_INSTANCES:
        args = [f"parent={GAME_ROOT}/Materials/M_ShowcaseStandard"]
        args += key(0, "vectorOverrides", "BaseColor")
        args += [f"'vectorOverrides[0].value.r={color[0]}'",
                 f"'vectorOverrides[0].value.g={color[1]}'",
                 f"'vectorOverrides[0].value.b={color[2]}'",
                 "'vectorOverrides[0].value.a=1'"]
        for i, (param, value) in enumerate((("Metallic", metallic), ("Roughness", roughness),
                                            ("Specular", specular))):
            args += key(i, "scalarOverrides", param)
            args += [f"'scalarOverrides[{i}].value={value}'"]
        commands.append(f"run asset-new MaterialInstance {GAME_ROOT}/Materials/{name} " +
                        " ".join(args))

    eye = asset_id("M_ShowcaseEye")

    def eye_key(i, field, name):
        return [f"'{field}[{i}]={{}}'",
                f"'{field}[{i}].key.ownerAssetId={eye}'",
                f"'{field}[{i}].key.parameterId={param_id('M_ShowcaseEye', name)}'"]

    for name, inner, outer, scalars in EYE_INSTANCES:
        args = [f"parent={GAME_ROOT}/Materials/M_ShowcaseEye"]
        for i, (param, color) in enumerate((("IrisInner", inner), ("IrisOuter", outer))):
            args += eye_key(i, "vectorOverrides", param)
            args += [f"'vectorOverrides[{i}].value.r={color[0]}'",
                     f"'vectorOverrides[{i}].value.g={color[1]}'",
                     f"'vectorOverrides[{i}].value.b={color[2]}'",
                     f"'vectorOverrides[{i}].value.a=1'"]
        for i, (param, value) in enumerate(scalars.items()):
            args += eye_key(i, "scalarOverrides", param)
            args += [f"'scalarOverrides[{i}].value={value}'"]
        commands.append(f"run asset-new MaterialInstance {GAME_ROOT}/Materials/{name} " +
                        " ".join(args))

    hair = asset_id("M_ShowcaseHair")

    def hair_key(i, field, name):
        return [f"'{field}[{i}]={{}}'",
                f"'{field}[{i}].key.ownerAssetId={hair}'",
                f"'{field}[{i}].key.parameterId={param_id('M_ShowcaseHair', name)}'"]

    for name, look, scalars in HAIR_INSTANCES:
        color = hair_color(look)
        args = [f"parent={GAME_ROOT}/Materials/M_ShowcaseHair"]
        args += hair_key(0, "vectorOverrides", "HairColor")
        args += [f"'vectorOverrides[0].value.r={color[0]}'",
                 f"'vectorOverrides[0].value.g={color[1]}'",
                 f"'vectorOverrides[0].value.b={color[2]}'",
                 "'vectorOverrides[0].value.a=1'"]
        for i, (param, value) in enumerate(scalars.items()):
            args += hair_key(i, "scalarOverrides", param)
            args += [f"'scalarOverrides[{i}].value={value}'"]
        commands.append(f"run asset-new MaterialInstance {GAME_ROOT}/Materials/{name} " +
                        " ".join(args))

    thin = asset_id("M_ShowcaseThin")

    def thin_key(i, field, name):
        return [f"'{field}[{i}]={{}}'",
                f"'{field}[{i}].key.ownerAssetId={thin}'",
                f"'{field}[{i}].key.parameterId={param_id('M_ShowcaseThin', name)}'"]

    for name, vectors, scalars in THIN_INSTANCES:
        args = [f"parent={GAME_ROOT}/Materials/M_ShowcaseThin"]
        for i, (param, color) in enumerate(vectors.items()):
            args += thin_key(i, "vectorOverrides", param)
            args += [f"'vectorOverrides[{i}].value.r={color[0]}'",
                     f"'vectorOverrides[{i}].value.g={color[1]}'",
                     f"'vectorOverrides[{i}].value.b={color[2]}'",
                     f"'vectorOverrides[{i}].value.a=1'"]
        for i, (param, value) in enumerate(scalars.items()):
            args += thin_key(i, "scalarOverrides", param)
            args += [f"'scalarOverrides[{i}].value={value}'"]
        commands.append(f"run asset-new MaterialInstance {GAME_ROOT}/Materials/{name} " +
                        " ".join(args))

    water = asset_id("M_ShowcaseWater")

    def water_key(i, field, name):
        return [f"'{field}[{i}]={{}}'",
                f"'{field}[{i}].key.ownerAssetId={water}'",
                f"'{field}[{i}].key.parameterId={param_id('M_ShowcaseWater', name)}'"]

    for name, vectors, scalars in WATER_INSTANCES:
        args = [f"parent={GAME_ROOT}/Materials/M_ShowcaseWater"]
        for i, (param, color) in enumerate(vectors.items()):
            args += water_key(i, "vectorOverrides", param)
            args += [f"'vectorOverrides[{i}].value.r={color[0]}'",
                     f"'vectorOverrides[{i}].value.g={color[1]}'",
                     f"'vectorOverrides[{i}].value.b={color[2]}'",
                     f"'vectorOverrides[{i}].value.a=1'"]
        for i, (param, value) in enumerate(scalars.items()):
            args += water_key(i, "scalarOverrides", param)
            args += [f"'scalarOverrides[{i}].value={value}'"]
        commands.append(f"run asset-new MaterialInstance {GAME_ROOT}/Materials/{name} " +
                        " ".join(args))

    label = asset_id("M_ShowcaseLabel")
    for entry in entries:
        col, row = entry["cell"]
        args = [f"parent={GAME_ROOT}/Materials/M_ShowcaseLabel"]
        for i, (param, value) in enumerate((("LabelColumn", col), ("LabelRow", row))):
            args += [f"'scalarOverrides[{i}]={{}}'",
                     f"'scalarOverrides[{i}].key.ownerAssetId={label}'",
                     f"'scalarOverrides[{i}].key.parameterId={param_id('M_ShowcaseLabel', param)}'",
                     f"'scalarOverrides[{i}].value={value}'"]
        commands.append(f"run asset-new MaterialInstance "
                        f"{GAME_ROOT}/Materials/{label_name(entry['material'])} " + " ".join(args))

    write_text(os.path.join(HERE, "import_showcase.sh"), import_script(commands))
    write_text(EXHIBITS_HEADER, exhibits_header())
    write_text(TRACK_HEADER, track_header())
    print(f"make_showcase.py: coaster track {track_length / 100.0:.1f} m, exhibits every "
          f"{exhibit_spacing:.0f} cm")
    print(f"make_showcase.py: wrote {len(MESHES)} meshes, {len(TEXTURES) + 2} textures, "
          f"{len(MATERIALS)} materials, "
          f"{len(STANDARD_INSTANCES) + len(EYE_INSTANCES) + len(HAIR_INSTANCES) + len(THIN_INSTANCES)} "
          f"+ {len(WATER_INSTANCES)} "
          f"+ {len(entries)} "
          f"instances")


def exhibits_header():
    """맵 코드(MaterialShowcase.cpp)가 쓰는 전시물 표다. 줄·칸 수와 에셋 경로가 이 생성기와
    따로 놀지 않게 여기서 만든다."""
    lines = [
        "#pragma once",
        "",
        "// Generated by Programs/Sandbox/TestContent/Sources/Showcase/make_showcase.py — do not edit.",
        "// Exhibit table of the material showcase (Docs/Design/MaterialSystem/20-Showcase.ko.md).",
        "",
        "#include <Base/Types.h>",
        "",
        "namespace sandbox {",
        "",
        "struct MaterialShowcaseExhibit {",
        "    const char* material;",
        "    const char* label;",
        "};",
        "",
        "// Exhibits in track order (index 0 is the first after the station; even indices stand left).",
        f"inline constexpr rocks::uint32 MaterialShowcaseExhibitCount = {len(EXHIBIT_SEQUENCE)};",
        f"inline constexpr rocks::uint32 MaterialShowcaseThemeSize = {len(EXHIBIT_THEMES[0])};",
        "",
        "inline constexpr MaterialShowcaseExhibit",
        "    MaterialShowcaseExhibits[MaterialShowcaseExhibitCount] = {",
    ]
    for material, _, _ in EXHIBIT_SEQUENCE:
        # clang-format 모양 그대로다: 100열에 들어가면 한 줄, 아니면 둘째 경로를 내린다.
        first = f'"{GAME_ROOT}/Materials/{material}",'
        second = f'"{GAME_ROOT}/Materials/{label_name(material)}"}},'
        one_line = f"        {{{first} {second}"
        if len(one_line) <= 100:
            lines.append(one_line)
        else:
            lines.append(f"        {{{first}")
            lines.append(f"         {second}")
    lines += ["};", "", "} // namespace sandbox", ""]
    return "\n".join(lines)


if __name__ == "__main__":
    main()
