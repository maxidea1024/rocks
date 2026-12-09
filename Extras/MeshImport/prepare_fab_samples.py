"""Import the two CC BY Fab samples through UE 5.8 and RocksExport."""

import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import zipfile


HERE = Path(__file__).resolve().parent
SOURCES = HERE / "Samples" / "Sources" / "Fab"
NAMES = ("TurquoiseDress", "SciFiFemale")
SCIFI_ARCHIVE_MEMBER = "fbc7c5300062fcde359cd4767b822a4e.glb"
REQUEST = "ROCKS_FAB_SAMPLE_IMPORT_DIR"
IMPORT_ROOT = "/Game/FabSamples"


def prepare_sources(output):
    original = (SOURCES / "TurquoiseDress.glb").read_bytes()
    magic, version, length, json_size, chunk_type = struct.unpack_from("<4sIIII", original)
    if (magic, version, length, chunk_type) != (b"glTF", 2, len(original), 0x4E4F534A):
        raise ValueError("Expected a glTF 2.0 binary container")

    header_size = struct.calcsize("<4sIIII")
    chunk_end = header_size + json_size
    document = json.loads(original[header_size:chunk_end])
    # Reset the whole-model offset. The rotation, accessors and image bytes are preserved.
    mesh_node, = document["nodes"]
    mesh_node.pop("translation", None)
    data = json.dumps(document, separators=(",", ":")).encode("utf-8")
    data += b" " * (-len(data) % 4)
    payload = memoryview(original)[chunk_end:]
    header = struct.pack(
        "<4sIIII", magic, version, header_size + len(data) + len(payload), len(data), chunk_type
    )
    with (output / "TurquoiseDress.glb").open("wb") as destination:
        destination.write(header)
        destination.write(data)
        destination.write(payload)

    with zipfile.ZipFile(SOURCES / "SciFiFemale.zip") as archive:
        with archive.open(SCIFI_ARCHIVE_MEMBER) as source:
            with (output / "SciFiFemale.glb").open("wb") as destination:
                shutil.copyfileobj(source, destination)


def import_in_unreal(output):
    import unreal

    editor = unreal.EditorAssetLibrary
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    graph = unreal.MaterialEditingLibrary
    inputs = unreal.MaterialProperty
    samplers = unreal.MaterialSamplerType
    paths = []
    for name in NAMES:
        destination = f"{IMPORT_ROOT}/{name}"
        task = unreal.AssetImportTask()
        task.filename = str(output / f"{name}.glb")
        task.destination_path = destination
        task.automated = True
        task.save = True
        tools.import_asset_tasks([task])

        assets = [unreal.load_asset(path) for path in editor.list_assets(destination, recursive=True)]
        mesh, = [asset for asset in assets if isinstance(asset, unreal.StaticMesh)]
        textures = {
            asset.get_name(): asset for asset in assets if isinstance(asset, unreal.Texture2D)
        }
        material_name = "M_RocksSurface"
        material_path = f"{destination}/{material_name}"
        material = editor.load_asset(material_path) if editor.does_asset_exist(material_path) else (
            tools.create_asset(material_name, destination, unreal.Material, unreal.MaterialFactoryNew())
        )
        if not material:
            raise RuntimeError(f"Cannot create {material_path}")

        # Keep the same PBR maps without the Interchange template's unrelated feature branches.
        graph.delete_all_material_expressions(material)
        material.set_editor_property("two_sided", True)

        def texture_sample(texture, sampler, y):
            node = graph.create_material_expression(
                material, unreal.MaterialExpressionTextureSample, -330, y
            )
            node.set_editor_property("texture", texture)
            node.set_editor_property("sampler_type", sampler)
            return node

        color = texture_sample(textures["texture_pbr_20250901"], samplers.SAMPLERTYPE_COLOR, 0)
        normal = texture_sample(
            textures["texture_pbr_20250901_normal"], samplers.SAMPLERTYPE_NORMAL, 240
        )
        masks_texture = textures["texture_pbr_20250901_metallic-texture_pbr_20250901_roughness"]
        masks_texture.set_editor_property("srgb", False)
        editor.save_loaded_asset(masks_texture)
        masks = texture_sample(masks_texture, samplers.SAMPLERTYPE_LINEAR_COLOR, 480)
        specular = graph.create_material_expression(
            material, unreal.MaterialExpressionConstant, -330, 720
        )
        # The source doubles untinted dielectric reflectance from 0.04 to 0.08.
        specular.set_editor_property("r", 1.0)

        for node, output_name, target in (
            (color, "RGB", inputs.MP_BASE_COLOR),
            (normal, "RGB", inputs.MP_NORMAL),
            (masks, "G", inputs.MP_ROUGHNESS),
            (masks, "B", inputs.MP_METALLIC),
            (specular, "", inputs.MP_SPECULAR),
        ):
            if not graph.connect_material_property(node, output_name, target):
                raise RuntimeError(f"Cannot connect {target} in {material_path}")

        graph.recompile_material(material)
        mesh.set_material(0, material)
        if not editor.save_loaded_asset(material) or not editor.save_loaded_asset(mesh):
            raise RuntimeError(f"Cannot save material and mesh for {name}")
        paths.append(mesh.get_path_name())

    (output / "mesh-paths.json").write_text(json.dumps(paths), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path, help="Path to UnrealEditor-Cmd.exe")
    parser.add_argument("unreal_project", type=Path, help="Scratch project with RocksExport and Python enabled")
    parser.add_argument("commandlet", type=Path, help="Path to RocksCommandlet.exe")
    args = parser.parse_args()

    rocks_project = HERE / "LocalSamples"
    if not (rocks_project / "ExternalSamples.rocksproject").is_file():
        parser.error("Run prepare_external_samples.py to initialize the Rocks sample project first.")

    editor = args.editor.resolve(strict=True)
    unreal_project = args.unreal_project.resolve(strict=True)
    commandlet = args.commandlet.resolve(strict=True)
    output = unreal_project.parent / "FabExchange"
    output.mkdir(exist_ok=True)
    prepare_sources(output)
    paths_file = output / "mesh-paths.json"
    paths_file.unlink(missing_ok=True)
    editor_command = [editor, unreal_project, "-unattended", "-nopause", "-nosplash", "-nullrhi"]
    env = dict(os.environ, **{REQUEST: str(output)})
    subprocess.run(
        [*editor_command, "-run=pythonscript", f"-script={Path(__file__).resolve()}",
         f"-abslog={output / 'unreal-import.log'}"],
        env=env, check=True,
    )
    meshes = json.loads(paths_file.read_text(encoding="utf-8"))

    # Keep the bundle so the Rocks source records remain available for reimport.
    directory = Path(tempfile.mkdtemp(prefix="exchange-", dir=output))
    bundle = directory / "FabCharacters.rxbundle"
    subprocess.run(
        [*editor_command, "-run=RocksExport", f"-Assets={','.join(meshes)}",
         f"-Out={bundle}", f"-abslog={output / 'unreal-export.log'}"],
        check=True,
    )
    subprocess.run(
        [commandlet, "asset-import-unreal", bundle, "--root=/Game/Fab",
         f"--project={rocks_project}"],
        check=True,
    )


if __name__ == "__main__":
    if REQUEST in os.environ:
        import_in_unreal(Path(os.environ[REQUEST]))
    else:
        main()
