#!/usr/bin/env python3
"""render target에 그리는 시험 머티리얼을 만든다(Docs/Design/RenderTargetTexture 7.6절).

이 폴더에 머티리얼 소스(M_Target*.rmaterial)와 임포트 명령(import_target_draw.sh)을 쓴다. 출력은 byte까지
늘 같다(id는 이름에서 uuid5로 정한다). 값의 기대는 Programs/Sandbox/Private/MaterialSceneTargetDraw.cpp가
이 파일의 상수와 따로 계산한다. 여기서 값을 바꾸면 그쪽도 바꾼다.

사용: python Programs/Sandbox/TestContent/Sources/TargetDraw/make_target_draw.py
      bash Programs/Sandbox/TestContent/Sources/TargetDraw/import_target_draw.sh
"""
import os
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
sys.path.insert(0, os.path.join(REPO, "Tools", "Material"))

from material_graph import MaterialGraph, write_text

# 에셋, 노드, 파라미터 id는 모두 이 공간의 uuid5다.
ID_NAMESPACE = uuid.UUID("5e0b7d1c-93f4-4a6e-8d25-6c1f0b9a7e34")
GAME_ROOT = "/Game/TargetDraw"
CONTENT_ROOT = "Programs/Sandbox/TestContent"
# 그림 파라미터의 기본값이다(T_MaterialChecker). 시험은 늘 다른 텍스처를 준다.
CHECKER_ID = "0b3c5a01-2c41-4f6e-9a1d-7d2e5b8c0001"

COLOR = (0.6, 0.3, 0.1)
OPACITY = 0.25
UI_OPACITY = 0.5
TRANSMITTANCE = (0.9, 0.6, 0.3)
BRIGHT = 1.0e6
FRESNEL_BASE = 0.25
OFFSET_PIXELS = 8.0
SCALE = 1.0 / 32.0

SURFACE = {"usage.vertexInputs": "RenderTargetQuad"}
UI = {"traits.domain": "UserInterface"}


def test_id(*parts):
    return str(uuid.uuid5(ID_NAMESPACE, ":".join(str(part) for part in parts)))


class TargetGraph(MaterialGraph):
    def __init__(self, name):
        super().__init__(name, test_id)

    def channel(self, index):
        return self.op("Material.TextureCoordinate", "TextureCoordinateProperties",
                       {"coordinateIndex": index})

    def image(self, mip):
        """그림 파라미터 Image의 정해진 mip이다."""
        value = {"texture": {"assetId": CHECKER_ID, "expectedClass": "Texture2D"},
                 "samplerType": "Color", "samplerSource": "ClampWorldGroupSettings",
                 "mipValueMode": "MipLevel", "constMipValue": mip,
                 "parameterName": "Image", "parameterId": self.make_id(self.name, "param", "Image")}
        node = self.add("Material.TextureSampleParameter2D", "TextureSampleParameter2DProperties",
                        value)
        self.link(self.channel(0), node, "Coordinates")
        return node["RGB"]

    def join(self, r, g, b):
        return self.append(self.append(r, g), b)

    def unlit(self, color, opacity=None):
        inputs = {"EmissiveColor": color}
        if opacity is not None:
            inputs["Opacity"] = opacity
        self.surface("Unlit", **inputs)

    def ui(self, color, opacity):
        """User Interface 표면 노드다. ui_pins와 함께 두 길을 모두 지난다."""
        node = self.add("Material.SurfaceUserInterface")
        self.link(color, node, "Color")
        self.link(opacity, node, "Opacity")
        self.link(node, self.output, "Surface")

    def ui_pins(self, color, opacity):
        """결과 노드의 핀에 바로 잇는다."""
        self.out(EmissiveColor=color, Opacity=opacity)


def weighted(g, uv):
    """UV 두 축을 한 채널에 담는다: u / 2 + v / 4."""
    return g.add_(g.mul(g.mask(uv, "r"), 0.5), g.mul(g.mask(uv, "g"), 0.25))


def values(g):
    """UV 채널 0과 1이다. 가로와 세로가 달라도 되는지 본다."""
    uv = g.channel(0)
    g.unlit(g.join(g.mask(uv, "r"), g.mask(uv, "g"), weighted(g, g.channel(1))))
    return "UV channels 0 and 1.", SURFACE


def image(mip, usage):
    def build(g):
        g.unlit(g.image(mip))
        return f"mip {mip} of the texture parameter Image.", usage
    return build


def blend(mode):
    def build(g):
        g.unlit(COLOR, OPACITY)
        return f"a constant color and opacity, {mode} blend.", {**SURFACE, "traits.blendMode": mode}
    return build


def alpha_composite(g):
    """이 블렌드의 opacity는 표면 노드가 아니라 결과 노드의 핀이다."""
    g.unlit(COLOR)
    g.out(Opacity=OPACITY)
    return "a constant color and opacity, AlphaComposite blend.", {
        **SURFACE, "traits.blendMode": "AlphaComposite"}


def alpha_holdout(g):
    """이 블렌드는 depth of field 앞의 반투명 pass여야 컴파일된다."""
    g.unlit(COLOR, OPACITY)
    return "a constant color and opacity, AlphaHoldout blend.", {
        **SURFACE, "traits.blendMode": "AlphaHoldout",
        "traits.translucency.pass": "BeforeDepthOfField"}


def constant(g):
    g.unlit(COLOR)
    return "a constant color.", SURFACE


def masked(g):
    """왼쪽 절반만 남는다."""
    g.unlit(COLOR)
    g.out(OpacityMask=g.step(g.mask(g.channel(0), "r"), 0.5))
    return "masked: the left half remains.", {**SURFACE, "traits.blendMode": "Masked"}


def thin(g):
    """specular가 0이라 반사로 잃는 빛이 없고 투과가 상수와 같다."""
    g.surface("ThinTranslucent", BaseColor=(0.0, 0.0, 0.0), Specular=0.0, Roughness=1.0,
              EmissiveColor=COLOR, Opacity=OPACITY, TransmittanceColor=TRANSMITTANCE,
              ThinTranslucentSurfaceCoverage=1.0)
    return "thin translucent with a colored transmittance.", {
        **SURFACE, "traits.blendMode": "Translucent",
        "traits.translucency.lightingMode": "SurfacePerPixelLighting"}


def transmittance(mode):
    """투과 색이 있는 Unlit 표면이다. 덮은 비율은 1이다."""
    def build(g):
        node = g.op("Material.SurfaceUnlit", EmissiveColor=COLOR, TransmittanceColor=TRANSMITTANCE)
        g.link(node, g.output, "Surface")
        return f"unlit with a colored transmittance, {mode} blend.", {
            **SURFACE, "traits.blendMode": mode}
    return build


def slab(g):
    """무게를 준 slab 하나다. 평균 자유 경로가 없어 덮은 부분은 뒤를 다 가린다."""
    layer = g.op("Material.SurfaceSlab", "SurfaceSlabProperties", {},
                 DiffuseAlbedo=(0.0, 0.0, 0.0), EmissiveColor=COLOR)
    g.link(g.op("Material.SurfaceWeight", A=layer, Weight=OPACITY), g.output, "Surface")
    return "a weighted emissive slab.", {
        **SURFACE, "traits.blendMode": "Translucent",
        "traits.translucency.lightingMode": "SurfacePerPixelLighting"}


def bright(mode):
    def build(g):
        g.unlit((BRIGHT, 1.0, 0.0), None if mode == "Opaque" else OPACITY)
        return f"red is above the largest 16 bit float, {mode} blend.", {
            **SURFACE, "traits.blendMode": mode}
    return build


def ui_bright(g):
    g.ui_pins((BRIGHT, 1.0, 0.0), 1.0)
    return "User Interface: red is above the largest 16 bit float.", UI


def times(g):
    """요청에 담긴 시간 셋이다."""
    return g.join(g.time(), g.op("Material.Time", "TimeProperties", {"ignorePause": True}),
                  g.op("Material.DeltaTime"))


def time_values(g):
    g.unlit(times(g))
    return "time, real time and delta time.", SURFACE


def ui_time(g):
    g.ui_pins(times(g), 1.0)
    return "User Interface: time, real time and delta time.", UI


def view(g):
    """Fresnel은 정면이라 기본 반사율과 같다."""
    camera = g.mask(g.camera_vector(), "b")
    facing = g.add_(g.mul(g.two_sided_sign(), 0.5), 0.5)
    g.unlit(g.join(g.fresnel(5.0, FRESNEL_BASE), facing, camera))
    return "two sided: Fresnel, the facing sign and the camera vector.", {
        **SURFACE, "traits.twoSided": True}


def offset(g):
    """사각형을 오른쪽으로 옮긴다. 월드 위치는 옮긴 뒤의 값이고 UV는 사각형에 붙어 있다."""
    position = g.mul(g.world_position(), SCALE)
    g.unlit(g.join(g.mask(position, "r"), g.mask(position, "g"), g.mask(g.channel(0), "r")))
    g.out(WorldPositionOffset=(OFFSET_PIXELS, 0.0, 0.0))
    return "world position offset to the right.", SURFACE


def object_values(g):
    """물체의 가운데와 경계다. 장면의 물체 행을 읽는 자리가 남아 있으면 드러난다."""
    g.unlit(g.join(g.mask(g.mul(g.object_position(), SCALE), "r"),
                   g.mul(g.op("Material.ObjectRadius"), SCALE),
                   g.mask(g.mul(g.op("Material.ObjectBounds"), SCALE), "g")))
    return "the object position, radius and bounds.", SURFACE


def ui_channels(g):
    """UI의 채널 2, 3, 4다: 1, 요소의 픽셀 크기, 로컬 UV."""
    size = g.mul(g.channel(3), SCALE)
    g.ui(g.join(g.mask(size, "r"), weighted(g, g.channel(4)),
                g.add_(g.mul(g.mask(g.channel(2), "r"), 0.25), g.mask(size, "g"))), UI_OPACITY)
    return "User Interface: UV channels 2, 3 and 4.", {**UI, "traits.blendMode": "Translucent"}


def ui_additive(g):
    g.ui(COLOR, UI_OPACITY)
    return "User Interface: additive.", {**UI, "traits.blendMode": "Additive"}


def ui_blend(mode):
    def build(g):
        g.ui_pins(COLOR, OPACITY)
        return f"User Interface: {mode} blend.", {**UI, "traits.blendMode": mode}
    return build


def ui_masked(g):
    """왼쪽 절반만 남는다."""
    g.ui_pins(COLOR, 1.0)
    g.out(OpacityMask=g.step(g.mask(g.channel(0), "r"), 0.5))
    return "User Interface: masked, the left half remains.", {**UI, "traits.blendMode": "Masked"}


MATERIALS = {
    "M_TargetValues": values,
    "M_TargetConstant": constant,
    "M_TargetImageMip0": image(0, SURFACE),
    "M_TargetImageMip1": image(1, SURFACE),
    "M_TargetTranslucent": blend("Translucent"),
    "M_TargetAdditive": blend("Additive"),
    "M_TargetModulate": blend("Modulate"),
    "M_TargetAlphaComposite": alpha_composite,
    "M_TargetAlphaHoldout": alpha_holdout,
    "M_TargetMasked": masked,
    "M_TargetThin": thin,
    "M_TargetTransmittance": transmittance("Translucent"),
    "M_TargetColoredTransmittance": transmittance("TranslucentColoredTransmittance"),
    "M_TargetSlab": slab,
    "M_TargetBright": bright("Opaque"),
    "M_TargetBrightTranslucent": bright("Translucent"),
    "M_TargetBrightAdditive": bright("Additive"),
    "M_TargetBrightModulate": bright("Modulate"),
    "M_TargetTime": time_values,
    "M_TargetView": view,
    "M_TargetOffset": offset,
    "M_TargetObject": object_values,
    "M_TargetUiChannels": ui_channels,
    "M_TargetUiAdditive": ui_additive,
    "M_TargetUiModulate": ui_blend("Modulate"),
    "M_TargetUiAlphaComposite": ui_blend("AlphaComposite"),
    "M_TargetUiAlphaHoldout": ui_blend("AlphaHoldout"),
    "M_TargetUiMasked": ui_masked,
    "M_TargetUiBright": ui_bright,
    "M_TargetUiTime": ui_time,
    # 그린 대상을 같은 프레임의 view가 읽는다.
    "M_TargetScreen": image(0, {"traits.twoSided": True}),
}


def import_script():
    lines = [
        "#!/usr/bin/env bash",
        "# Import commands generated by make_target_draw.py (do not edit). Run from anywhere: it",
        "# uses RocksCommandlet from the repository root to delete and rebuild Content/TargetDraw.",
        "# Asset ids are fixed, so running it again gives the same assets.",
        "set -euo pipefail",
        'here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"',
        'repo="$(cd "$here/../../../../.." && pwd)"',
        'cd "$repo"',
        'tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"',
        f"project={CONTENT_ROOT}",
        f"src={CONTENT_ROOT}/Sources/TargetDraw",
        'run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }',
        'rm -rf "$project/Content/TargetDraw"',
    ]
    for name in MATERIALS:
        lines.append(f'run asset-import {GAME_ROOT}/{name} "$src/{name}.rmaterial" '
                     f"--asset-id={test_id('asset', name)}")
    return "\n".join(lines) + "\n"


def main():
    for name, build in MATERIALS.items():
        graph = TargetGraph(name)
        comment, properties = build(graph)
        write_text(os.path.join(HERE, f"{name}.rmaterial"),
                   graph.document("Render target draw test (make_target_draw.py): " + comment,
                                  properties))
    write_text(os.path.join(HERE, "import_target_draw.sh"), import_script())


if __name__ == "__main__":
    main()
