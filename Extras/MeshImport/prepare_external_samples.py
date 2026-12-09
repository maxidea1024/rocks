"""Fetch the pinned Sponza and Vanguard samples from their distributors and import them locally."""

import argparse
from concurrent.futures import ThreadPoolExecutor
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("commandlet", type=Path)
    args = parser.parse_args()
    executable = args.commandlet.resolve(strict=True)
    sources = PROJECT / "Sources"
    manifest = json.loads((HERE / "external_sample_hashes.json").read_bytes())

    def download(item):
        name, digest = item
        fetch(SOLDIER if name == "Soldier.glb" else SPONZA + name, sources / name, digest)

    with ThreadPoolExecutor(max_workers=6) as pool:
        list(pool.map(download, manifest.items()))

    (PROJECT / "Content").mkdir(exist_ok=True)
    (PROJECT / "ExternalSamples.rocksproject").write_text(
        '{"fileVersion":1,"engineVersion":"0.1","modules":[]}\n', encoding="utf-8")
    document = json.loads((sources / "Sponza.gltf").read_bytes())
    inputs = ["--source.source=" + str(sources / "Sponza.gltf")]
    for key, role in [("buffers", "buffer"), ("images", "image")]:
        for index, entry in enumerate(document[key]):
            inputs.append(f"--source.{role}:{index}={sources / entry['uri']}")

    def run(*arguments):
        subprocess.run([executable, *arguments, "--project=" + str(PROJECT)], cwd=PROJECT, check=True)

    for name, importer, arguments in [
        ("Sponza", "gltf_static_mesh", inputs),
        ("Vanguard", "gltf_skeletal_mesh", [str(sources / "Soldier.glb")]),
    ]:
        asset = "/Game/" + name
        if (PROJECT / "Content" / (name + ".rasset")).exists():
            run("asset-reimport", asset)
        else:
            run("asset-import", asset, *arguments, "--importer=" + importer)


if __name__ == "__main__":
    main()
