#!/bin/sh
# Packs the prebuilt CEF (Chromium Embedded Framework) runtime files for macOS arm64 and builds the Chromium child process program
# (RocksWebHelper.cpp). The Windows version is Build.ps1 in the same folder, which explains the sources and the archive layout.
# The framework and its executable are renamed to Chromium because manifest paths have no spaces (Private/Mac/ChromiumPlatform.mm of the
# WebBrowserChromium module and the helper use this name). The binaries keep the ad hoc signature of the distribution.
#
# Usage: sh Engine/Source/ThirdParty/Cef/Build/Build.sh [work directory] [archive output directory]
# Requires: Xcode command line tools.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
. "$here/../../../../../Build/ThirdPartyTools/tool-build.sh"
library=$(dirname "$here")
work=${1:-${TMPDIR:-/tmp}/rocks-tool-build/Cef}
output=${2:-$work/archives}

rocks_initialize_source_tree "$library" "$work"
source="$work/source"
# The only committed header that exists only in the Windows distribution.
cp "$source/windows/include/internal/cef_types_win.h" "$source/include/internal/"
rocks_assert_committed_files "$library" "$source"

stage="$work/stage"
rm -rf "$stage"
cef="$stage/redist/Cef"
framework="$cef/Chromium.framework"
original="$source/Release/Chromium Embedded Framework.framework"
mkdir -p "$framework/Libraries" "$framework/Resources"
cp "$original/Chromium Embedded Framework" "$framework/Chromium"
for name in libvk_swiftshader.dylib libvulkan.dylib vk_swiftshader_icd.json; do
    cp "$original/Libraries/$name" "$framework/Libraries/"
done

for path in "$original/Resources"/*; do
    case "$path" in
        *_FEMININE.lproj | *_MASCULINE.lproj | *_NEUTER.lproj) ;;
        *) cp -R "$path" "$framework/Resources/" ;;
    esac
done

plutil -replace CFBundleExecutable -string Chromium "$framework/Resources/Info.plist"
plutil -replace CFBundleName -string Chromium "$framework/Resources/Info.plist"
cp "$source/CREDITS.html" "$cef/"
cp "$source/LICENSE.txt" "$stage/"

# The child processes have no Dock icon.
build="$work/build"
mkdir -p "$build"
cat >"$build/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleExecutable</key>
    <string>RocksWebHelper</string>
    <key>CFBundleIdentifier</key>
    <string>com.rocks.webhelper</string>
    <key>CFBundleName</key>
    <string>RocksWebHelper</string>
    <key>LSBackgroundOnly</key>
    <true/>
    <key>LSUIElement</key>
    <true/>
</dict>
</plist>
PLIST
define=$(rocks_manifest "$library" consumerDefines.0)
clang++ -std=c++20 -O2 -DNDEBUG "-D$define" -fno-exceptions -fno-rtti -Wall -Wextra -Werror -arch arm64 -mmacosx-version-min=13.0 \
    -isystem "$source" "$here/RocksWebHelper.cpp" -o "$cef/RocksWebHelper" -Wl,-dead_strip \
    -Wl,-sectcreate,__TEXT,__info_plist,"$build/Info.plist"
strip -x "$cef/RocksWebHelper"
codesign --force --sign - "$cef/RocksWebHelper"

set -- "LICENSE.txt=notice"
for file in $(cd "$stage" && find redist -type f); do
    set -- "$@" "$file=redist"
done

rocks_tool_archive "$library" "$stage" "$output" "$@"
