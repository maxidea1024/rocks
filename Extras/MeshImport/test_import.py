"""USD 및 glTF 플러그인을 실제 Commandlet으로 임포트하고 재임포트한다."""

import argparse
import base64
import json
from pathlib import Path
import struct
import subprocess
import tempfile


def gltf_source(skinned):
    positions = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
    binary = bytearray(positions)
    views = [{"buffer": 0, "byteLength": len(positions)}]
    accessors = [{
        "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
        "min": [0, 0, 0], "max": [1, 1, 0],
    }]
    attributes = {"POSITION": 0}
    document = {
        "asset": {"version": "2.0"},
        "bufferViews": views,
        "accessors": accessors,
        "meshes": [{"primitives": [{"attributes": attributes}]}],
        "nodes": [{"mesh": 0}],
        "scenes": [{"nodes": [0]}],
        "scene": 0,
    }

    def accessor(payload, component, count, shape):
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(payload)})
        binary.extend(payload)
        accessors.append({
            "bufferView": len(views) - 1, "componentType": component, "count": count, "type": shape,
        })
        return len(accessors) - 1

    if skinned:
        attributes["JOINTS_0"] = accessor(bytes([1, 0, 0, 0] * 3), 5121, 3, "VEC4")
        weights = [1, 0, 0, 0, 0.25, 0.75, 0, 0, 0, 1, 0, 0]
        attributes["WEIGHTS_0"] = accessor(struct.pack("<12f", *weights), 5126, 3, "VEC4")
        identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
        child = identity.copy()
        child[13] = -1
        matrices = accessor(struct.pack("<32f", *child, *identity), 5126, 2, "MAT4")
        document["nodes"] = [{"mesh": 0, "skin": 0}, {"name": "Root", "children": [2]},
                             {"name": "Child", "translation": [0, 1, 0]}]
        document["scenes"][0]["nodes"].append(1)
        times = accessor(struct.pack("<2f", 0, 1 / 60), 5126, 2, "SCALAR")
        accessors[times].update(min=[0], max=[1 / 60])
        motion = accessor(struct.pack("<6f", 0, 1, 0, 0, 2, 0), 5126, 2, "VEC3")
        document["animations"] = [{"samplers": [{"input": times, "output": motion}],
                                   "channels": [{"sampler": 0, "target": {"node": 2, "path": "translation"}}]}]
        target = accessor(struct.pack("<9f", 0, 0, 0, 0, 0.05, 0, 0, 0, 0),
                          5126, 3, "VEC3")
        document["meshes"][0]["extras"] = {"targetNames": ["Blink"]}
        document["meshes"][0]["primitives"][0]["targets"] = [{"POSITION": target}]
        values = accessor(struct.pack("<2f", 0, 1), 5126, 2, "SCALAR")
        document["animations"][0]["samplers"].append(
            {"input": times, "output": values, "interpolation": "STEP"})
        document["animations"][0]["channels"].append(
            {"sampler": 1, "target": {"node": 0, "path": "weights"}})
        document["skins"] = [{"joints": [2, 1], "inverseBindMatrices": matrices}]

    document["buffers"] = [{"byteLength": len(binary)}]
    return document, bytes(binary)


def usd_source(skinned):
    mesh = """int[] faceVertexCounts = [3]
        int[] faceVertexIndices = [0, 1, 2]
        point3f[] points = [(0,0,0), (1,0,0), (0,1,0)]
        uniform token subdivisionScheme = "none"
"""
    header = '#usda 1.0\n(metersPerUnit = 1\n upAxis = "Y")\n'
    if not skinned:
        return header + 'def Mesh "Triangle" {\n' + mesh + '}\n'

    return header + '''def SkelRoot "Rig" {
    def Skeleton "Bones" {
        uniform token[] joints = ["Root", "Root/Child"]
        uniform matrix4d[] bindTransforms = [
            ((1,0,0,0),(0,1,0,0),(0,0,1,0),(0,0,0,1)),
            ((1,0,0,0),(0,1,0,0),(0,0,1,0),(0,1,0,1))]
    }
    def Mesh "Triangle" (prepend apiSchemas = ["SkelBindingAPI"]) {
        int[] primvars:skel:jointIndices = [0,1,0,1,0,1] (
            elementSize = 2
            interpolation = "vertex")
        float[] primvars:skel:jointWeights = [1,0,0.25,0.75,0,1] (
            elementSize = 2
            interpolation = "vertex")
''' + mesh + '    }\n    rel skel:skeleton = </Rig/Bones>\n}\n'


def verify(commandlet, project):
    (project / "Content").mkdir()
    (project / "Check.rocksproject").write_text(
        '{"fileVersion":1,"engineVersion":"0.1","modules":[]}', encoding="utf-8")

    def run(*args, success=True):
        process = subprocess.run([commandlet, *args, "--project=" + str(project)],
                                 cwd=project, capture_output=True, encoding="utf-8", errors="replace")
        if (process.returncode == 0) != success:
            raise RuntimeError(f"{args}\n{process.stdout}\n{process.stderr}")
        return process.stdout

    for name in ("Usda", "Gltf", "Glb", "External", "UsdSkin", "GltfSkin"):
        skinned = name.endswith("Skin")
        document, binary = gltf_source(skinned)
        options = []
        if name.startswith("Usd"):
            source = project / (name + ".usda")
            source.write_text(usd_source(skinned), encoding="utf-8")
        elif name == "Glb":
            source = project / "triangle.glb"
            payload = json.dumps(document).encode()
            payload += b" " * (-len(payload) % 4)
            chunks = struct.pack("<I4s", len(payload), b"JSON") + payload
            chunks += struct.pack("<I4s", len(binary), b"BIN\0") + binary
            source.write_bytes(struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks)
        else:
            source = project / (name + ".gltf")
            if name == "External":
                sidecar = project / "mesh.bin"
                sidecar.write_bytes(binary)
                document["buffers"][0]["uri"] = sidecar.name
                options = ["--importer=gltf_static_mesh", "--source.source=" + str(source),
                           "--source.buffer:0=" + str(sidecar)]
            else:
                uri = base64.b64encode(binary).decode("ascii")
                document["buffers"][0]["uri"] = "data:application/octet-stream;base64," + uri
            source.write_text(json.dumps(document), encoding="utf-8")

        if not options:
            options = [str(source)]
        if skinned:
            options += ["--importer=" + ("usd" if name.startswith("Usd") else "gltf") + "_skeletal_mesh"]
        asset = "/Game/" + name
        if name == "GltfSkin":
            original = document.copy()
            del original["animations"]
            source.write_text(json.dumps(original), encoding="utf-8")
        result = run("asset-import", asset, *options)
        if name == "GltfSkin":
            source.write_text(json.dumps(document), encoding="utf-8")
            run("asset-reimport", asset)
        packages = [project / "Content" / (name + ".rasset")]
        if skinned:
            skeleton = asset + "_Skeleton"
            if skeleton not in result:
                raise AssertionError(result)
            owner = run("asset-info", skeleton, "--import")
            if "import.owner=" + asset + " " not in owner:
                raise AssertionError(owner)
            packages.append(project / "Content" / (name + "_Skeleton.rasset"))
        if name == "GltfSkin":
            clip = asset + "_Animation_0"
            data = json.loads(run("asset-info", clip, "--all", "--json"))
            assert data["skeleton"] == skeleton and data["source"]["frameCount"] == 1
            assert data["targetFrameRate"]["defaultRate"] == {"numerator": 60, "denominator": 1}
            tracks = {track["bone"]: track for track in data["source"]["boneTracks"]}
            assert set(tracks) == {"Root", "Child"}
            assert tracks["Child"]["translation"]["rawBytes"] == 24
            curves = {curve["name"]: curve for curve in data["source"]["curves"]}
            blink = curves["Blink"]["curve"]["keys"]
            assert [key["value"] for key in blink] == [0, 1] and blink[0]["interp"] == "Constant"
            skeleton_data = json.loads(run("asset-info", skeleton, "--all", "--json"))
            assert any(curve["name"] == "Blink" and curve["isMorphTarget"]
                       for curve in skeleton_data["curves"])
            packages.append(project / "Content" / (name + "_Animation_0.rasset"))
        identity = run("asset-info", asset, "--import", "--json")
        run("asset-reimport", asset)
        if run("asset-info", asset, "--import", "--json") != identity:
            raise AssertionError("Reimport changed asset identity or its source record")
        previous = [package.read_bytes() for package in packages]
        if name == "GltfSkin":
            # 정수 가중치에는 normalized가 필요하다. 32비트 실수 accessor에는 허용되지 않는다.
            weight_index = document["meshes"][0]["primitives"][0]["attributes"]["WEIGHTS_0"]
            document["accessors"][weight_index]["normalized"] = True
            source.write_text(json.dumps(document), encoding="utf-8")
        else:
            source.write_bytes(b"invalid")
        run("asset-reimport", asset, success=False)
        if [package.read_bytes() for package in packages] != previous:
            raise AssertionError("Failed reimport changed the saved package")
        print(name, "PASS")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("commandlet", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        verify(args.commandlet.resolve(), Path(directory))
