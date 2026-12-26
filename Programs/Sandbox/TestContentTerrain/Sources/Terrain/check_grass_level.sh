#!/usr/bin/env bash
# 산맥 장면에 풀과 돌을 놓은 레벨을 만들어 쿠킹하고, 놓은 화면과 놓지 않은 화면을 찍는다
# (Docs/Design/Terrain 6.8.7절 6).
#
# 사용: check_grass_level.sh <출력 폴더>
#
# 화면은 <출력 폴더>/grass*.png와 bare*.png, 실행 로그는 같은 이름의 .log다. 지면 화면의 두 그림이
# 거의 같으면(평균 차이가 min_difference보다 작으면) 풀이 나오지 않은 것이므로 실패다. 모양, 거리에
# 따라 사라지는 것, 그림자는 그림을 직접 본다.
#
# 먼저 해 둘 것과 환경 변수(ROCKS_SANDBOX_SOURCE, ROCKS_COMMANDLET, ROCKS_SANDBOX, ROCKS_RUN)는
# check_cooked_level.sh와 같다. 에디터(ROCKS_STRATA, 기본 Development)도 빌드해 둔다. grass map은
# 에디터의 terrain-grass 명령이 만든다.
set -euo pipefail
if [ $# -ne 1 ]; then
  sed -n '2,14p' "${BASH_SOURCE[0]}"
  exit 2
fi

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
mkdir -p "$1"
output="$(cd "$1" && pwd)"
cd "$here/../../../../.."
project=Programs/Sandbox/TestContentTerrain
level=/Game/Maps/TerrainMountainGrass
sandbox_source="${ROCKS_SANDBOX_SOURCE:-out/dotnet-windows-sandboxsource-debug/bin/SandboxSource.exe}"
commandlet="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-development/bin/RocksCommandlet.exe}"
sandbox="${ROCKS_SANDBOX:-out/dotnet-windows-sandbox-development/bin/Sandbox.exe}"
strata="${ROCKS_STRATA:-out/dotnet-windows-rocksstrata-development/bin/RocksStrata.exe}"
# check_cooked_level.sh와 같은 프레임 수다. 풀은 프레임마다 하나씩 놓이므로 그동안 다 놓인다.
settle_frames=240
deadline_frames=20000
# 지면 화면의 채널 차이(0-255) 평균이 이보다 작으면 풀이 나오지 않은 것이다.
min_difference=2
export MSYS_NO_PATHCONV=1

"$sandbox_source" --showcase terrain-mountain "--editor-source=$project" "--save-level=$level" \
  --save-level-terrain-material=/Game/Terrain/M_TerrainMountainGrass
# shellcheck disable=SC2086
${ROCKS_RUN:-} "$strata" "$project" --run=terrain-grass "--level=$level"
"$commandlet" asset-cook "--project=$project" --profile=Windows
"$commandlet" asset-cook "$level" "--project=$project" --profile=Windows

# view <파일 이름> <화면 태그> <설정>...
view() {
  local name="$1" tag="$2"
  shift 2
  # shellcheck disable=SC2086
  ${ROCKS_RUN:-} "$sandbox" --engine --window --window-size 1920x1080 --ignore-input \
    --fixed-frame-delta "--level=$level" "--view-tag=$tag" \
    "--set=asset.cooked_root=$project/Saved/Cooked/Windows" "$@" \
    --capture "$(cygpath -m "$output")/$name.png" \
    --capture-after-terrain-ready "$settle_frames" --frames "$deadline_frames" \
    > "$output/$name.log" 2>&1 || {
    echo "$name: Sandbox failed, the end of $output/$name.log:" >&2
    tail -n 20 "$output/$name.log" >&2
    exit 1
  }
}

for tag in Ground Middle Overview; do
  suffix="_$tag"
  if [ "$tag" = Overview ]; then
    suffix=""
  fi

  view "grass$suffix" "$tag"
  view "bare$suffix" "$tag" --set=terrain.grass.enable=false
done

compare() {
  python "$(cygpath -m "$here")/compare_views.py" "$@" \
    "$(cygpath -m "$output")/bare.png" "$(cygpath -m "$output")/grass.png"
}

compare
if ! compare --views=Ground "--at-least=$min_difference" > /dev/null; then
  echo "the ground pictures could not be compared or are almost the same: no grass was drawn" >&2
  exit 1
fi
