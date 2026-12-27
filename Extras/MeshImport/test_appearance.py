"""두 재질·두 UV 세트·비대칭 PNG를 실제 패키지로 변환하고 다시 연다."""

import argparse
import base64
import json
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path

from test_import import gltf_source


def image():
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    # 위쪽은 빨강·초록, 아래쪽은 파랑·흰색. 마지막 픽셀은 반투명이다.
    pixels = bytes.fromhex("ff0000ff 00ff00ff 0000ffff ffffff80")
    rows = b"\0" + pixels[:8] + b"\0" + pixels[8:]
    header = struct.pack(">2I5B", 2, 2, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


USD = """#usda 1.0
def Mesh "Panel" (prepend apiSchemas = ["MaterialBindingAPI"]) {
    int[] faceVertexCounts = [3,3]
    int[] faceVertexIndices = [0,1,2,0,2,3]
    point3f[] points = [(0,0,0),(1,0,0),(1,1,0),(0,1,0)]
    texCoord2f[] primvars:st = [(0,0),(1,0),(1,1),(0,1)] (interpolation = "vertex")
    texCoord2f[] primvars:detail = [(0,0),(1,0),(1,1),(0,1),(.25,.75)] (interpolation = "faceVarying")
    int[] primvars:detail:indices = [0,1,2,4,2,3]
    rel material:binding = </Paint>
    bool doubleSided = true
    uniform token subdivisionScheme = "none"
    def GeomSubset "Other" (prepend apiSchemas = ["MaterialBindingAPI"]) {
        uniform token elementType = "face"
        uniform token familyName = "materialBind"
        int[] indices = [1]
        rel material:binding = </Metal>
    }
}
def Material "Paint" {
    token outputs:surface.connect = </Paint/Surface.outputs:surface>
    def Shader "Surface" {
        uniform token info:id = "UsdPreviewSurface"
        color3f inputs:diffuseColor.connect = </Paint/Image.outputs:rgb>
        float inputs:opacity.connect = </Paint/Image.outputs:a>
        float inputs:opacityThreshold = .25
        token outputs:surface
    }
    def Shader "Image" {
        uniform token info:id = "UsdUVTexture"
        asset inputs:file = @paint.png@
        token inputs:wrapS = "mirror"
        token inputs:sourceColorSpace = "sRGB"
        float2 inputs:st.connect = </Paint/Reader.outputs:result>
        float3 outputs:rgb
        float outputs:a
    }
    def Shader "Reader" {
        uniform token info:id = "UsdPrimvarReader_float2"
        string inputs:varname = "detail"
        float2 outputs:result
    }
}
def Material "Metal" {
    token outputs:surface.connect = </Metal/Surface.outputs:surface>
    def Shader "Surface" {
        uniform token info:id = "UsdPreviewSurface"
        float inputs:metallic = .8
        float inputs:roughness = .3
    }
}
"""


def gltf():
    document, binary = gltf_source(False)
    attributes = document["meshes"][0]["primitives"][0]["attributes"]
    for channel, coordinates in enumerate(((0, 0, 1, 0, 1, 1), (.25, .75, 1, 1, 0, 1))):
        document["bufferViews"].append({"buffer": 0, "byteOffset": len(binary), "byteLength": 24})
        binary += struct.pack("<6f", *coordinates)
        attributes["TEXCOORD_" + str(channel)] = len(document["accessors"])
        document["accessors"].append({"bufferView": len(document["bufferViews"]) - 1,
                                      "componentType": 5126, "count": 3, "type": "VEC2"})
    document["buffers"] = [{"byteLength": len(binary),
                            "uri": "data:application/octet-stream;base64," + base64.b64encode(binary).decode()}]
    document["meshes"][0]["primitives"] = [{"attributes": attributes, "material": i} for i in range(2)]
    view = {"index": 0, "texCoord": 1}
    document["images"] = [{"uri": "paint.png"}]
    document["samplers"] = [{"wrapS": 33648}]
    document["textures"] = [{"source": 0, "sampler": 0}]
    document["materials"] = [
        {"name": "Paint", "doubleSided": True, "alphaMode": "MASK", "alphaCutoff": .25,
         "normalTexture": view,
         "pbrMetallicRoughness": {"baseColorTexture": view, "metallicRoughnessTexture": view}},
        {"name": "Metal", "pbrMetallicRoughness": {"metallicFactor": .8, "roughnessFactor": .3}}]
    return document


def without_images(fmt, original):
    """그림이 없을 때만 다르게 읽히는 입력을 더한다: glTF 법선·발광, USD fallback."""
    if fmt == "usd":
        changed = original.replace("asset inputs:file = @paint.png@",
                                   "asset inputs:file = @paint.png@\n        float4 inputs:fallback = (.625,.25,.125,1)")
        assert changed != original
        return changed
    document = json.loads(original)
    view = {"index": 0, "texCoord": 1}
    document["materials"][0].update(normalTexture=view, emissiveTexture=view, emissiveFactor=[1, 1, 1])
    return json.dumps(document)


def verify(commandlet, project, cook):
    (project / "Content").mkdir(exist_ok=True)
    (project / "Appearance.rocksproject").write_text('{"fileVersion":1,"engineVersion":"0.1","modules":[]}')
    texture = project / "paint.png"
    texture.write_bytes(image())

    def run(*args, success=True, errors=False):
        result = subprocess.run([commandlet, *args, "--project=" + str(project)], cwd=project,
                                capture_output=True, encoding="utf-8", errors="replace")
        if (result.returncode == 0) != success:
            raise AssertionError((args, result.stdout, result.stderr))
        return result.stdout + result.stderr if errors else result.stdout

    def info(asset):
        return json.loads(run("asset-info", asset, "--all", "--json"))

    for fmt in ("usd", "gltf"):
        name = fmt.upper()
        asset = "/Game/" + name
        source = project / ("panel." + ("usda" if fmt == "usd" else fmt))
        original = USD if fmt == "usd" else json.dumps(gltf())
        source.write_text(original)
        run("asset-import", asset, "--importer=" + fmt + "_static_mesh", "--source.source=" + str(source),
            "--source.image:0=" + str(texture))
        mesh = info(asset)
        slots = [slot["material"] for slot in mesh["materialSlots"]]
        assert slots == [asset + "_Material_0", asset + "_Material_1"], slots
        lod = mesh["sourceLods"][0]["source"]
        assert lod["polygonGroupCount"] == 2 and lod["triangleCount"] == 2
        assert next(a for a in lod["attributes"] if a["name"] == "TexCoord")["channels"] == 2
        surface = info(slots[0])
        traits = surface["traits"]
        assert traits["twoSided"] and traits["blendMode"] == "Masked" and traits["opacityMaskClipValue"] == .25
        graph = surface["graph"]["graphs"][0]
        nodes = {node["id"]: node["type"] for node in graph["nodes"]}
        endpoints = {(nodes[e["fromNode"]], e["fromPin"], nodes[e["toNode"]], e["toPin"])
                     for e in graph["edges"]}
        assert ("Material.SurfaceFromShadingModel", "Result", "Material.Output", "Surface") in endpoints
        assert ("Material.Multiply", "Result", "Material.SurfaceFromShadingModel", "BaseColor") in endpoints
        samples = {edge["fromPin"] for edge in graph["edges"] if nodes[edge["fromNode"]] == "Material.TextureSample"}
        assert samples == ({"RGB", "A"} if fmt == "usd" else {"RGB", "A", "G", "B"}), samples
        refs = surface["referencedTextures"]
        textures = [info(ref) for ref in refs]
        assert sorted(tex["srgb"] for tex in textures) == ([True] if fmt == "usd" else [False, False, True])
        # glTF 노멀 맵은 초록 채널이 위쪽을 가리키므로 노멀 맵 하나만 뒤집어 쿠킹한다.
        flipped = [tex for tex in textures if tex["flipGreenChannel"]]
        assert [tex["compressionSettings"] for tex in flipped] == ([] if fmt == "usd" else ["Normalmap"]), textures
        for tex in textures:
            assert tex["addressX"] == "Mirror"
            pixels = tex["source"]
            assert (pixels["sizeX"], pixels["sizeY"], pixels["format"]) == (2, 2, "RGBA8"), pixels
            assert pixels["bulk"]["hash"] == "8ea37163383ca3d695854a64c852ef0e1231d70b2e6d6098d3109d92e520b52e", pixels
        packages = sorted((project / "Content").glob(name + "*.rasset"))
        ids = [p.read_bytes()[32:48] for p in packages]
        run("asset-reimport", asset)
        assert ids == [p.read_bytes()[32:48] for p in packages]
        assert info(slots[0]) == surface and info(asset) == mesh
        previous = [p.read_bytes() for p in packages]
        broken = original.replace("indices = [1]", "indices = [9]") if fmt == "usd" else original.replace('"texCoord": 1', '"texCoord": 7')
        assert broken != original
        source.write_text(broken)
        run("asset-reimport", asset, success=False)
        assert previous == [p.read_bytes() for p in packages]
        if fmt == "usd":
            incomplete = original.replace('uniform token subdivisionScheme',
                                          'uniform token subsetFamily:materialBind:familyType = "partition"\n    uniform token subdivisionScheme')
            source.write_text(incomplete)
            run("asset-reimport", asset, success=False)
            assert previous == [p.read_bytes() for p in packages]
        source.write_text(original)
        if cook:
            config = project / "Config" / "CookSettings.json5"
            config.parent.mkdir(exist_ok=True)
            # Forward+의 D3D11 형식은 머티리얼에 텍스처 2장만 남긴다(Docs/Design/Renderer 7.4절). 여기서는 그 한도가
            # 아니라 색·노멀·거칠기를 가진 임포트 결과가 쿠킹되는지 보므로 Deferred로 쿠킹한다.
            settings = {"alwaysCook": ["/Game/"], "renderPaths": ["Deferred"]}
            config.write_text(json.dumps(settings), encoding="utf-8")
            run("asset-cook", "--profile=Windows")
            for target in [asset, *slots, *refs]:
                run("asset-load-cooked", "--profile=Windows", target)
        # 역할을 주지 않으면 문서 옆의 그림을 찾는다. 그림이 없으면 텍스처 없는 머티리얼과 경고다.
        automatic = "/Game/Auto" + name
        run("asset-import", automatic, "--source.source=" + str(source), "--source.image:0=" + str(texture))
        found = info(automatic + "_Material_0")
        assert len(found["referencedTextures"]) == len(refs), found["referencedTextures"]
        run("asset-reimport", automatic, "--source.image:7=" + str(texture), success=False)
        texture.unlink()
        bare = "/Game/Bare" + name
        lit = project / ("lit." + ("usda" if fmt == "usd" else fmt))
        lit.write_text(without_images(fmt, original))
        printed = run("asset-import", bare, str(lit), errors=True)
        assert "MissingSourceIgnored" in printed, printed
        plain = info(bare + "_Material_0")
        assert not plain["referencedTextures"], plain["referencedTextures"]
        plain = plain["graph"]["graphs"][0]
        nodes = {node["id"]: node for node in plain["nodes"]}
        assert "Material.TextureSample" not in {node["type"] for node in nodes.values()}
        linked = {edge["toPin"]: nodes[edge["fromNode"]] for edge in plain["edges"]
                  if nodes[edge["toNode"]]["type"] == "Material.SurfaceFromShadingModel"}
        if fmt == "gltf":
            # 곱할 그림이 없는 법선·발광 계수는 뺀다.
            assert "BaseColor" in linked and not {"Normal", "EmissiveColor"} & set(linked), linked
        else:
            # 그림이 없으면 셰이더의 fallback 값이다.
            constant = base64.b64decode(linked["BaseColor"]["properties"]["bytes"])
            assert all(struct.pack("<f", value) in constant for value in (.625, .125, .25)), linked["BaseColor"]
        # 이미 있는 머티리얼과 텍스처는 그림 없이 다시 임포트해도 그대로고(MXD19), 기록도 남는다.
        kept = sorted((project / "Content").glob("Auto" + name + "_*.rasset"))
        contents = [p.read_bytes() for p in kept]
        printed = run("asset-reimport", automatic, errors=True)
        assert "MissingSourceIgnored" in printed and "OrphanedOutput" not in printed, printed
        assert info(automatic + "_Material_0") == found
        assert contents == [p.read_bytes() for p in kept]
        texture.write_bytes(image())
        printed = run("asset-reimport", automatic, errors=True)
        assert "MissingSourceIgnored" not in printed and "OrphanedOutput" not in printed, printed
        assert info(automatic + "_Material_0") == found
        print(name, "PASS", len(packages), "packages", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("commandlet", type=Path)
    parser.add_argument("--cook", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        verify(args.commandlet.resolve(), Path(folder), args.cook)
