"""Fetches the UE 5.8 Niagara plugin content packages (.uasset) that the UE clone keeps in gitdeps.

Usage: python -I fetch_niagara_content.py <Unreal Engine 5.8 clone> <out dir>

Reads <clone>/Engine/Build/Commit.gitdeps.xml (the list UE Setup uses), downloads only the packs holding
Engine/Plugins/FX/Niagara/Content/ files, checks every file's SHA-1 and writes it below <out dir> with its
clone path. generate_library.py then reads <out dir>/Engine/Plugins/FX/Niagara/Content. The clone itself is
not touched.
"""

import gzip
import hashlib
import sys
import urllib.request
import xml.etree.ElementTree as ET
from pathlib import Path

PREFIX = "Engine/Plugins/FX/Niagara/Content/"
TIMEOUT_SECONDS = 120


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    root = ET.parse(Path(sys.argv[1]) / "Engine" / "Build" / "Commit.gitdeps.xml").getroot()
    out_dir = Path(sys.argv[2])
    base = root.get("BaseUrl")
    files = {item.get("Name"): item.get("Hash") for item in root.iter("File") if item.get("Name").startswith(PREFIX)}
    blobs = {blob.get("Hash"): blob for blob in root.iter("Blob")}
    packs = {pack.get("Hash"): pack for pack in root.iter("Pack")}
    by_pack = {}
    for name, hashed in files.items():
        by_pack.setdefault(blobs[hashed].get("PackHash"), []).append(name)

    written = 0
    for index, (pack_hash, names) in enumerate(sorted(by_pack.items())):
        pack = packs[pack_hash]
        url = f"{base}/{pack.get('RemotePath')}/{pack_hash}"
        request = urllib.request.Request(url, headers={"User-Agent": "gitdeps-client"})
        with urllib.request.urlopen(request, timeout=TIMEOUT_SECONDS) as response:
            data = gzip.decompress(response.read())
        for name in names:
            blob = blobs[files[name]]
            offset = int(blob.get("PackOffset"))
            content = data[offset:offset + int(blob.get("Size"))]
            if hashlib.sha1(content).hexdigest() != files[name]:
                raise SystemExit(f"hash mismatch: {name}")
            target = out_dir / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
            written += 1
        print(f"pack {index + 1}/{len(by_pack)}: {written} files", flush=True)
    print(f"done: {written} files")


if __name__ == "__main__":
    main()
