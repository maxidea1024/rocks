"""Fetch the pinned Sponza and Vanguard samples from their distributors and import them locally."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
from urllib.request import urlopen

HERE = Path(__file__).resolve().parent
PROJECT = HERE / "LocalSamples"
SPONZA = ("https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/"
          "e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Sponza/glTF/")
SOLDIER = ("https://raw.githubusercontent.com/mrdoob/three.js/"
           "37d6f280a5cd642e801469bb048f52300d31258e/examples/models/gltf/Soldier.glb")

# Indices in the pinned Sponza sample. Mixed window and metal slots are excluded.
SPONZA_STONE_MATERIALS = (5, 6, 7, 8, 9, 10, 12, 22, 23)
SPONZA_GROUND_PRIMITIVE = 46
SPONZA_TILE_MATERIAL = 9
STONE_ROUGHNESS_BLEND = 0.42
STONE_NORMAL_SCALE = 1.15
POLISHED_FLOOR_ROUGHNESS = 0.10
POLISHED_FLOOR_METALLIC = 0.62
POLISHED_FLOOR_COLOR_SCALE = 0.78
POLISHED_FLOOR_NORMAL_SCALE = 0.24


def fetch(url, path, digest):
    if path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest() == digest:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with urlopen(url, timeout=90) as response:
        data = response.read()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Source hash mismatch for {path.name}")
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        temporary = Path(stream.name)
        stream.write(data)
    try:
        temporary.replace(path)
    finally:
        temporary.unlink(missing_ok=True)


def prepare_matte_sponza(sources, document):
    from PIL import Image

    # glTF masks store occlusion in R, roughness in G and metallic in B.
    roughness_lut = [
        round(value + (255 - value) * STONE_ROUGHNESS_BLEND) for value in range(256)
    ]
    matte_textures = {}
    for index in SPONZA_STONE_MATERIALS:
        material = document["materials"][index]
        if normal := material.get("normalTexture"):
            normal["scale"] = normal.get("scale", 1.0) * STONE_NORMAL_SCALE

        mask = material["pbrMetallicRoughness"]["metallicRoughnessTexture"]
        source_texture = mask["index"]
        if source_texture not in matte_textures:
            texture = document["textures"][source_texture].copy()
            image = document["images"][texture["source"]].copy()
            path = sources / image["uri"]
            with Image.open(path) as original:
                red, green, blue = original.convert("RGB").split()
            output = path.with_name(path.stem + "-stone-matte.png")
            Image.merge("RGB", (red, green.point(roughness_lut), blue)).save(output)
            image.update(uri=output.name, mimeType="image/png")
            texture["source"] = len(document["images"])
            document["images"].append(image)
            matte_textures[source_texture] = len(document["textures"])
            document["textures"].append(texture)
        mask["index"] = matte_textures[source_texture]

    # The upper gallery shares this material with the ground plane in the pinned mesh.
    ground = document["meshes"][0]["primitives"][SPONZA_GROUND_PRIMITIVE]
    if ground["material"] != SPONZA_TILE_MATERIAL:
        raise ValueError("Unexpected floor primitive in the pinned Sponza sample")
    floor = deepcopy(document["materials"][SPONZA_TILE_MATERIAL])
    floor["name"] = "Sponza polished floor"
    pbr = floor["pbrMetallicRoughness"]
    # Tune the demo floor's specular response independently of the gallery tiles.
    pbr.pop("metallicRoughnessTexture")
    pbr["roughnessFactor"] = POLISHED_FLOOR_ROUGHNESS
    pbr["metallicFactor"] = POLISHED_FLOOR_METALLIC
    base = pbr["baseColorFactor"]
    pbr["baseColorFactor"] = [*(channel * POLISHED_FLOOR_COLOR_SCALE for channel in base[:3]), base[3]]
    if normal := floor.get("normalTexture"):
        normal["scale"] *= POLISHED_FLOOR_NORMAL_SCALE / STONE_NORMAL_SCALE
    ground["material"] = len(document["materials"])
    document["materials"].append(floor)

    path = sources / "SponzaMatte.gltf"
    path.write_text(json.dumps(document, indent=2) + "\n", encoding="utf-8")
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("commandlet", type=Path)
    parser.add_argument("--sponza-matte", action="store_true",
                        help="Import only the matte stone Sponza variant (requires Pillow).")
    args = parser.parse_args()
    executable = args.commandlet.resolve(strict=True)
    sources = PROJECT / "Sources"
    manifest = json.loads((HERE / "external_sample_hashes.json").read_bytes())

    def download(item):
        name, digest = item
        fetch(SOLDIER if name == "Soldier.glb" else SPONZA + name, sources / name, digest)

    download_items = [(name, digest) for name, digest in manifest.items()
                      if not args.sponza_matte or name != "Soldier.glb"]
    with ThreadPoolExecutor(max_workers=6) as pool:
        list(pool.map(download, download_items))

    (PROJECT / "Content").mkdir(exist_ok=True)
    (PROJECT / "ExternalSamples.rocksproject").write_text(
        '{"fileVersion":1,"engineVersion":"0.1","modules":[]}\n', encoding="utf-8")
    document = json.loads((sources / "Sponza.gltf").read_bytes())
    sponza_source = sources / "Sponza.gltf"
    sponza_name = "Sponza"
    if args.sponza_matte:
        sponza_source = prepare_matte_sponza(sources, document)
        sponza_name = "SponzaMatte"
    inputs = ["--source.source=" + str(sponza_source)]
    for key, role in [("buffers", "buffer"), ("images", "image")]:
        for index, entry in enumerate(document[key]):
            inputs.append(f"--source.{role}:{index}={sources / entry['uri']}")

    def run(*arguments):
        subprocess.run([executable, *arguments, "--project=" + str(PROJECT)], cwd=PROJECT, check=True)

    samples = [(sponza_name, "gltf_static_mesh", inputs)]
    if not args.sponza_matte:
        samples.append(("Vanguard", "gltf_skeletal_mesh", [str(sources / "Soldier.glb")]))
    for name, importer, arguments in samples:
        asset = "/Game/" + name
        if (PROJECT / "Content" / (name + ".rasset")).exists():
            run("asset-reimport", asset)
        else:
            run("asset-import", asset, *arguments, "--importer=" + importer)


if __name__ == "__main__":
    main()
