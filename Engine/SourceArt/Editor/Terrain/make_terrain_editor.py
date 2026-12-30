#!/usr/bin/env python3
"""지형 편집 표시 머티리얼을 만든다(Docs/Design/Terrain 7.8.3절 — 붓, 선택, mask, 보기 모드).

이 폴더에 머티리얼 소스(M_Terrain*.rmaterial), 기본 붓 텍스처(T_TerrainBrush.png — 8.9.4절), 임포트
명령(import_terrain_editor.sh)을 쓴다. 출력은 byte까지 늘 같다(id는 이름에서 uuid5로 정한다. PNG의
압축은 zlib 판에 따라 다를 수 있다). 에셋 id는
TerrainTools/Display/TerrainDisplayMaterials.h의 값과 같아야 한다(--ids가 그 글을 찍는다).

사용: python Engine/SourceArt/Editor/Terrain/make_terrain_editor.py [--ids]
      bash Engine/SourceArt/Editor/Terrain/import_terrain_editor.sh
"""
import math
import os
import struct
import sys
import uuid
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "Tools", "Material"))

from material_graph import MaterialGraph, write_text

# id 이름 공간이다. 에셋, 노드, 파라미터 id는 모두 이 공간의 uuid5다.
ID_NAMESPACE = uuid.UUID("b1f4d0a7-6c2e-4f39-8a15-93d7e2c0564b")
ENGINE_ROOT = "/Engine/Editor/Terrain"
# 모두 0인 텍스처다(/Engine/Materials/T_EmptyWeightmap). 텍스처를 주지 않은 파라미터의 값이다.
EMPTY_WEIGHTMAP_ID = "5c1e0b0f-7d5a-4a36-9a41-c2f36be07d18"

# Layer Usage가 보일 수 있는 색 수다(UE와 같다).
USAGE_COLORS = 16
# 덧그리기의 가장 진한 opacity다. 밑의 지형이 비쳐 보여야 한다.
REGION_OPACITY = 0.5
COMPONENT_OPACITY = 0.35
MASK_OPACITY = 0.6
CONTRIBUTION_OPACITY = 0.6
BRUSH_OPACITY = 0.45
BRUSH_RING_OPACITY = 0.9
CONTRIBUTION_COLOR = (0.05, 0.8, 0.1)
BRUSH_COLOR = (0.05, 0.35, 1.0)
BRUSH_REFUSED_COLOR = (1.0, 0.05, 0.02)
# 붓 바깥 원의 반 너비(pixel)다.
RING_HALF_WIDTH = 1.0
SMALLEST_LENGTH = 1.0e-4
# 되풀이하는 붓 그림의 ImageClip이다. 어떤 UV도 이 밖에 있지 않다.
NO_CLIP = 1.0e9

BRUSH_TEXTURE = "T_TerrainBrush"
BRUSH_TEXTURE_SIDE = 256
BRUSH_NOISE_CELLS = 4
BRUSH_NOISE_OCTAVES = 6
# 그림 가운데에서 가장자리까지를 1로 셀 때 흐려지기 시작하는 곳과 0이 되는 곳이다. 가장자리가 0이라
# 한 번 찍어도 각진 자국이 남지 않고, 되풀이해도 이음매가 보이지 않는다.
BRUSH_FADE_START = 0.3
BRUSH_FADE_END = 0.98


def editor_id(*parts):
    return str(uuid.uuid5(ID_NAMESPACE, ":".join(str(part) for part in parts)))


class DisplayGraph(MaterialGraph):
    def __init__(self, name):
        super().__init__(name, editor_id)

    def vector4(self, name, rgba=(0.0, 0.0, 0.0, 0.0)):
        value = {"parameterName": name, "parameterId": self.make_id(self.name, "param", name),
                 "defaultValue": dict(zip("rgba", rgba))}
        return self.add("Material.VectorParameter", "VectorParameterProperties", value)

    def terrain_vertex(self):
        """지형 정점 단위의 좌표다. 정점마다 1씩 늘어난다."""
        return self.op("Terrain.LayerCoords", "TerrainLayerCoordsProperties",
                       {"mappingType": "XY", "mappingScale": 1.0})

    def component_texture(self, name):
        """component와 크기가 같은 텍스처 파라미터를 그 component의 자리로 읽는다."""
        uv = self.op("Terrain.LayerCoords", "TerrainLayerCoordsProperties",
                     {"customUvType": "WeightmapUv"})
        value = {"texture": {"assetId": EMPTY_WEIGHTMAP_ID, "expectedClass": "Texture2D"},
                 "samplerType": "LinearColor", "samplerSource": "ClampWorldGroupSettings",
                 "parameterName": name, "parameterId": self.make_id(self.name, "param", name)}
        node = self.add("Material.TextureSampleParameter2D", "TextureSampleParameter2DProperties",
                        value)
        self.link(uv, node, "Coordinates")
        return node["RGBA"]

    def square_root(self, x):
        return self.op("Material.SquareRoot", Input=x)

    def unlit(self, color, opacity=None):
        """화면에 color가 그대로 보이는 표면이다. 노출로 나누어 두면 pass와 tone map이 곱하는
        노출과 지워진다(밝은 장면에서도 검게 묻히지 않는다)."""
        exposure = self.add("Material.ViewProperty", "ViewPropertyProperties",
                            {"property": "PreExposure"})
        inputs = {"EmissiveColor": self.mul(color, exposure["InvProperty"])}
        if opacity is not None:
            inputs["Opacity"] = opacity
        self.surface("Unlit", **inputs)

    def chosen(self, index, number):
        """index를 반올림한 값이 number면 1, 아니면 0이다."""
        return self.step(self.abs_(self.sub(index, float(number))), 0.5)


OVERLAY = {"traits.blendMode": "Translucent", "traits.translucency.pass": "BeforeDepthOfField"}


def flat_color(g):
    g.unlit(g.vector4("Color")["RGB"])
    return "one color for the whole component (layer density and LOD view modes).", {}


def wireframe(g):
    g.unlit(g.vector4("Color", (0.0, 0.0, 1.0, 1.0))["RGB"], 1.0)
    return "wireframe on top. The edges are drawn twice, so the opacity stays 1.", OVERLAY


def lit(g, color):
    g.surface("DefaultLit", BaseColor=color, Roughness=0.9, Specular=0.2)


def layer_debug(g):
    channels = []
    for name in ("Red", "Green", "Blue"):
        channels.append(g.dot(g.component_texture(name + "Texture"),
                              g.vector4(name + "Mask")["RGBA"]))
    lit(g, g.append(g.append(channels[0], channels[1]), channels[2]))
    return ("the weights of up to three paint layers as red, green and blue (layer debug view "
            "mode)."), {}


def layer_usage(g):
    vertex = g.terrain_vertex()
    along = g.lerp(g.mask(vertex, "r"), g.mask(vertex, "g"), g.scalar_param("Vertical", 0.0))
    # component의 첫 정점부터 센다. 그래야 첫 색이 늘 component의 첫 줄이다.
    along = g.sub(along, g.scalar_param("Origin", 0.0))
    stripe = g.floor(g.div(along, g.max_(g.scalar_param("StripeQuads", 4.0), 1.0e-3)))
    count = g.max_(g.scalar_param("StripeCount", 1.0), 1.0)
    # 0부터 count - 1까지 되풀이한다.
    index = g.sub(stripe, g.mul(count, g.floor(g.div(stripe, count))))
    color = None
    for number in range(USAGE_COLORS):
        part = g.mul(g.vector4(f"Color{number}")["RGB"], g.chosen(index, number))
        color = part if color is None else g.add_(color, part)
    lit(g, color)
    return ("stripes in the usage colors of the paint layers of the component (layer usage view "
            "mode)."), {}


def selected_region(g):
    amount = g.mask(g.component_texture("DataTexture"), "r")
    g.unlit(g.vector4("HighlightColor", (1.0, 0.5, 0.5, 1.0))["RGB"],
            g.mul(amount, REGION_OPACITY))
    return "the selected region, as strong as its value.", OVERLAY


def selected_component(g):
    g.unlit(g.vector4("Color", (1.0, 0.45, 0.05, 1.0))["RGB"], COMPONENT_OPACITY)
    return "a selected component or the components under the component brush.", OVERLAY


def region_mask(g):
    amount = g.mask(g.component_texture("DataTexture"), "r")
    usable = g.lerp(amount, g.one_minus(amount), g.scalar_param("Inverted", 0.0))
    g.surface("Unlit", EmissiveColor=(0.0, 0.0, 0.0),
              Opacity=g.mul(g.one_minus(usable), MASK_OPACITY))
    return "darkens the vertices that the region mask keeps the tools away from.", OVERLAY


def contribution(g):
    amount = g.mask(g.component_texture("DataTexture"), "g")
    # 값이 0인 곳은 어둡고, 조금이라도 있으면 초록이 보인다.
    present = g.step(0.5 / 255.0, amount)
    g.unlit(g.mul(CONTRIBUTION_COLOR, present),
            g.mul(g.lerp(1.0, amount, present), CONTRIBUTION_OPACITY))
    return "where the edited layer changes the terrain (layer contribution view mode).", OVERLAY


def circle_brush(g):
    """원형 붓의 값이다. (정점, 가운데, 바깥 반경, 가운데에서 떨어진 거리, 값)을 돌려준다."""
    radius = g.max_(g.scalar_param("Radius", 1.0), SMALLEST_LENGTH)
    vertex = g.terrain_vertex()
    center = g.mask(g.vector4("Center")["RGB"], "rg")
    distance = g.distance(vertex, center)
    fade = g.mul(radius, g.saturate(g.scalar_param("Falloff", 0.5)))
    # 안쪽 원에서 0, 바깥 원에서 1이다. 감쇠가 없으면 바깥 원에서 바로 0이 1이 된다.
    t = g.saturate(g.div(g.sub(distance, g.sub(radius, fade)), g.max_(fade, SMALLEST_LENGTH)))
    left = g.one_minus(t)
    shapes = (
        left,
        g.mul(g.mul(left, left), g.sub(3.0, g.mul(left, 2.0))),
        g.square_root(g.saturate(g.one_minus(g.mul(t, t)))),
        g.one_minus(g.square_root(g.saturate(g.one_minus(g.mul(left, left))))),
    )
    shape = g.scalar_param("Shape", 1.0)
    amount = None
    for number, value in enumerate(shapes):
        part = g.mul(value, g.chosen(shape, number))
        amount = part if amount is None else g.add_(amount, part)
    return vertex, center, radius, distance, amount


def show_brush(g, radius, distance, amount):
    """붓의 값과 바깥 원 한 줄이다. 칠할 수 없으면 빨간색이다."""
    pixel = g.max_(g.add_(g.abs_(g.ddx(distance)), g.abs_(g.ddy(distance))), SMALLEST_LENGTH)
    ring = g.one_minus(g.smoothstep(RING_HALF_WIDTH, RING_HALF_WIDTH + 1.0,
                                    g.div(g.abs_(g.sub(distance, radius)), pixel)))
    color = g.lerp(BRUSH_REFUSED_COLOR, BRUSH_COLOR, g.scalar_param("CanPaint", 1.0))
    g.unlit(color, g.max_(g.mul(amount, BRUSH_OPACITY), g.mul(ring, BRUSH_RING_OPACITY)))


def brush(g):
    _, _, radius, distance, amount = circle_brush(g)
    show_brush(g, radius, distance, amount)
    return ("the circle brush: its strength (Shape 0 linear, 1 smooth, 2 spherical, 3 tip) and "
            "its outer circle, in terrain vertex units."), OVERLAY


def image_brush(g):
    vertex, center, radius, distance, amount = circle_brush(g)
    offset = g.sub(vertex, center)
    axes = g.vector4("ImageAxes", (1.0, 0.0, 0.0, 1.0))["RGBA"]
    uv = g.add_(g.mask(g.vector4("ImageCenter")["RGB"], "rg"),
                g.add_(g.mul(g.mask(axes, "rg"), g.mask(offset, "r")),
                       g.mul(g.mask(axes, "ba"), g.mask(offset, "g"))))
    clip = g.vector4("ImageClip", (-NO_CLIP, -NO_CLIP, NO_CLIP, NO_CLIP))["RGBA"]
    inside = g.mul(g.step(g.mask(clip, "rg"), uv), g.step(uv, g.mask(clip, "ba")))
    value = {"texture": {"assetId": EMPTY_WEIGHTMAP_ID, "expectedClass": "Texture2D"},
             "samplerType": "LinearColor", "samplerSource": "WrapWorldGroupSettings",
             "parameterName": "BrushImage",
             "parameterId": g.make_id(g.name, "param", "BrushImage")}
    image = g.add("Material.TextureSampleParameter2D", "TextureSampleParameter2DProperties", value)
    g.link(uv, image, "Coordinates")
    covered = g.mul(g.mask(inside, "r"), g.mask(inside, "g"))
    amount = g.mul(amount, g.mul(covered, g.mask(image["RGBA"], "r")))
    show_brush(g, radius, distance, amount)
    return ("the alpha and pattern brushes: the circle brush times an image (red). The image "
            "coordinates are ImageCenter at Center, plus ImageAxes (U and V per vertex in X, then "
            "in Y); outside ImageClip (smallest U and V, largest U and V) the image is 0."), OVERLAY


MATERIALS = (
    ("M_TerrainFlatColor", flat_color),
    ("M_TerrainWireframe", wireframe),
    ("M_TerrainLayerDebug", layer_debug),
    ("M_TerrainLayerUsage", layer_usage),
    ("M_TerrainSelectedRegion", selected_region),
    ("M_TerrainSelectedComponent", selected_component),
    ("M_TerrainMask", region_mask),
    ("M_TerrainContribution", contribution),
    ("M_TerrainBrush", brush),
    ("M_TerrainImageBrush", image_brush),
)


def lattice(octave, x, y):
    """격자 점의 값(0–1)이다. 정수 셈이라 어디서나 같다."""
    bits = (octave * 0x9E3779B1 + x * 0x85EBCA77 + y * 0xC2B2AE3D) & 0xFFFFFFFF
    for shift, factor in ((15, 0x2C1B3C6D), (12, 0x297A2D39)):
        bits = ((bits ^ (bits >> shift)) * factor) & 0xFFFFFFFF
    return (bits ^ (bits >> 15)) / 0xFFFFFFFF


def fade(t):
    return t * t * (3.0 - 2.0 * t)


def brush_texture():
    """기본 붓 그림이다: 이음매 없는 잡음을 가장자리로 갈수록 0이 되게 한 회색 그림."""
    side = BRUSH_TEXTURE_SIDE
    noise = [[0.0] * side for _ in range(side)]
    for octave in range(BRUSH_NOISE_OCTAVES):
        cells = BRUSH_NOISE_CELLS << octave
        points = [[lattice(octave, x, y) for x in range(cells)] for y in range(cells)]
        step = side // cells
        for y in range(side):
            low, high = points[y // step], points[(y // step + 1) % cells]
            along_y = fade((y % step) / step)
            for x in range(side):
                left, right, along_x = x // step, (x // step + 1) % cells, fade((x % step) / step)
                top = low[left] + (low[right] - low[left]) * along_x
                bottom = high[left] + (high[right] - high[left]) * along_x
                noise[y][x] += (top + (bottom - top) * along_y) * 0.5 ** octave
    lowest, highest = min(map(min, noise)), max(map(max, noise))
    half = side / 2.0
    rows = []
    for y in range(side):
        row = []
        for x in range(side):
            away = math.sqrt((x + 0.5 - half) ** 2 + (y + 0.5 - half) ** 2) / half
            window = min(max((BRUSH_FADE_END - away) / (BRUSH_FADE_END - BRUSH_FADE_START), 0.0),
                         1.0)
            value = (noise[y][x] - lowest) / (highest - lowest) * fade(window)
            row.append(int(value * 255.0 + 0.5))
        rows.append(row)
    return rows


def write_png(path, rows):
    data = b"".join(b"\0" + bytes(value for value in row for _ in range(3)) for row in rows)

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    header = struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, 2, 0, 0, 0)
    with open(path, "wb") as file:
        file.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                   + chunk(b"IDAT", zlib.compress(data, 9)) + chunk(b"IEND", b""))


def import_script():
    lines = [
        "#!/usr/bin/env bash",
        "# Import commands generated by make_terrain_editor.py (do not edit). Run from anywhere.",
        "# Asset ids are fixed, so running it again gives the same assets.",
        "set -euo pipefail",
        'here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'cd "$here/../../../.."',
        'tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"',
        "project=Programs/Sandbox/TestContent",
        "src=Engine/SourceArt/Editor/Terrain",
        'run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }',
        "rm -rf Engine/Content/Editor/Terrain",
    ]
    for name, _ in MATERIALS:
        lines.append(f'run asset-import {ENGINE_ROOT}/{name} "$src/{name}.rmaterial" '
                     f"--asset-id={editor_id('asset', name)}")
    lines.append(f'run asset-import {ENGINE_ROOT}/{BRUSH_TEXTURE} "$src/{BRUSH_TEXTURE}.png" '
                 "--compressionSettings=Grayscale --srgb=false "
                 f"--asset-id={editor_id('asset', BRUSH_TEXTURE)}")
    return "\n".join(lines) + "\n"


def print_ids():
    for name in [name for name, _ in MATERIALS] + [BRUSH_TEXTURE]:
        digits = editor_id("asset", name).replace("-", "")
        print(f"{name} Guid{{0x{digits[:16]}ull, 0x{digits[16:]}ull}}")


def main():
    if "--ids" in sys.argv[1:]:
        print_ids()
        return

    for name, build in MATERIALS:
        g = DisplayGraph(name)
        comment, properties = build(g)
        write_text(os.path.join(HERE, name + ".rmaterial"),
                   g.document("Terrain editor display (Docs/Design/Terrain 7.8.3), generated by "
                              "make_terrain_editor.py: " + comment,
                              {"usage.vertexInputs": "Terrain", **properties}))
    write_png(os.path.join(HERE, BRUSH_TEXTURE + ".png"), brush_texture())
    write_text(os.path.join(HERE, "import_terrain_editor.sh"), import_script())


if __name__ == "__main__":
    main()
