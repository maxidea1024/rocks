#!/usr/bin/env bash
# Import the IES light profile test sources (Docs/Design/Renderer 32.14.6 RS9e3a) into
# Content/Ies with fixed asset ids. Run from anywhere: it uses RocksCommandlet from the repository
# root. The .ies files are written by hand for the renderer self-test (scene P).
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../../../.." && pwd)"
cd "$repo"
tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"
project=Programs/Sandbox/TestContent
src=Programs/Sandbox/TestContent/Sources/Ies
run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project="$project"; }
rm -rf "$project/Content/Ies"
run asset-import /Game/Ies/IES_Axial "$src/IES_Axial.ies" --asset-id=5b2f0c3e-1a47-4c8e-9d61-7e3a52f4b101
run asset-import /Game/Ies/IES_Quadrant "$src/IES_Quadrant.ies" --asset-id=5b2f0c3e-1a47-4c8e-9d61-7e3a52f4b102
run asset-import /Game/Ies/IES_Full "$src/IES_Full.ies" --asset-id=5b2f0c3e-1a47-4c8e-9d61-7e3a52f4b103
