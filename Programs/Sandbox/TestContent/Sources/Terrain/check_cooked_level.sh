#!/usr/bin/env bash
# 산맥 장면을 레벨로 저장하고 쿠킹해, 에디터 데이터가 없는 Sandbox로 연 화면을 소스 쇼케이스의
# 화면과 견준다(Docs/Design/Terrain 9.7.7절).
#
# 사용: check_cooked_level.sh <소스 화면 PNG> <출력 폴더> [<최대 평균 차이> <최대 먼 화소 비율>]
#   <소스 화면 PNG>: SandboxSource --engine --window --window-size 1920x1080
#     --showcase terrain-mountain --editor-source=Programs/Sandbox/TestContent --capture <PNG>
#     --frames 20000 --ignore-input --fixed-frame-delta 가 남긴 것이다. 그때와 지금의 장면 코드가
#     같아야 한다.
#
# 먼저 빌드해 둘 것: SandboxSource(Debug), Commandlet, ShaderCompileWorker, Sandbox(Development).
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
project=Programs/Sandbox/TestContent
level=/Game/Maps/TerrainMountain
sandbox_source="${ROCKS_SANDBOX_SOURCE:-out/dotnet-windows-sandboxsource-debug/bin/SandboxSource.exe}"
commandlet="${ROCKS_COMMANDLET:-out/dotnet-windows-commandlet-development/bin/RocksCommandlet.exe}"
sandbox="${ROCKS_SANDBOX:-out/dotnet-windows-sandbox-development/bin/Sandbox.exe}"
# 텍스처와 셰이더가 모두 올라오고 시간 누적 AA가 자리를 잡는 프레임이다.
capture_frame=1200
export MSYS_NO_PATHCONV=1

"$sandbox_source" --showcase terrain-mountain "--editor-source=$project" "--save-level=$level"
"$commandlet" asset-cook "$level" "--project=$project" --profile=Windows

view() {
  # shellcheck disable=SC2086
  ${ROCKS_RUN:-} "$sandbox" --engine --window --window-size 1920x1080 --ignore-input \
    --fixed-frame-delta "--level=$level" "--view-tag=$1" \
    "--set=asset.cooked_root=$project/Saved/Cooked/Windows" \
    --capture "$(cygpath -m "$output")/cooked$2.png" --capture-frame "$capture_frame" \
    --frames "$((capture_frame + 1))"
}

view Overview ""
view Middle _Middle
view Ground _Ground
python "$(cygpath -m "$here")/compare_views.py" "$(cygpath -m "$source_picture")" \
  "$(cygpath -m "$output")/cooked.png" "$@"
