#!/usr/bin/env python3
# 텍스처 스트리밍 화면 시험의 콘텐츠 생성기다(Docs/Design/TextureStreaming 5.9.2절).
#
# 이 폴더에 메시(*.glb), 텍스처(*.dds), 머티리얼 소스(Materials/*.rmaterial), 임포트 명령
# (import_streaming.sh)을 만들고, 장면 코드가 쓰는 표(TextureStreamingPanels.h)를 쓴다. 출력은 입력이 같으면 byte까지 같다(id는
# 이름에서 uuid5로 정한다).
#
# 텍스처는 mip마다 색이 다르다. 그림의 색만 보고 어느 mip을 읽었는지 안다. mip 하나는 밝기가 다른 네
# 칸이라 뒤집히거나 밀린 것도 드러난다. 텍스처마다 스트리밍하지 않는 짝(이름 뒤에 _Whole)을 만든다.
#
# 사용: python Programs/Sandbox/TestContent/Sources/TextureStreaming/make_streaming.py
#       bash Programs/Sandbox/TestContent/Sources/TextureStreaming/import_streaming.sh
# 필요: Python 3.10+.

import math
import os
import struct
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "Tools", "Material"))
sys.path.insert(0, os.path.join(REPO, "Tools", "Mesh"))

from glb_writer import write_glb
from material_graph import MaterialGraph, write_text

ID_NAMESPACE = uuid.UUID("0b7d6c52-3f0e-4d3a-8f55-6a1d2c9e7b40")
GAME_ROOT = "/Game/TextureStreaming"
PANELS_HEADER = os.path.join(REPO, "Programs", "Sandbox", "Private", "TextureStreamingPanels.h")

# mip마다의 색(sRGB 8-bit)이다. 이웃한 mip끼리 멀리 떨어진 색을 골랐다. 마지막 색 뒤로는 되풀이한다.
MIP_COLORS = [
    (230, 40, 40), (40, 200, 60), (50, 80, 230), (230, 210, 40), (200, 50, 210), (40, 210, 210),
    (240, 130, 30), (130, 70, 220), (120, 220, 130), (240, 130, 170), (180, 180, 180),
]
# 네 칸(왼쪽 위, 오른쪽 위, 왼쪽 아래, 오른쪽 아래)의 밝기다.
QUADRANTS = (1.0, 0.8, 0.6, 0.4)

DXGI_RGBA8_SRGB = 29
DDS_TEXTURE2D = 3
DDS_TEXTURE3D = 4


def guid(*parts):
    return str(uuid.uuid5(ID_NAMESPACE, ":".join(str(p) for p in parts)))


# ---------------------------------------------------------------------------
# 텍스처
# ---------------------------------------------------------------------------

def mip_count(*sizes):
    return max(sizes).bit_length()


def mask_image(size, mip):
    """마스크 mip 하나다. 8 x 8칸 체커의 알파이고, mip 4부터는 뚫린 칸이 서로 바뀐다. 상주 꼬리만으로
    그린 그림자는 다 올라온 뒤의 그림자와 반대 모양이 된다."""
    cell = max(size // 8, 1)
    texel = [b"\xc0\xc0\xc0\x00", b"\xc0\xc0\xc0\xff"]
    return b"".join(texel[(x // cell + y // cell + (1 if mip >= 4 else 0)) % 2]
                    for y in range(size) for x in range(size))


def mip_image(width, height, mip, slice_scale):
    """mip 하나의 RGBA8이다. 크기가 1인 축에는 앞 칸만 남는다."""
    def texel(quadrant):
        color = MIP_COLORS[mip % len(MIP_COLORS)]
        scale = QUADRANTS[quadrant] * slice_scale
        return bytes(int(c * scale + 0.5) for c in color) + b"\xff"

    left = max(width // 2, 1)
    top = max(height // 2, 1)
    upper = texel(0) * left + texel(1) * (width - left)
    lower = texel(2) * left + texel(3) * (width - left)
    return upper * top + lower * (height - top)


def slice_scale(index, count):
    # 면마다 밝기가 다르다: 첫 면이 1, 마지막 면이 0.5다.
    return 1.0 if count == 1 else 1.0 - 0.5 * index / (count - 1)


def write_dds(name, width, height, array=1, depth=1, mask=False):
    """DX10 헤더의 비압축 DDS다. 배열은 면마다 mip 사슬, 3D는 mip마다 모든 깊이 면이다."""
    mips = mip_count(width, height, depth)
    extent = lambda size, mip: max(size >> mip, 1)
    body = []
    if mask:
        body = [mask_image(extent(width, mip), mip) for mip in range(mips)]
    elif depth > 1:
        for mip in range(mips):
            planes = extent(depth, mip)
            for z in range(planes):
                body.append(mip_image(extent(width, mip), extent(height, mip), mip,
                                      slice_scale(z, planes)))
    else:
        for layer in range(array):
            for mip in range(mips):
                body.append(mip_image(extent(width, mip), extent(height, mip), mip,
                                      slice_scale(layer, array)))

    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x8 | (0x800000 if depth > 1 else 0)
    header = struct.pack("<7I44x", 124, flags, height, width, width * 4, depth, mips)
    header += struct.pack("<2I4s5I", 32, 0x4, b"DX10", 0, 0, 0, 0, 0)
    header += struct.pack("<5I", 0x1000 | 0x400000 | 0x8, 0x200000 if depth > 1 else 0, 0, 0, 0)
    dimension = DDS_TEXTURE3D if depth > 1 else DDS_TEXTURE2D
    header += struct.pack("<5I", DXGI_RGBA8_SRGB, dimension, 0, array, 0)
    with open(os.path.join(HERE, name + ".dds"), "wb") as f:
        f.write(b"DDS " + header + b"".join(body))


# 소스 파일: 이름 → (폭, 높이, 면 수, 깊이).
SOURCES = {
    "MipColors": (1024, 1024, 1, 1),
    "MipColorsWide": (1024, 256, 1, 1),
    "MipColorsUneven": (600, 1000, 1, 1),
    "MipColorsArray": (256, 256, 4, 1),
    "MipColorsVolume": (128, 128, 1, 32),
    "MipMask": (1024, 1024, 1, 1),
}
# 엔진이 늘 상주시키는 가장 작은 mip의 수다(TextureStreaming 3.1절).
TAIL_MIPS = 7

# ---------------------------------------------------------------------------
# 메시
# ---------------------------------------------------------------------------

# 한 변 1 m인 판이다. 원점이 가운데이고 앞면이 엔진 -X(카메라 쪽)를 본다. u는 오른쪽, v는 아래다.
MESHES = {"SM_StreamPanel": 1, "SM_StreamPanelPolyte": 8}


def write_panel_mesh(name, cells):
    positions, normals, uvs, indices = [], [], [], []
    for row in range(cells + 1):
        for column in range(cells + 1):
            u, v = column / cells, row / cells
            # 임포터는 파일의 (x, y, z)를 엔진의 (x, z, y)로 옮긴다.
            positions.append((0.0, 0.5 - v, u - 0.5))
            normals.append((-1.0, 0.0, 0.0))
            uvs.append((u, v))
    for row in range(cells):
        for column in range(cells):
            corner = row * (cells + 1) + column
            below = corner + cells + 1
            indices += [below, below + 1, corner + 1, below, corner + 1, corner]
    write_glb(os.path.join(HERE, name + ".glb"), name, positions, normals, uvs, indices,
              "Rocks make_streaming.py")

# ---------------------------------------------------------------------------
# 머티리얼
# ---------------------------------------------------------------------------

PARAMETER = "Map"
CLASS_NODES = {
    "Texture2D": "TextureSampleParameter2D",
    "Texture2DArray": "TextureSampleParameter2DArray",
    "VolumeTexture": "TextureSampleParameterVolume",
}
LOAD_HLSL = "return Map.Load(int3(int2(frac(UV) * float2(1024.0, 1024.0)), 0)).rgb;"


def parameter(g, panel):
    return {"texture": {"assetId": guid("asset", panel.texture), "expectedClass": panel.texture_class},
            "samplerType": "Color", "parameterName": PARAMETER,
            "parameterId": guid(g.name, "param", PARAMETER)}


def sample(g, panel, coordinates, **settings):
    node = CLASS_NODES[panel.texture_class]
    made = g.add("Material." + node, node + "Properties",
                 {**parameter(g, panel), "samplerSource": "FromTextureAsset", **settings})
    g.link(coordinates, made, "Coordinates")
    return made


def texture_object(g, panel):
    return g.add("Material.TextureObjectParameter", "TextureObjectParameterProperties",
                 parameter(g, panel))


def panel_uv(g, panel):
    """판의 UV다. 텍스처의 일부만 보이는 판은 가운데를 보아 네 칸이 모두 나오게 한다."""
    uv = g.uv(panel.tiling, panel.tiling)
    return g.add_(uv, 0.5 - panel.tiling / 2) if panel.tiling < 1.0 else uv


def panel_color(g, panel):
    uv = panel_uv(g, panel)
    if panel.kind == "load":
        return g.custom("Load the largest mip", LOAD_HLSL, "Float3", Map=texture_object(g, panel),
                        UV=uv)
    if panel.kind == "gather":
        # 이름이 있는 파라미터 샘플은 gather를 쓰지 않는다(UE와 같다). 텍스처를 핀으로 받는 노드로 읽는다.
        made = g.add("Material.TextureSample", "TextureSampleProperties",
                     {"samplerType": "Color", "samplerSource": "FromTextureAsset",
                      "gatherMode": "Red"})
        g.link(texture_object(g, panel), made, "TextureObject")
        g.link(uv, made, "Coordinates")
        return made["RGB"]
    if panel.texture_class != "Texture2D":
        # 배열은 셋째 좌표가 면의 번호이고, 3D는 깊이의 비율이다.
        uv = g.append(uv, 2.0 if panel.texture_class == "Texture2DArray" else 0.25)
    if panel.kind.startswith("mip"):
        return sample(g, panel, uv, mipValueMode="MipLevel",
                      constMipValue=int(panel.kind[3:]))["RGB"]
    return sample(g, panel, uv)["RGB"]


# ---------------------------------------------------------------------------
# 판
# ---------------------------------------------------------------------------

# 화면은 1280 x 720, 수평 화각 90도다. 판은 180픽셀 칸 7열 x 4행에 하나씩 놓인다.
HALF_SCREEN = 640.0
CELL = 180.0
COLUMNS = 7
ROWS = 4


class Panel:
    """화면 한 칸의 판이다. UV 한 번이 span cm다. 한 변은 거리의 0.25배(size를 주면 그 cm)이고, 그러면
    세운 판은 칸 가운데의 160 x 160픽셀을 채운다. 눕힌 판은 그 안에 들어야 한다(check_place)."""

    def __init__(self, name, source, distance, texture=None, texture_class="Texture2D", span=200.0,
                 kind="sample", compression=None, tilt=0.0, size=None, place="Mesh"):
        self.name = name
        self.source = source
        self.distance = distance
        # 같은 텍스처를 나누어 쓰는 판은 그 이름을 준다.
        self.texture = "T_Stream" + (texture or name)
        self.texture_class = texture_class
        self.size = distance * 0.25 if size is None else size
        self.tiling = self.size / span
        self.span = span
        self.kind = kind
        self.compression = compression
        self.tilt = tilt
        # TextureStreamingPlace의 값이다.
        self.place = place

    def mips(self):
        return mip_count(*(SOURCES[self.source][i] for i in (0, 1, 3)))

    def sampled_mip(self):
        """필터가 읽는 가장 큰 mip의 번호다. 이 mip까지 상주하면 그림이 다 올라온 것과 같다."""
        if self.kind.startswith("mip"):
            return int(self.kind[3:])
        if self.kind != "sample":
            return 0
        texels = max(SOURCES[self.source][:2]) * self.distance / (HALF_SCREEN * self.span)
        return max(math.floor(math.log2(texels)), 0)

    def expected_mips(self, boost):
        """계획이 정해야 하는 mip 수다. 0이면 계획에 들지 않거나 식으로 정해지지 않는 것이다."""
        if self.name == "Uneven" or self.place in ("Hidden", "Masked"):
            return 0
        if self.kind.startswith("mip"):
            # 크기를 재지 않는 쓰임이라 모든 mip을 요구한다.
            return self.mips()
        if self.kind != "sample":
            return 0
        # 계획은 화면에서 UV 한 번이 덮는 픽셀 수에 0.71을 곱해 2의 거듭제곱으로 올린다(4.2절).
        nearest = min(p.distance / p.span for p in PANELS if p.texture == self.texture)
        texels = HALF_SCREEN / nearest * 0.71 * boost
        return min(max(math.ceil(math.log2(texels)) + 1, TAIL_MIPS), self.mips())


PANELS = [
    Panel("Near", "MipColors", 200.0),
    Panel("Middle", "MipColors", 800.0),
    Panel("Far", "MipColors", 3000.0),
    Panel("SharedNear", "MipColors", 200.0, texture="Shared"),
    Panel("SharedMiddle", "MipColors", 800.0, texture="Shared"),
    Panel("SharedFar", "MipColors", 3000.0, texture="Shared"),
    Panel("Wide", "MipColorsWide", 200.0),
    Panel("Uneven", "MipColorsUneven", 200.0),
    Panel("Array", "MipColorsArray", 800.0, texture_class="Texture2DArray"),
    Panel("Volume", "MipColorsVolume", 1600.0, texture_class="VolumeTexture"),
    # 가운데 열이다. 옆 열에서는 원근 때문에 기울어진 모양이 칸을 벗어난다.
    Panel("Tilted", "MipColors", 200.0, tilt=60.0, size=40.0),
    Panel("Compressed", "MipColors", 200.0, compression="BC7"),
    # 50 cm 판에 UV가 8번 되풀이된다.
    Panel("Tiled", "MipColors", 200.0, span=6.25),
    Panel("Instanced", "MipColors", 200.0, place="Instanced"),
    Panel("Polyte", "MipColors", 200.0, place="Polyte"),
    Panel("Mip0", "MipColors", 200.0, kind="mip0"),
    # 앞 판의 텍스처를 함께 써서, 다 올라온 화면에서 mip마다의 색을 읽게 한다.
    Panel("Mip1", "MipColors", 200.0, kind="mip1", texture="Mip0"),
    Panel("Mip3", "MipColors", 200.0, kind="mip3", texture="Mip0"),
    Panel("Mip4", "MipColors", 200.0, kind="mip4", texture="Mip0"),
    Panel("Mip2", "MipColors", 200.0, kind="mip2"),
    Panel("Mip5", "MipColors", 200.0, kind="mip5"),
    Panel("Gather", "MipColors", 800.0, kind="gather"),
    Panel("Load", "MipColors", 800.0, kind="load"),
    # 배열과 3D도 정한 mip을 상주 mip으로 바꾸는지 본다. 기본 설정의 두 판이 보여야 하는 색이기도 하다.
    Panel("ArrayMip1", "MipColorsArray", 800.0, texture_class="Texture2DArray", kind="mip1"),
    # 배열의 mip을 둘 내렸을 때 앞 판이 보여야 하는 색이다.
    Panel("ArrayMip2", "MipColorsArray", 800.0, texture_class="Texture2DArray", kind="mip2",
          texture="ArrayMip1"),
    Panel("VolumeMip1", "MipColorsVolume", 1600.0, texture_class="VolumeTexture", kind="mip1"),
    Panel("Masked", "MipMask", 200.0, place="Masked"),
    Panel("Hidden", "MipColors", 200.0, place="Hidden"),
]


PANEL_PIXELS = 160.0


def check_place(panel, x, y, z):
    """판의 네 꼭짓점이 칸 가운데의 160 x 160픽셀 안에 드는지 본다. 벗어나면 이웃 판을 가리거나 화면
    밖으로 나가 비교가 헛된다. 계획은 bounds까지의 거리로 mip을 정하므로, 옆으로 밀리거나 누운 만큼
    기대하는 mip 수가 달라지지 않는지도 본다."""
    if panel.place == "Hidden":
        return
    half = panel.size / 2
    angle = math.radians(panel.tilt)
    for side in (-half, half):
        for up in (-half, half):
            # 눕히면 위가 멀어진다.
            depth = x + up * math.sin(angle)
            right = (y + side) / depth * HALF_SCREEN - y / x * HALF_SCREEN
            above = (z + up * math.cos(angle)) / depth * HALF_SCREEN - z / x * HALF_SCREEN
            assert max(abs(right), abs(above)) <= PANEL_PIXELS / 2 + 1e-6, panel.name
    # 한 텍스처를 나누어 쓰면 가장 가까운 판이 정한다.
    decides = panel.distance / panel.span == min(p.distance / p.span for p in PANELS
                                                 if p.texture == panel.texture)
    if panel.kind == "sample" and panel.expected_mips(1.0) != 0 and decides:
        gap = lambda center, extent: max(abs(center) - extent, 0.0)
        nearest = math.hypot(gap(x, half * math.sin(angle)), gap(y, half),
                             gap(z, half * math.cos(angle)))
        for boost in (1.0, 2.0):
            texels = HALF_SCREEN / nearest * panel.span * 0.71 * boost
            mips = min(max(math.ceil(math.log2(texels)) + 1, TAIL_MIPS), panel.mips())
            assert mips == panel.expected_mips(boost), panel.name


def write_materials():
    folder = os.path.join(HERE, "Materials")
    os.makedirs(folder, exist_ok=True)

    def write(g, properties, what):
        comment = f"Texture streaming test: {what} (Docs/Design/TextureStreaming 5.9.2)."
        write_text(os.path.join(folder, g.name + ".rmaterial"), g.document(comment, properties))

    for panel in PANELS:
        g = MaterialGraph("M_Stream" + panel.name, guid)
        properties = {}
        if panel.place == "Masked":
            texel = sample(g, panel, g.uv(panel.tiling, panel.tiling))
            g.surface("DefaultLit", BaseColor=texel["RGB"], Roughness=1.0, Specular=0.0)
            g.out(OpacityMask=texel["A"])
            properties = {"traits.blendMode": "Masked", "traits.twoSided": True}
        else:
            g.surface("Unlit", EmissiveColor=panel_color(g, panel))
        if panel.place == "Polyte":
            properties["usage.vertexInputs"] = "StaticMesh,Polyte"
        elif panel.place == "Instanced":
            properties["usage.vertexInputs"] = "StaticMesh,InstancedStaticMesh"
        write(g, properties, "panel " + panel.name)

    g = MaterialGraph("M_StreamWall", guid)
    g.surface("DefaultLit", BaseColor=(0.5, 0.5, 0.5), Roughness=1.0, Specular=0.0)
    write(g, {}, "the wall that receives the shadow of the masked panel")


def write_import():
    lines = [
        "#!/usr/bin/env bash",
        "# Import commands generated by make_streaming.py (do not edit). Run from anywhere: it uses",
        "# RocksCommandlet from the repository root to delete and rebuild Content/TextureStreaming.",
        "# Asset ids are fixed, so running it again gives the same assets.",
        "set -euo pipefail",
        'here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'repo="$(cd "$here/../../../../.." && pwd)"',
        'cd "$repo"',
        'tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"',
        "project=Programs/Sandbox/TestContent",
        "src=Programs/Sandbox/TestContent/Sources/TextureStreaming",
        'run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }',
        'rm -rf "$project/Content/TextureStreaming"',
    ]
    for name in MESHES:
        lines.append(f'run asset-import {GAME_ROOT}/Meshes/{name} "$src/{name}.glb" '
                     f'--asset-id={guid("asset", name)}')
    lines.append(f"run asset-set {GAME_ROOT}/Meshes/SM_StreamPanelPolyte virtualGeometry.enabled=true")
    textures = {}
    for panel in PANELS:
        textures[panel.texture] = panel
    for name, panel in textures.items():
        for suffix, extra in (("", ""), ("_Whole", " --neverStream=true")):
            compression = panel.compression or "VectorDisplacementmap"
            lines.append(f'run asset-import {GAME_ROOT}/Textures/{name}{suffix} "$src/{panel.source}.dds" '
                         f'--asset-id={guid("asset", name + suffix)} --compressionSettings={compression} '
                         f'--srgb=true --mipGenSettings=LeaveExistingMips{extra}')
    for name in ["M_Stream" + panel.name for panel in PANELS] + ["M_StreamWall"]:
        lines.append(f'run asset-import {GAME_ROOT}/Materials/{name} "$src/Materials/{name}.rmaterial" '
                     f'--asset-id={guid("asset", name)}')
    for panel in PANELS:
        name = "M_Stream" + panel.name
        key = "textureOverrides[0]"
        lines.append(f'run asset-new MaterialInstance {GAME_ROOT}/Materials/{name}_Whole '
                     f'--asset-id={guid("asset", name + "_Whole")} parent={GAME_ROOT}/Materials/{name} '
                     f"'{key}={{}}' '{key}.key.ownerAssetId={guid('asset', name)}' "
                     f"'{key}.key.parameterId={guid(name, 'param', PARAMETER)}' "
                     f"'{key}.value={GAME_ROOT}/Textures/{panel.texture}_Whole'")
    write_text(os.path.join(HERE, "import_streaming.sh"), "\n".join(lines) + "\n")


def write_panels_header():
    """장면 코드(TextureStreamingShowcase.cpp)와 비교 코드가 쓰는 표다."""
    lines = [
        "#pragma once",
        "",
        "// Generated by Programs/Sandbox/TestContent/Sources/TextureStreaming/make_streaming.py — do not",
        "// edit. Panels of the texture streaming test (Docs/Design/TextureStreaming 5.9.2).",
        "",
        '#include "TextureStreamingPanel.h"',
        "",
        "namespace sandbox {",
        "",
        "// clang-format off",
        "inline constexpr TextureStreamingPanel TextureStreamingPanels[] = {",
    ]
    cell = 0
    for panel in PANELS:
        column, row = cell % COLUMNS, cell // COLUMNS
        assert row < ROWS
        if panel.place == "Hidden":
            x, y, z = -panel.distance, 0.0, 0.0
        else:
            cell += 1
            x = panel.distance
            y = (column - (COLUMNS - 1) / 2) * CELL * x / HALF_SCREEN
            z = ((ROWS - 1) / 2 - row) * CELL * x / HALF_SCREEN
        check_place(panel, x, y, z)
        lines.append(f'    {{"{panel.name}", "{guid("asset", panel.texture)}", '
                     f'"{guid("asset", panel.texture + "_Whole")}", TextureStreamingPlace::{panel.place}, '
                     f'{x!r}, {y!r}, {z!r}, {panel.size!r}, {panel.tilt!r}, {panel.mips()}, {panel.sampled_mip()}, '
                     f'{panel.expected_mips(1.0)}, {panel.expected_mips(2.0)}}},')
    lines += ["};", "// clang-format on", "", "} // namespace sandbox"]
    write_text(PANELS_HEADER, "\n".join(lines) + "\n")


def main():
    for name, cells in MESHES.items():
        write_panel_mesh(name, cells)
    for name, (width, height, array, depth) in SOURCES.items():
        write_dds(name, width, height, array, depth, name == "MipMask")
    write_materials()
    write_import()
    write_panels_header()


if __name__ == "__main__":
    main()
