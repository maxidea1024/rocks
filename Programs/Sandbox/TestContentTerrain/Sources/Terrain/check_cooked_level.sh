#!/usr/bin/env bash
# 산맥 장면을 레벨로 저장하고 쿠킹해, 에디터 데이터가 없는 Sandbox로 연 화면을 소스 쇼케이스의
# 화면과 견준다(Docs/Design/Terrain 9.7.7절).
#
# 사용: check_cooked_level.sh <소스 화면 PNG> <출력 폴더> [<최대 평균 차이> <최대 먼 화소 비율>]
#   <소스 화면 PNG>: SandboxSource --engine --window --window-size 1920x1080
#     --showcase terrain-mountain --editor-source=Programs/Sandbox/TestContentTerrain --capture <PNG>
#     --frames 20000 --ignore-input --fixed-frame-delta 가 남긴 것이다. 그때와 지금의 장면 코드가
#     같아야 한다.
#
# 먼저 해 둘 것: import_terrain.sh로 만든 /Game/Terrain, 그리고 SandboxSource(Debug), Commandlet,
# ShaderCompileWorker, Sandbox(Development) 빌드. 쿠킹은 TestContentTerrain의 Windows 쿠킹
# (Saved/Cooked/Windows)에 한다. 그 쿠킹에 이 레벨이 더해지고, 쿠킹이 없으면 전체를 먼저 쿠킹한다.
# 다른 곳에 있으면 ROCKS_SANDBOX_SOURCE, ROCKS_COMMANDLET, ROCKS_SANDBOX로 준다. ROCKS_RUN은 창을
# 띄우는 명령 앞에 붙일 명령이다(예: 다른 데스크톱에서 띄우는 도구).
set -euo pipefail
if [ $# -ne 2 ] && [ $# -ne 4 ]; then
  sed -n '2,15p' "${BASH_SOURCE[0]}"
  exit 2
fi

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source_picture="$(realpath "$1")"
mkdir -p "$2"
output="$(cd "$2" && pwd)"
shift 2
cd "$here/../../../../.."
project=Programs/Sandbox/TestContentTerrain
level=/Game/Maps/TerrainMountain
sandbox_source="${ROCKS_SANDBOX_SOURCE:-out/dotnet-windows-sandboxsource-debug/bin/SandboxSource.exe}"
commandlet="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-development/bin/RocksCommandlet.exe}"
sandbox="${ROCKS_SANDBOX:-out/dotnet-windows-sandbox-development/bin/Sandbox.exe}"
# 지형이 다 그려진 뒤 시간 누적 AA와 텍스처 스트리밍이 자리를 잡을 때까지 두는 프레임 수다. 소스
# 쇼케이스가 화면마다 두는 수와 같다(TerrainMountainShowcase.cpp MountainSettleFrames).
settle_frames=240
# 그때까지 다 그려지지 않으면 실패로 보는 프레임 수다.
deadline_frames=20000
export MSYS_NO_PATHCONV=1

"$sandbox_source" --showcase terrain-mountain "--editor-source=$project" "--save-level=$level"
# 경로를 준 쿠킹은 이미 있는 쿠킹에만 레벨을 더한다. 쿠킹이 없으면 경로를 빼고 전체를 쿠킹하므로
# 먼저 전체를 쿠킹한다(이미 최신이면 바뀐 것이 없어 곧 끝난다).
"$commandlet" asset-cook "--project=$project" --profile=Windows
"$commandlet" asset-cook "$level" "--project=$project" --profile=Windows

view() {
  # shellcheck disable=SC2086
  ${ROCKS_RUN:-} "$sandbox" --engine --window --window-size 1920x1080 --ignore-input \
    --fixed-frame-delta "--level=$level" "--view-tag=$1" \
    "--set=asset.cooked_root=$project/Saved/Cooked/Windows" \
    --capture "$(cygpath -m "$output")/cooked$2.png" \
    --capture-after-terrain-ready "$settle_frames" --frames "$deadline_frames"
}

view Overview ""
view Middle _Middle
view Ground _Ground
python "$(cygpath -m "$here")/compare_views.py" "$(cygpath -m "$source_picture")" \
  "$(cygpath -m "$output")/cooked.png" "$@"
