#!/usr/bin/env python3
"""산맥 지형 콘텐츠를 만든다(Docs/Design/Terrain 14.7.5절 TN5g2).

이 폴더에 머티리얼 소스(M_TerrainMountain, M_TerrainGap, M_TerrainWeights.rmaterial)와 임포트
명령(import_terrain.sh)을 쓴다. 출력은 byte까지 늘 같다(id는 이름에서 uuid5로 정한다). layer 텍스처는 pack_textures.py가 만든다.

사용: python Programs/Sandbox/TestContent/Sources/Terrain/make_terrain.py
      bash Programs/Sandbox/TestContent/Sources/Terrain/import_terrain.sh
"""
import os
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "Tools", "Material"))

from material_graph import MaterialGraph, write_text

# id 이름 공간이다. 에셋, layer 핀, 파라미터 id는 모두 이 공간의 uuid5다.
ID_NAMESPACE = uuid.UUID("0d5b7c52-3f8e-4c0a-8d3b-6a1e94f7c2d1")
# 그래프 노드 id의 이름 공간이다. 쇼케이스와 같은 값이다(처음 만든 소스의 id를 지킨다).
NODE_NAMESPACE = uuid.UUID("5c0e6a3e-7d21-4b8e-9a51-2f6c0e5d1a00")
GAME_ROOT = "/Game/Terrain"
CONTENT_ROOT = "Programs/Sandbox/TestContent"
MATERIAL = "M_TerrainMountain"
# 지형 아래에 까는 판의 머티리얼이다. 지형에 틈이 있으면 이 색이 비친다.
GAP_MATERIAL = "M_TerrainGap"
# 지형 콘텐츠에 없는 색이다. 어두운 노출에서도 진하게 남도록 밝다.
GAP_COLOR = (40.0, 0.0, 40.0)
# 칠 weight만 보이는 머티리얼이다(16.11절). 두 그리기 경로의 weight를 견준다.
WEIGHTS_MATERIAL = "M_TerrainWeights"
# layer마다 weight 1의 색이다(LAYERS의 차례). 산맥 장면의 노출에서 흰색으로 잘리지 않는다.
WEIGHT_COLORS = ((2.0, 0.0, 0.0), (0.0, 2.0, 0.0), (0.0, 0.0, 2.0), (2.0, 2.0, 2.0))

# 카메라 거리(cm)다. 이 사이에서 가까운 크기의 텍스처가 먼 크기로 바뀐다.
FAR_FADE_START = 4000.0
FAR_FADE_END = 22000.0
# 먼 크기가 가까운 크기의 몇 배인가다. 정수가 아니어서 두 무늬가 같은 자리에서 되풀이되지 않는다.
FAR_SIZE_RATIO = 9.7
# 넓은 땅의 색 얼룩이다: 두 텍스처의 높이 채널을 이 크기(m)로 읽는다.
MACRO_SIZES = (388.0, 137.0)
MACRO_STRENGTH = 0.3
# 텍스처의 AO가 밝기에 드러나는 정도다.
OCCLUSION_STRENGTH = 0.8
# 지면은 반사가 약하다(Specular 0.5는 매끈한 플라스틱이다).
GROUND_SPECULAR = 0.3
# 세 평면을 섞는 |N|의 거듭제곱이다. 클수록 섞이는 띠가 좁다.
TRIPLANAR_SHARPNESS = 4.0


class Layer:
    def __init__(self, name, size, triplanar, friction, debug_color, tint, saturation, normal,
                 roughness):
        self.name = name
        # 텍스처 한 장이 덮는 크기(m)다.
        self.size = size
        self.triplanar = triplanar
        self.friction = friction
        self.debug_color = debug_color
        # 머티리얼 파라미터의 기본값이다.
        self.tint = tint
        self.saturation = saturation
        self.normal = normal
        self.roughness = roughness


LAYERS = [
    Layer("Grass", 2.0, False, 0.7, (0.10, 0.45, 0.08), (0.62, 0.78, 0.55), 0.9, 1.0, 1.0),
    Layer("Scree", 2.0, True, 0.6, (0.75, 0.55, 0.20), (1.15, 1.00, 0.80), 0.6, 1.0, 1.1),
    Layer("Rock", 6.8, True, 0.8, (0.35, 0.35, 0.40), (0.95, 0.97, 1.0), 0.15, 1.2, 1.0),
    Layer("Snow", 2.0, False, 0.2, (0.90, 0.95, 1.00), (2.05, 2.1, 2.15), 1.0, 0.8, 0.9),
]


def terrain_id(*parts):
    return str(uuid.uuid5(ID_NAMESPACE, ":".join(parts)))


def pin_key(prefix, layer):
    """Terrain.LayerBlend의 핀 키다(접두와 layer id 16진수 32자)."""
    return prefix + terrain_id("layer", layer.name).replace("-", "")


def node_id(*parts):
    return str(uuid.uuid5(NODE_NAMESPACE, ":".join(str(part) for part in parts)))


class TerrainGraph(MaterialGraph):
    def __init__(self, name):
        super().__init__(name, node_id)

    def terrain_texture(self, name, uv, sampler_type):
        """공유 Wrap sampler로 읽는다. layer가 많아도 sampler 칸을 쓰지 않는다."""
        value = {"texture": {"assetId": terrain_id("asset", name), "expectedClass": "Texture2D"},
                 "samplerType": sampler_type, "samplerSource": "WrapWorldGroupSettings"}
        node = self.add("Material.TextureSample", "TextureSampleProperties", value)
        self.link(uv, node, "Coordinates")
        return node["RGBA"]

    def scalar(self, name, group, default):
        value = {"parameterName": name, "parameterId": terrain_id("param", name),
                 "group": group, "defaultValue": float(default)}
        return self.op("Material.ScalarParameter", "ScalarParameterProperties", value)

    def vector(self, name, group, rgb):
        value = {"parameterName": name, "parameterId": terrain_id("param", name), "group": group,
                 "defaultValue": {"r": rgb[0], "g": rgb[1], "b": rgb[2], "a": 1.0}}
        return self.add("Material.VectorParameter", "VectorParameterProperties", value)["RGB"]

    def layer_coords(self, mapping):
        """지형 칸 단위의 좌표다."""
        return self.op("Terrain.LayerCoords", "TerrainLayerCoordsProperties",
                       {"mappingType": mapping, "mappingScale": 1.0})


class Surface:
    """모든 layer가 함께 쓰는 값이다."""

    def __init__(self, g):
        quad = g.scalar("QuadSize", "Mapping", 4.0)
        self.meters = {plane: g.mul(g.layer_coords(plane), quad) for plane in ("XY", "XZ", "YZ")}
        self.fade = g.smoothstep(g.scalar("FarFadeStart", "Mapping", FAR_FADE_START),
                                 g.scalar("FarFadeEnd", "Mapping", FAR_FADE_END),
                                 g.op("Material.PixelDepth"))
        self.far_ratio = g.scalar("FarSizeRatio", "Mapping", FAR_SIZE_RATIO)
        self.normal = g.vertex_normal()
        # |N|의 거듭제곱을 합이 1이 되게 나눈다.
        sharp = g.power(g.abs_(self.normal), TRIPLANAR_SHARPNESS)
        self.planes = g.div(sharp, g.dot(sharp, (1.0, 1.0, 1.0)))
        patches = [g.mask(g.terrain_texture(f"T_Terrain{layer.name}_BH",
                                            g.div(self.meters["XY"], size), "Color"), "a")
                   for layer, size in zip(LAYERS, MACRO_SIZES)]
        strength = g.scalar("MacroStrength", "Color", MACRO_STRENGTH)
        centered = g.sub(g.add_(patches[0], patches[1]), 1.0)
        self.macro = g.add_(g.mul(centered, strength), 1.0)


def sample_plane(g, surface, layer, plane, size):
    """한 평면에서 (색·높이, 법선·거칠기·가림)을 읽는다. 가까운 크기와 먼 크기를 거리로 섞는다."""
    near = g.div(surface.meters[plane], size)
    far = g.div(near, surface.far_ratio)
    results = []
    for suffix, sampler_type in (("BH", "Color"), ("NRA", "LinearColor")):
        name = f"T_Terrain{layer.name}_{suffix}"
        results.append(g.lerp(g.terrain_texture(name, near, sampler_type),
                              g.terrain_texture(name, far, sampler_type), surface.fade))
    return results


def layer_attributes(g, surface, layer):
    """layer 하나의 (Material Attributes, 높이)다."""
    size = g.scalar(f"{layer.name}Size", layer.name, layer.size)
    strength = g.scalar(f"{layer.name}NormalStrength", layer.name, layer.normal)

    def slopes(packed):
        return g.mul(g.sub(g.mul(g.mask(packed, "rg"), 2.0), 1.0), strength)

    # 투영마다 텍스처의 U와 V가 world의 축과 같으므로 법선의 XY를 그 축에 바로 더한다.
    if layer.triplanar:
        planes = {"XY": "b", "XZ": "g", "YZ": "r"}
        weighted = {}
        for plane, channel in planes.items():
            weight = g.mask(surface.planes, channel)
            color, packed = sample_plane(g, surface, layer, plane, size)
            weighted[plane] = (g.mul(color, weight), g.mul(packed, weight),
                               g.mul(slopes(packed), weight))
        color = g.add_(g.add_(weighted["XY"][0], weighted["XZ"][0]), weighted["YZ"][0])
        packed = g.add_(g.add_(weighted["XY"][1], weighted["XZ"][1]), weighted["YZ"][1])
        xy, xz, yz = (weighted[plane][2] for plane in ("XY", "XZ", "YZ"))
        offset = g.append(g.append(g.add_(g.mask(xy, "r"), g.mask(xz, "r")),
                                   g.add_(g.mask(xy, "g"), g.mask(yz, "r"))),
                          g.add_(g.mask(xz, "g"), g.mask(yz, "g")))
    else:
        color, packed = sample_plane(g, surface, layer, "XY", size)
        offset = g.append(slopes(packed), 0.0)

    saturation = g.scalar(f"{layer.name}Saturation", layer.name, layer.saturation)
    tint = g.vector(f"{layer.name}Tint", layer.name, layer.tint)
    base = g.mul(g.desaturation(g.mask(color, "rgb"), g.one_minus(saturation)), tint)
    make = g.add("Material.MakeAttributes")
    g.link(g.saturate(g.mul(base, surface.macro)), make, "BaseColor")
    g.link(GROUND_SPECULAR, make, "Specular")
    g.link(g.saturate(g.mul(g.mask(packed, "b"),
                            g.scalar(f"{layer.name}Roughness", layer.name, layer.roughness))),
           make, "Roughness")
    g.link(g.normalize(g.add_(surface.normal, offset)), make, "Normal")
    g.link(g.lerp(1.0, g.mask(packed, "a"), OCCLUSION_STRENGTH), make, "AmbientOcclusion")
    return make, g.mask(color, "a")


def mountain_material():
    g = TerrainGraph(MATERIAL)
    surface = Surface(g)
    blend = g.add("Terrain.LayerBlend", "TerrainLayerBlendProperties", {
        "layers": [{"id": terrain_id("layer", layer.name), "layerName": layer.name,
                    "blendType": "HeightBlend", "previewWeight": 1.0} for layer in LAYERS]})
    for layer in LAYERS:
        attributes, height = layer_attributes(g, surface, layer)
        g.link(attributes, blend, pin_key("L_", layer))
        g.link(height, blend, pin_key("H_", layer))
    g.link(blend, g.output, "Attributes")
    comment = ("Mountain terrain material (Docs/Design/Terrain 14.7.5), generated by "
               "make_terrain.py: grass, triplanar scree and rock, and snow, height-blended by the "
               "painted layer weights. The terrain must be axis aligned with equal X, Y and Z "
               "scale (QuadSize meters per quad).")
    return g.document(comment, {"usage.vertexInputs": "Terrain",
                                "traits.useMaterialAttributes": True,
                                "traits.tangentSpaceNormal": False})


def gap_material():
    g = TerrainGraph(GAP_MATERIAL)
    g.surface("Unlit", EmissiveColor=GAP_COLOR)
    return g.document("Gap finder (Docs/Design/Terrain 14.7.5), generated by make_terrain.py: bright "
                      "unlit magenta for a closed box around a terrain. It shows through only where "
                      "the terrain has a gap.", {"traits.twoSided": True})


def weights_material():
    g = TerrainGraph(WEIGHTS_MATERIAL)
    total = None
    for layer, color in zip(LAYERS, WEIGHT_COLORS):
        weight = g.op("Terrain.LayerSample", "TerrainLayerSampleProperties",
                      {"parameterName": layer.name, "previewWeight": 0.25})
        colored = g.mul(weight, color)
        total = colored if total is None else g.add_(total, colored)
    g.surface("Unlit", EmissiveColor=total)
    return g.document("Layer weight viewer (Docs/Design/Terrain 16.11), generated by "
                      "make_terrain.py: unlit colors of the painted weights only (grass red, scree "
                      "green, rock blue, snow white), to compare the two ways a terrain is drawn.",
                      {"usage.vertexInputs": "Terrain"})


def import_commands():
    commands = []

    def run(verb, name, arguments):
        commands.append(f"run {verb} {arguments} --asset-id={terrain_id('asset', name)}")

    for layer in LAYERS:
        for suffix, options in (("BH", "--compressionSettings=BC7"),
                                ("NRA", "--compressionSettings=BC7 --srgb=false")):
            name = f"T_Terrain{layer.name}_{suffix}"
            run("asset-import", name, f'{GAME_ROOT}/{name} "$src/{name}.png" {options}')
    for layer in LAYERS:
        body = f"PM_Terrain{layer.name}"
        run("asset-new", body, f"PhysicalMaterial {GAME_ROOT}/{body} friction={layer.friction} "
                               f"staticFriction={layer.friction}")
        info = f"LI_{layer.name}"
        r, green, b = layer.debug_color
        run("asset-new", info,
            f"TerrainLayerInfo {GAME_ROOT}/{info} layerName={layer.name} "
            f"physicalMaterial={GAME_ROOT}/{body} blendMethod=FinalWeightBlending "
            f"layerUsageDebugColor.r={r} layerUsageDebugColor.g={green} "
            f"layerUsageDebugColor.b={b} layerUsageDebugColor.a=1")
    for name in (MATERIAL, GAP_MATERIAL, WEIGHTS_MATERIAL):
        run("asset-import", name, f'{GAME_ROOT}/{name} "$src/{name}.rmaterial"')
    return commands


def import_script():
    lines = [
        "#!/usr/bin/env bash",
        "# Import commands generated by make_terrain.py (do not edit). Run from anywhere: it uses",
        "# RocksCommandlet from the repository root to delete and rebuild Content/Terrain. Asset ids",
        "# are fixed, so running it again gives the same assets.",
        "set -euo pipefail",
        'here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'repo="$(cd "$here/../../../../.." && pwd)"',
        'cd "$repo"',
        'tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"',
        f"project={CONTENT_ROOT}",
        f"src={CONTENT_ROOT}/Sources/Terrain",
        'run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }',
        'rm -rf "$project/Content/Terrain"',
    ]
    return "\n".join(lines + import_commands()) + "\n"


def main():
    write_text(os.path.join(HERE, f"{MATERIAL}.rmaterial"), mountain_material())
    write_text(os.path.join(HERE, f"{GAP_MATERIAL}.rmaterial"), gap_material())
    write_text(os.path.join(HERE, f"{WEIGHTS_MATERIAL}.rmaterial"), weights_material())
    write_text(os.path.join(HERE, "import_terrain.sh"), import_script())


if __name__ == "__main__":
    main()
