#!/usr/bin/env bash
# Rebuilds /Engine/Materials/Widgets from the sources in this folder (Docs/Design/UiToolkit 53.11.7, UH6e3).
# Asset ids are fixed, so running it again gives the same assets. Run from anywhere. Without a build in out/,
# set ROCKS_COMMANDLET to the RocksCommandlet executable.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../../../.." && pwd)"
cd "$repo"
tool="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe}"
src=Engine/SourceArt/Materials/Widgets
dst=/Engine/Materials/Widgets
# Engine assets need no project of their own; any project gives the commandlet its settings.
run() { MSYS_NO_PATHCONV=1 "$tool" "$@" --project=Programs/Sandbox/TestContent; }

rm -rf Engine/Content/Materials/Widgets
run asset-import $dst/T_WidgetDefault $src/T_WidgetDefault.png --asset-id=7ba7dc79-8f64-45c1-ac27-682afdfe55ad --compressionSettings=BC7 --srgb=false
run asset-import $dst/M_WidgetOpaque $src/M_WidgetOpaque.rmaterial --asset-id=37eeaf7a-4f5a-484d-a3c5-49a0a1d85f16
run asset-import $dst/M_WidgetMasked $src/M_WidgetMasked.rmaterial --asset-id=69c0cd34-8855-452e-99ea-46e18c499316
run asset-import $dst/M_WidgetTranslucent $src/M_WidgetTranslucent.rmaterial --asset-id=b65158d2-5f94-44c6-9d67-0f92a4f3dc8b
run asset-new MaterialInstance $dst/MI_WidgetOpaqueTwoSided --asset-id=c4f146b6-7488-4fac-ba7c-6895357bcf84 parent=$dst/M_WidgetOpaque traitOverrides.twoSided=true
run asset-new MaterialInstance $dst/MI_WidgetMaskedTwoSided --asset-id=08636098-9b5b-4f3c-8c64-820adb0fbbce parent=$dst/M_WidgetMasked traitOverrides.twoSided=true
run asset-new MaterialInstance $dst/MI_WidgetTranslucentTwoSided --asset-id=c65fd368-156e-42f0-ab22-1b8d1e105ac6 parent=$dst/M_WidgetTranslucent traitOverrides.twoSided=true
