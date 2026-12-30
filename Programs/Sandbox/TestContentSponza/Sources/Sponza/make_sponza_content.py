#!/usr/bin/env python3
"""Builds the assets of the courtyard in Programs/Sandbox/TestContentSponza (Docs/Design/Ignis 13.3.2).

Usage:   python make_sponza_content.py [--only=<text>]     (--only reruns the steps whose path has the text)
Needs:   Textures/ (make_sponza_textures.py), Export/ (export_sponza.py), RocksCommandlet (ROCKS_COMMANDLET, or the Debug
         build of this repository).
"""
import ast
import json
import os
import pathlib
import struct
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
PROJECT, REPO = HERE.parents[1], HERE.parents[4]
sys.dont_write_bytecode = True
sys.path[:0] = [str(HERE), str(REPO / "Tools/Material")]
from material_graph import MaterialGraph, write_text  # noqa: E402
from sponza_ids import asset_id, make_id  # noqa: E402

ROOT = "/Game/Sponza"
TOOL = os.environ.get("ROCKS_COMMANDLET", str(REPO / "out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe"))
SHEETS = ("Ashlar", "Stone", "Paver", "Plaster", "Wood", "Clay", "Fabric")


def surfaces():
    """SURFACES of sponza_parts.py. That module needs Blender, so the table is read from its source."""
    for node in ast.parse((HERE / "sponza_parts.py").read_text(encoding="utf-8")).body:
        if isinstance(node, ast.Assign) and getattr(node.targets[0], "id", "") == "SURFACES":
            return ast.literal_eval(node.value)
    sys.exit("make_sponza_content.py: sponza_parts.py has no SURFACES table")


def texture_param(g, name, default, sampler):
    value = {"parameterName": name, "parameterId": make_id(g.name, "param", name), "samplerSource": "FromTextureAsset", "samplerType": sampler,
             "texture": {"assetId": asset_id(default), "expectedClass": "Texture2D"}}
    node = g.add("Material.TextureSampleParameter2D", "TextureSampleParameter2DProperties", value); g.link(g.uv(), node, "Coordinates"); return node


def m_textured(g):
    """sponza_parts.material makes the same surface in Blender."""
    base = texture_param(g, "Base", "T_SponzaStone_BC", "Color"); packed = texture_param(g, "Packed", "T_SponzaStone_NRA", "LinearColor")
    # Green points up the texture (glTF); the engine's points down.
    slope = g.mul(g.sub(g.mul(g.mask(packed["RGB"], "rg"), 2.0), 1.0), g.append(1.0, -1.0))
    up = g.power(g.saturate(g.sub(1.0, g.dot(slope, slope))), .5)
    g.surface("DefaultLit", BaseColor=g.mul(base["RGB"], g.vector_param("Tint", (1.0, 1.0, 1.0))), Metallic=0.0, Specular=0.5,
              Roughness=g.saturate(g.mul(packed["B"], g.scalar_param("Roughness", 1.0))), Normal=g.append(slope, up))
    g.out(AmbientOcclusion=packed["A"])
    return "stone, plaster, wood, clay and cloth"


def m_plain(g):
    g.surface("DefaultLit", BaseColor=g.vector_param("Tint", (.5, .5, .5)), Metallic=0.0, Specular=0.5, Roughness=g.scalar_param("Roughness", .5),
              EmissiveColor=g.mul(g.vector_param("Emissive", (0.0, 0.0, 0.0)), g.scalar_param("Luminance", 0.0)))
    return "iron, leaves, white balls and flames"


PARENTS = {"M_SponzaTextured": m_textured, "M_SponzaPlain": m_plain}


def run(args):
    done = subprocess.run([TOOL, *args, f"--project={PROJECT}"], cwd=REPO, capture_output=True, text=True, encoding="utf-8")
    if done.returncode:
        sys.exit(f"make_sponza_content.py: {' '.join(args[:3])} failed ({done.returncode})\n{done.stdout[-3000:]}{done.stderr[-3000:]}")
    return done.stdout


def fresh(path):
    folder, name = (PROJECT / "Content" / path.removeprefix("/Game/")).parent, path.rsplit("/", 1)[1]
    for old in (*folder.glob(name + ".rasset"), *folder.glob(name + "_Material_*.rasset")):
        old.unlink()


def instance(name, parent, scalars, vectors, textures):
    args = ["asset-new", "MaterialInstance", f"{ROOT}/Materials/{name}", f"--asset-id={asset_id(name)}", f"parent={ROOT}/Materials/{parent}"]
    for field, rows in (("scalarOverrides", scalars), ("vectorOverrides", vectors), ("textureOverrides", textures)):
        for i, (param, value) in enumerate(rows.items()):
            args += [f"{field}[{i}]={{}}", f"{field}[{i}].key.ownerAssetId={asset_id(parent)}", f"{field}[{i}].key.parameterId={make_id(parent, 'param', param)}"]
            if field == "vectorOverrides":
                args += [f"{field}[{i}].value.{c}={v:g}" for c, v in zip("rgba", (*value, 1))]
            else:
                args.append(f"{field}[{i}].value={value if isinstance(value, str) else format(value, 'g')}")
    return args


def slots(glb):
    data = glb.read_bytes(); return [m["name"] for m in json.loads(data[20:20 + struct.unpack("<I", data[12:16])[0]])["materials"]]


def main():
    if unknown := [a for a in sys.argv[1:] if not a.startswith("--only=")]:
        sys.exit(f"make_sponza_content.py: unknown option {unknown[0]}\n{__doc__}")
    only = next((a.removeprefix("--only=") for a in sys.argv[1:]), ""); wanted = lambda path: only in path
    for sheet in SHEETS:
        for kind, options in (("BC", ["--compressionSettings=Default"]), ("NRA", ["--compressionSettings=BC7", "--srgb=false"])):
            name = f"T_Sponza{sheet}_{kind}"; path = f"{ROOT}/Textures/{name}"
            if wanted(path):
                fresh(path); run(["asset-import", path, str(HERE / f"Textures/{name}.png"), f"--asset-id={asset_id(name)}", *options]); print(name)
    (HERE / "Materials").mkdir(exist_ok=True)
    for name, build in PARENTS.items():
        g = MaterialGraph(name, make_id); comment = build(g); source = HERE / f"Materials/{name}.rmaterial"; path = f"{ROOT}/Materials/{name}"
        write_text(source, g.document("Courtyard: " + comment, {}))
        if wanted(path):
            fresh(path); run(["asset-import", path, str(source), f"--asset-id={asset_id(name)}"]); print(name)
    for surface, (sheet, _, tint, rough, emissive, nits) in surfaces().items():
        name = f"MI_Sponza{surface}"; path = f"{ROOT}/Materials/{name}"
        if not wanted(path):
            continue
        fresh(path)
        if sheet:
            run(instance(name, "M_SponzaTextured", {"Roughness": rough}, {"Tint": tint}, {"Base": f"{ROOT}/Textures/T_Sponza{sheet}_BC", "Packed": f"{ROOT}/Textures/T_Sponza{sheet}_NRA"}))
        else:
            run(instance(name, "M_SponzaPlain", {"Roughness": rough, "Luminance": nits}, {"Tint": tint, "Emissive": emissive or (0, 0, 0)}, {}))
        print(name)
    pieces = json.loads((HERE / "Export/pieces.json").read_text(encoding="utf-8"))
    for name, row in pieces.items():
        path, glb = f"{ROOT}/Meshes/{name}", HERE / f"Export/{name}.glb"
        if not wanted(path):
            continue
        fresh(path); made = run(["asset-import", path, str(glb), f"--asset-id={asset_id(name)}"])
        run(["asset-set", path, *[f"materialSlots[{i}].material={ROOT}/Materials/MI_Sponza{s}" for i, s in enumerate(slots(glb))],
             f"lightMapResolution={row['lightmap']}", f"sourceLods[0].build.minLightmapResolution={row['lightmap']}", "sourceLods[0].build.generateLightmapUVs=true"])
        for line in made.splitlines():                              # the importer's own flat materials are not used
            if ": output Material_" in line:
                run(["asset-delete", line.split()[3]])
        print(name, row)


if __name__ == "__main__":
    main()
