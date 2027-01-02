#!/usr/bin/env bash
# Import what make_displacement.py wrote. Run from anywhere: it uses RocksCommandlet from the
# repository root. Asset ids are fixed, so running it again gives the same assets.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../../../.." && pwd)"
cd "$repo"
tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"
project=Programs/Sandbox/TestContent
src="$project/Sources"
run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }
run asset-import /Game/Textures/T_PolyteDisplacement "$src/Polyte/T_PolyteDisplacement.png" --asset-id=9d0c4b1e-52a7-4f36-8c1b-60e2f7a3d511 --compressionSettings=Grayscale --srgb=false
run asset-import /Game/Materials/M_PolyteDisplaced "$src/Materials/M_PolyteDisplaced.rmaterial" --asset-id=9d0c4b1e-52a7-4f36-8c1b-60e2f7a3d512
run asset-import /Game/Materials/M_PolyteDisplacedTexture "$src/Materials/M_PolyteDisplacedTexture.rmaterial" --asset-id=9d0c4b1e-52a7-4f36-8c1b-60e2f7a3d513
run asset-import /Game/Materials/M_PolyteDisplacedOnly "$src/Materials/M_PolyteDisplacedOnly.rmaterial" --asset-id=9d0c4b1e-52a7-4f36-8c1b-60e2f7a3d514
