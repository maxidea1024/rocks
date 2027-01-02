#!/usr/bin/env python3
"""Write the displacement test content of scene PY (Docs/Design/Polyte 9.9): a height map and the
three materials that push the surface by the same height. PolyteTestShape::DisplacementHeight computes
that height on the CPU, so change both together. Then run import_displacement.sh.
"""
import json
import os

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
MATERIALS = os.path.join(HERE, "..", "Materials")
TEXTURE_ID = "9d0c4b1e-52a7-4f36-8c1b-60e2f7a3d511"
WAVES_AROUND = 6
WAVES_DOWN = 2
MAGNITUDE = 20.0


def write_texture():
    width, height = 512, 256
    u = (np.arange(width) + 0.5) / width
    v = (np.arange(height) + 0.5) / height
    wave = np.outer(np.sin(2 * np.pi * WAVES_DOWN * v), np.sin(2 * np.pi * WAVES_AROUND * u))
    texels = np.round((0.5 + 0.5 * wave) * 255).astype(np.uint8)
    Image.fromarray(texels, "L").save(os.path.join(HERE, "T_PolyteDisplacement.png"),
                                      optimize=True)


def write_material(name, graph, comment, traits, nodes, edges):
    prefix = f"00000000-0000-{graph}-0001-"
    full = lambda n: prefix + f"{n:012x}"
    node_list = []
    for number, (kind, properties, value) in enumerate(nodes, 1):
        node = {"id": full(number), "type": "Material." + kind, "typeVersion": 1}
        if properties:
            node["properties"] = {"type": properties, "value": value}
        node_list.append(node)
    edge_list = [{"from": [full(a), out], "to": [full(b), pin]} for a, out, b, pin in edges]
    document = {
        "format": "rocks.material-source",
        "formatVersion": 1,
        "properties": {
            "usage.vertexInputs": "StaticMesh,SkinnedMesh,Polyte",
            **traits,
            "traits.displacement.enableTessellation": True,
            "traits.displacement.magnitude": MAGNITUDE,
            "traits.displacement.center": 0.5,
        },
        "graph": {
            "format": "rocks.graph-document", "formatVersion": 1, "domain": "Material",
            "documentFormatVersion": 1, "mainGraph": full(0),
            "graphs": [{"id": full(0), "role": "Main", "nodes": node_list, "edges": edge_list,
                        "comments": [], "bookmarks": []}],
        },
    }
    with open(os.path.join(MATERIALS, name + ".rmaterial"), "w", encoding="utf-8",
              newline="\n") as out:
        out.write("// " + comment + "\n" + json.dumps(document, indent=2) + "\n")


def custom(code, output, description, *inputs):
    return ("CustomHlsl", "CustomHlslProperties",
            {"code": code, "outputType": output, "description": description,
             "inputs": [{"inputName": name} for name in inputs]})


def constant3(r, g, b):
    return ("Constant3", "Constant3Properties", {"constant": {"r": r, "g": g, "b": b, "a": 1.0}})


SURFACE = ("SurfaceFromShadingModel", "SurfaceFromShadingModelProperties",
           {"shadingModelOverride": "DefaultLit"})
UV = ("TextureCoordinate", "TextureCoordinateProperties",
      {"coordinateIndex": 0, "uTiling": 1.0, "vTiling": 1.0, "unMirrorU": False,
       "unMirrorV": False})


def main():
    write_texture()
    write_material(
        "M_PolyteDisplaced", "9d0c",
        "Polyte PY12e self-test material (Docs/Design/Polyte 9.9, scene PY): DefaultLit masked, "
        "base color = (UV 0, 0.5), opacity mask = 0 where frac(UV 0 x * 8) < 0.3, displacement = "
        "0.5 + 0.5 sin(12 pi u) sin(4 pi v). Written by Sources/Polyte/make_displacement.py.",
        {"traits.blendMode": "Masked"},
        [("Output", None, None), SURFACE, UV,
         custom("return float3(UV, 0.5);", "Float3", "UV 0 as color", "UV"),
         custom("return frac(UV.x * 8.0) < 0.3 ? 0.0 : 1.0;", "Float1",
                "Eight stripes around the sphere", "UV"),
         custom(f"return 0.5 + 0.5 * sin(UV.x * {2 * WAVES_AROUND}.0 * 3.14159265) * "
                f"sin(UV.y * {2 * WAVES_DOWN}.0 * 3.14159265);", "Float1", "Height", "UV")],
        [(2, "Result", 1, "Surface"), (3, "Result", 4, "UV"), (4, "Result", 2, "BaseColor"),
         (3, "Result", 5, "UV"), (5, "Result", 1, "OpacityMask"), (3, "Result", 6, "UV"),
         (6, "Result", 1, "Displacement")])
    write_material(
        "M_PolyteDisplacedTexture", "9d0d",
        "Polyte PY12e self-test material (Docs/Design/Polyte 9.9, scene PY): DefaultLit opaque, "
        "base color = (0.25, 0.5, 0.75), world position offset = time * (0, 20, 10) cm, "
        "displacement = T_PolyteDisplacement. Written by Sources/Polyte/make_displacement.py.",
        {},
        [("Output", None, None), SURFACE, constant3(0.25, 0.5, 0.75),
         ("Time", "TimeProperties", {}), constant3(0.0, 20.0, 10.0), ("Multiply", None, None),
         ("TextureSample", "TextureSampleProperties",
          {"texture": {"assetId": TEXTURE_ID, "expectedClass": "Texture2D"},
           "samplerType": "LinearGrayscale", "samplerSource": "FromTextureAsset"})],
        [(2, "Result", 1, "Surface"), (3, "Result", 2, "BaseColor"), (4, "Result", 6, "A"),
         (5, "Result", 6, "B"), (6, "Result", 1, "WorldPositionOffset"),
         (7, "R", 1, "Displacement")])
    write_material(
        "M_PolyteDisplacedOnly", "9d0e",
        "Polyte self-test material (Docs/Design/Polyte 9.9, scene PY): DefaultLit opaque, base "
        "color = (UV 0, 0.5), displacement = 0.5 + 0.5 sin(12 pi u) sin(4 pi v). Nothing else "
        "changes its shape, so it is drawn without splitting where the displacement faded out. "
        "Written by Sources/Polyte/make_displacement.py.",
        {},
        [("Output", None, None), SURFACE, UV,
         custom("return float3(UV, 0.5);", "Float3", "UV 0 as color", "UV"),
         custom(f"return 0.5 + 0.5 * sin(UV.x * {2 * WAVES_AROUND}.0 * 3.14159265) * "
                f"sin(UV.y * {2 * WAVES_DOWN}.0 * 3.14159265);", "Float1", "Height", "UV")],
        [(2, "Result", 1, "Surface"), (3, "Result", 4, "UV"), (4, "Result", 2, "BaseColor"),
         (3, "Result", 5, "UV"), (5, "Result", 1, "Displacement")])


if __name__ == "__main__":
    main()
