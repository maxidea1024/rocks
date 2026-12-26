#!/usr/bin/env bash
# 지형 장면을 Polyte를 켠 레벨로 저장하고 쿠킹한 다음, 같은 레벨을 Polyte 메시와 heightmap으로 한
# 번씩 그려 화면을 견준다(Docs/Design/Terrain 16.11절).
#
# 사용: check_polyte_level.sh <출력 폴더> [<장면>...]
#   장면은 mountain(산맥), weights(산맥의 칠 weight만), holes(구멍)이고, 주지 않으면 셋 모두다.
#
# 화면은 <출력 폴더>/<장면>/polyte*.png와 heightmap*.png, 실행 로그는 같은 이름의 .log다. 앞 실행에
# heightmap으로 그린 component가 있거나 뒤 실행에 Polyte로 그린 component가 있으면 실패다. 모든
# 장면을 견준 뒤 하나라도 한도를 넘었으면 1로 끝난다.
#
# 먼저 해 둘 것과 환경 변수(ROCKS_SANDBOX_SOURCE, ROCKS_COMMANDLET, ROCKS_SANDBOX, ROCKS_RUN)는
# check_cooked_level.sh와 같다. ROCKS_RUN의 명령은 Sandbox의 출력을 자기 출력으로 내보내야 한다(로그를
# 읽는다). weights는 import_terrain.sh의 M_TerrainWeights를, holes는 /Game/Materials/M_TerrainHoles를
# 쓴다(가져오는 명령은 Docs/Design/Terrain 12장의 "구멍 장면").
set -euo pipefail
if [ $# -lt 1 ]; then
  sed -n '2,17p' "${BASH_SOURCE[0]}"
  exit 2
fi

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
mkdir -p "$1"
output="$(cd "$1" && pwd)"
shift
if [ $# -eq 0 ]; then
  set -- mountain weights holes
fi

cd "$here/../../../../.."
project=Programs/Sandbox/TestContentTerrain
sandbox_source="${ROCKS_SANDBOX_SOURCE:-out/dotnet-windows-sandboxsource-debug/bin/SandboxSource.exe}"
commandlet="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-development/bin/RocksCommandlet.exe}"
sandbox="${ROCKS_SANDBOX:-out/dotnet-windows-sandbox-development/bin/Sandbox.exe}"
# check_cooked_level.sh와 같은 프레임 수다.
settle_frames=240
deadline_frames=20000
export MSYS_NO_PATHCONV=1

# 장면마다 쇼케이스, 레벨, 저장할 때 더할 인자, 견줄 화면, 한도(최대 평균 차이와 최대 먼 화소 비율)다.
# 한도는 처음 본 결과(Docs/Design/Terrain 16.11절)의 두 배쯤이다.
select_scene() {
  save_options=()
  views="Overview Middle Ground"
  case "$1" in
    mountain)
      showcase=terrain-mountain
      level=/Game/Maps/TerrainMountainPolyte
      limits=(2.5 0.3)
      ;;
    weights)
      showcase=terrain-mountain
      level=/Game/Maps/TerrainWeightsPolyte
      limits=(1 0.05)
      save_options=(--save-level-terrain-material=/Game/Terrain/M_TerrainWeights)
      ;;
    holes)
      showcase=terrain-holes
      level=/Game/Maps/TerrainHolesPolyte
      limits=(1.7 1.2)
      views=Overview
      ;;
    *)
      echo "unknown scene: $1" >&2
      exit 2
      ;;
  esac
}

# view <파일 이름> <화면 태그> <설정>...: Polyte는 Deferred에서만 그리므로 두 실행 모두 Deferred다.
view() {
  local name="$1" tag="$2"
  shift 2
  # shellcheck disable=SC2086
  ${ROCKS_RUN:-} "$sandbox" --engine --window --window-size 1920x1080 --ignore-input \
    --fixed-frame-delta "--level=$level" "--view-tag=$tag" \
    "--set=asset.cooked_root=$project/Saved/Cooked/Windows" --set=render.path=1 "$@" \
    --capture "$(cygpath -m "$pictures")/$name.png" \
    --capture-after-terrain-ready "$settle_frames" --frames "$deadline_frames" \
    > "$pictures/$name.log" 2>&1 || {
    echo "$name: Sandbox failed, the end of $pictures/$name.log:" >&2
    tail -n 20 "$pictures/$name.log" >&2
    exit 1
  }
}

# expect <파일 이름> <정규식>: 그 실행이 지형을 어느 길로 그렸는지 본다.
expect() {
  if ! grep -Eq "Terrain components in the capture: $2, waiting 0" "$pictures/$1.log"; then
    echo "$1: the terrain was not drawn the way this run asks for:" >&2
    grep "Terrain components in the capture" "$pictures/$1.log" >&2 || echo "  (no count was logged)" >&2
    exit 1
  fi
}

for scene in "$@"; do
  select_scene "$scene"
  "$sandbox_source" --showcase "$showcase" "--editor-source=$project" "--save-level=$level" \
    --save-level-polyte "${save_options[@]}"
done

"$commandlet" asset-cook "--project=$project" --profile=Windows
passed=1
for scene in "$@"; do
  select_scene "$scene"
  pictures="$output/$scene"
  mkdir -p "$pictures"
  "$commandlet" asset-cook "$level" "--project=$project" --profile=Windows
  for tag in $views; do
    suffix="_$tag"
    if [ "$tag" = Overview ]; then
      suffix=""
    fi

    view "polyte$suffix" "$tag" --set=terrain.render_polyte=1
    expect "polyte$suffix" 'heightmap 0, Polyte [1-9][0-9]*'
    view "heightmap$suffix" "$tag" --set=terrain.render_polyte=0 --set=terrain.forced_lod=0
    expect "heightmap$suffix" 'heightmap [1-9][0-9]*, Polyte 0'
  done

  echo "== $scene"
  python "$(cygpath -m "$here")/compare_views.py" "--views=${views// /,}" \
    "$(cygpath -m "$pictures")/heightmap.png" "$(cygpath -m "$pictures")/polyte.png" \
    "${limits[@]}" || passed=0
done

[ "$passed" = 1 ]
