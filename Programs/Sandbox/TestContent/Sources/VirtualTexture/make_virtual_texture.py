#!/usr/bin/env python3
"""런타임 가상 텍스처를 쓰고 읽는 시험 에셋을 만든다(Docs/Design/VirtualTexture 7.9절).

이 폴더에 머티리얼 소스(M_Vt*.rmaterial)와 임포트 명령(import_virtual_texture.sh)을 쓴다. 출력은 byte까지
늘 같다(id는 이름에서 uuid5로 정한다). 값의 기대는 Programs/Sandbox/Private/MaterialSceneVirtualTexture.cpp가
이 파일의 상수와 따로 계산한다. 여기서 값을 바꾸면 그쪽도 바꾼다.

사용: python Programs/Sandbox/TestContent/Sources/VirtualTexture/make_virtual_texture.py
      bash Programs/Sandbox/TestContent/Sources/VirtualTexture/import_virtual_texture.sh
"""
import os
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "Tools", "Material"))

from material_graph import MaterialGraph, write_text

# 에셋, 노드, 파라미터 id는 모두 이 공간의 uuid5다.
ID_NAMESPACE = uuid.UUID("8c4f2a61-0d3e-4b57-9f18-2e6a7c90d5b3")
GAME_ROOT = "/Game/VirtualTexture"
CONTENT_ROOT = "Programs/Sandbox/TestContent"

# VirtualTextureContent의 순서다.
CONTENTS = [
    "BaseColor", "Mask4", "BaseColorNormalRoughness", "BaseColorNormalSpecular",
    "BaseColorNormalSpecularYCoCg", "BaseColorNormalSpecularMaskYCoCg", "WorldHeight",
    "Displacement",
]

# 페이지 테이블을 칸으로 나눈 Mask4다(11장).
ADAPTIVE_NAME = "VT_Mask4Adaptive"

# 장면의 가운데(cm)와 배치다. 32 bit float으로 정확하다.
SCENE_CENTER = (384000.0, -512000.0, 50.0)
PLATE_SIZE = 400.0
CELL_PITCH = 440.0
# level을 적은 가상 텍스처 볼륨의 한 변(cm)과 level 0의 texel 수다.
LEVEL_SIZE = 3840.0
LEVEL_TEXELS = 2048.0
# mip 방식마다 주는 값이다.
MIP_LEVEL = 2.5
MIP_BIAS = 1.0
DERIVATIVE_TEXELS = 4.4

BLUE = 0.25
STAMP_COLOR = (0.9, 0.1, 0.6)
STAMP_OPACITY = 0.5
WRITER_COLOR = (0.3, 0.2, 0.1)
BACKGROUND_COLOR = (0.05, 0.6, 0.9)
# 읽은 높이를 물체의 높이에서 빼 이 값으로 나누고 0.5를 더한다.
HEIGHT_SCALE = 100.0
BANDS = 5

TRANSLUCENT = {"traits.blendMode": "Translucent",
               "traits.translucency.pass": "BeforeDepthOfField"}


def test_id(*parts):
    return str(uuid.uuid5(ID_NAMESPACE, ":".join(str(part) for part in parts)))


class VirtualTextureGraph(MaterialGraph):
    def __init__(self, name):
        super().__init__(name, test_id)

    def join(self, r, g, b):
        return self.append(self.append(r, g), b)

    def unlit(self, color):
        self.surface("Unlit", EmissiveColor=color)

    def relative_position(self):
        """물체의 가운데에서 잰 월드 위치다."""
        return self.sub(self.world_position(), self.object_position())

    def plate_uv(self):
        """판의 가운데에서 잰 자리다. 판 안에서 0..1이고, 판보다 큰 쓰는 물체에서는 밖으로 나간다."""
        uv = self.add_(self.div(self.mask(self.relative_position(), "rg"), PLATE_SIZE), 0.5)
        return self.mask(uv, "r"), self.mask(uv, "g")

    def view_property(self, name):
        return self.add("Material.ViewProperty", "ViewPropertyProperties",
                        {"property": name})["Property"]

    def read(self, content, parameter=False, mode="None", wraps=False, adaptive=False, **inputs):
        """가상 텍스처를 읽는 노드다. parameter면 이름이 Texture인 파라미터다."""
        asset = ADAPTIVE_NAME if adaptive else "VT_" + content
        value = {"virtualTexture": {"assetId": test_id("asset", asset),
                                    "expectedClass": "RuntimeVirtualTexture"},
                 "materialType": content, "mipValueMode": mode,
                 "textureAddressMode": "Wrap" if wraps else "Clamp"}
        if adaptive:
            value["adaptive"] = True
        if parameter:
            value["parameterName"] = "Texture"
            value["parameterId"] = self.make_id(self.name, "param", "Texture")
            node = self.add("Material.RuntimeVirtualTextureSampleParameter",
                            "RuntimeVirtualTextureSampleParameterProperties", value)
        else:
            node = self.add("Material.RuntimeVirtualTextureSample",
                            "RuntimeVirtualTextureSampleProperties", value)
        for pin, source in inputs.items():
            self.link(source, node, pin)
        return node

    def write(self, **inputs):
        """가상 텍스처에 내는 값이다. 잇지 않은 채널은 건드리지 않는다."""
        node = self.add("Material.RuntimeVirtualTextureOutput")
        for pin, source in inputs.items():
            self.link(source, node, pin)


def level_color(g, node):
    """level을 적은 가상 텍스처의 값이다: level / 8, 가장 높은 level / 8, 칸의 자리."""
    mask = node["Mask4"]
    return g.join(g.mask(mask, "r"), g.mask(mask, "a"), g.mask(mask, "g"))


def write_all(g):
    """모든 채널을 판의 자리로 채운다. 주 pass에서는 상수 색이다."""
    u, v = g.plate_uv()
    side = g.sub(g.mul(g.step(u, 0.5), 2.0), 1.0)
    normal = g.normalize(g.join(g.sub(g.mul(u, 0.6), 0.3), g.sub(g.mul(v, 0.5), 0.25), side))
    height = g.add_(g.mask(g.object_position(), "b"), g.sub(g.mul(u, 60.0), g.mul(v, 40.0)))
    g.unlit(WRITER_COLOR)
    g.write(BaseColor=g.join(u, v, BLUE), Specular=g.add_(g.mul(u, 0.5), 0.2),
            Roughness=g.sub(0.9, g.mul(v, 0.6)), Normal=normal, WorldHeight=height,
            Mask=g.sub(1.0, g.mul(u, 0.8)), Displacement=g.add_(g.mul(u, 0.8), 0.1),
            Mask4=g.append(g.join(u, v, g.sub(1.0, u)), g.add_(g.mul(v, 0.5), 0.25)))
    return "writes every channel.", {}


def write_level(g):
    """페이지의 level을 적는다. 칸의 자리는 판 안에서 0..1이다."""
    cell = g.div(g.mask(g.relative_position(), "rg"), CELL_PITCH)
    inside = lambda x: g.sub(g.mul(g.frac(x), CELL_PITCH / PLATE_SIZE),
                             0.5 * (CELL_PITCH / PLATE_SIZE - 1.0))
    g.unlit(WRITER_COLOR)
    g.write(Mask4=g.append(
        g.join(g.div(g.view_property("RuntimeVirtualTextureOutputLevel"), 8.0),
               inside(g.mask(cell, "r")), inside(g.add_(g.mask(cell, "g"), 0.5))),
        g.div(g.view_property("RuntimeVirtualTextureMaxLevel"), 8.0)))
    return "writes the page level.", {}


def stamp(g):
    g.unlit(WRITER_COLOR)
    g.write(BaseColor=STAMP_COLOR, Opacity=STAMP_OPACITY)
    return "writes a half transparent color and nothing else.", {}


def read_all(content):
    """판을 v로 다섯 띠로 나눠 여덟 속성을 모두 낸다."""
    def build(g):
        node = g.read(content)
        _, v = g.plate_uv()
        height = g.sub(node["WorldHeight"], g.mask(g.object_position(), "b"))
        mask = node["Mask4"]
        bands = [
            node["BaseColor"],
            g.add_(g.mul(node["Normal"], 0.5), 0.5),
            g.join(node["Specular"], node["Roughness"], node["Mask"]),
            g.join(g.add_(g.div(height, HEIGHT_SCALE), 0.5), node["Displacement"],
                   g.mask(mask, "a")),
            g.mask(mask, "rgb"),
        ]
        color = bands[0]
        for index in range(1, BANDS):
            color = g.lerp(color, bands[index], g.step(index / BANDS, v))
        g.unlit(color)
        return f"reads every attribute of a {content} virtual texture.", {}
    return build


def read_level(g):
    g.unlit(level_color(g, g.read("Mask4", parameter=True)))
    return "reads the page level.", {}


def read_level_masked(g):
    """칸의 오른쪽 절반만 남는다. 자르는 값도 가상 텍스처에서 읽는다."""
    node = g.read("Mask4", parameter=True)
    g.unlit(level_color(g, node))
    g.out(OpacityMask=g.step(0.5, g.mask(node["Mask4"], "g")))
    return "masked by the virtual texture.", {"traits.blendMode": "Masked"}


def read_level_additive(channel, adaptive=False):
    """level을 채널 하나에 더한다. 겹쳐도 순서가 상관없다."""
    def build(g):
        level = g.mask(g.read("Mask4", parameter=True, adaptive=adaptive)["Mask4"], "r")
        g.unlit(g.join(*[level if index == channel else 0.0 for index in range(3)]))
        source = " of an adaptive virtual texture" if adaptive else ""
        return f"adds the page level{source} to channel {channel}.", {
            **TRANSLUCENT, "traits.blendMode": "Additive"}
    return build


def read_level_volume(g):
    """빛을 받지 않는 검은 표면의 emissive다. 조명은 볼륨에서 읽는 방식이다.

    방식이 Surface면 반사와 방향 볼륨까지 읽어, GLES의 한 단계 텍스처 16개를 넘는다.
    """
    g.surface("DefaultLit", BaseColor=(0.0, 0.0, 0.0), Specular=0.0, Roughness=1.0,
              EmissiveColor=level_color(g, g.read("Mask4", parameter=True)), Opacity=1.0)
    return "translucent, lit by the translucency volume.", {
        **TRANSLUCENT, "traits.translucency.lightingMode": "VolumetricNonDirectional"}


def read_level_decal(g):
    g.surface("DefaultLit", EmissiveColor=level_color(g, g.read("Mask4", parameter=True)),
              Opacity=1.0)
    # 데칼은 메시의 정점 입력을 쓰지 않는다.
    return "an emissive decal.", {"traits.domain": "DeferredDecal",
                                  "traits.blendMode": "Translucent", "usage.vertexInputs": None}


def receiver(g):
    g.surface("DefaultLit", BaseColor=(0.0, 0.0, 0.0), Specular=0.0, Roughness=1.0)
    return "a black surface below the decal.", {}


def read_height(g):
    """정점에서 읽은 높이로 판을 옮기고, 옮긴 높이를 색으로 낸다."""
    position = g.mask(g.world_position(), "b")
    g.unlit(g.join(g.add_(g.div(g.mask(g.relative_position(), "b"), HEIGHT_SCALE), 0.5), 0.0, 0.0))
    g.out(WorldPositionOffset=g.join(
        0.0, 0.0, g.sub(g.read("WorldHeight", parameter=True)["WorldHeight"], position)))
    return "moves its vertices to the height in the virtual texture.", {}


def read_mip_level(g):
    """level을 직접 준다. 좌표도 직접 주고 한 바퀴 밖을 읽는다."""
    center = g.mask(SCENE_CENTER, "rg")
    offset = g.sub(g.mask(g.world_position(), "rg"), center)
    uv = g.add_(g.div(offset, LEVEL_SIZE), 1.5)
    g.unlit(level_color(g, g.read("Mask4", parameter=True, mode="MipLevel", wraps=True,
                                  Coordinates=uv, MipValue=MIP_LEVEL)))
    return "a given mip level with wrapped coordinates.", {}


def read_mip_bias(g):
    g.unlit(level_color(g, g.read("Mask4", parameter=True, mode="MipBias", MipValue=MIP_BIAS)))
    return "a mip bias.", {}


def read_derivative_uv(g):
    step = DERIVATIVE_TEXELS / LEVEL_TEXELS
    g.unlit(level_color(g, g.read("Mask4", parameter=True, mode="DerivativeUV", DDX=(step, 0.0),
                                  DDY=(0.0, step))))
    return "given UV derivatives.", {}


def read_derivative_world(g):
    step = DERIVATIVE_TEXELS * LEVEL_SIZE / LEVEL_TEXELS
    g.unlit(level_color(g, g.read("Mask4", parameter=True, mode="DerivativeWorld",
                                  DDX=(step, 0.0, 0.0), DDY=(0.0, step, 0.0))))
    return "given world derivatives.", {}


def background(g):
    g.unlit(BACKGROUND_COLOR)
    return "the plane behind every plate.", {}


MATERIALS = {
    "M_VtWrite": write_all,
    "M_VtWriteLevel": write_level,
    "M_VtStamp": stamp,
    **{f"M_VtRead{content}": read_all(content) for content in CONTENTS},
    "M_VtReadLevel": read_level,
    "M_VtReadLevelMasked": read_level_masked,
    "M_VtReadLevelAdditive0": read_level_additive(0),
    "M_VtReadLevelAdditive1": read_level_additive(1),
    "M_VtReadLevelAdditive2": read_level_additive(2, adaptive=True),
    "M_VtReadLevelVolume": read_level_volume,
    "M_VtReadLevelDecal": read_level_decal,
    "M_VtReceiver": receiver,
    "M_VtReadHeight": read_height,
    "M_VtReadMipLevel": read_mip_level,
    "M_VtReadMipBias": read_mip_bias,
    "M_VtReadDerivativeUv": read_derivative_uv,
    "M_VtReadDerivativeWorld": read_derivative_world,
    "M_VtBackground": background,
}


def import_script():
    lines = [
        "#!/usr/bin/env bash",
        "# Import commands generated by make_virtual_texture.py (do not edit). Run from anywhere:",
        "# it uses RocksCommandlet from the repository root to delete and rebuild",
        "# Content/VirtualTexture. Asset ids are fixed, so running it again gives the same assets.",
        "set -euo pipefail",
        'here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'repo="$(cd "$here/../../../../.." && pwd)"',
        'cd "$repo"',
        'tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"',
        f"project={CONTENT_ROOT}",
        f"src={CONTENT_ROOT}/Sources/VirtualTexture",
        'run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }',
        'rm -rf "$project/Content/VirtualTexture"',
    ]
    # 머티리얼이 참조하므로 가상 텍스처가 먼저다.
    for content in CONTENTS:
        name = "VT_" + content
        lines.append(f"run asset-new RuntimeVirtualTexture {GAME_ROOT}/{name} "
                     f"--asset-id={test_id('asset', name)} content={content} "
                     "tileCountLog2=4 tileSize=Texels64")
    lines.append(f"run asset-new RuntimeVirtualTexture {GAME_ROOT}/{ADAPTIVE_NAME} "
                 f"--asset-id={test_id('asset', ADAPTIVE_NAME)} content=Mask4 "
                 "tileCountLog2=11 tileSize=Texels64 isAdaptive=true")
    for name in MATERIALS:
        lines.append(f'run asset-import {GAME_ROOT}/{name} "$src/{name}.rmaterial" '
                     f"--asset-id={test_id('asset', name)}")
    return "\n".join(lines) + "\n"


def source_text(name, build):
    graph = VirtualTextureGraph(name)
    comment, properties = build(graph)
    return graph.document("Runtime virtual texture test (make_virtual_texture.py): " + comment,
                          properties)


def main():
    for name, build in MATERIALS.items():
        write_text(os.path.join(HERE, f"{name}.rmaterial"), source_text(name, build))
    write_text(os.path.join(HERE, "import_virtual_texture.sh"), import_script())


if __name__ == "__main__":
    main()
