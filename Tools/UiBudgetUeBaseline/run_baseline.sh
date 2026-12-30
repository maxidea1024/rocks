#!/bin/sh
# Drives the UE 5.8 editor UI baseline run (Rocks UiToolkit 50.2 "UE 기준값").
# Usage: run_baseline.sh <work dir (mixed Windows path, outside the repository)>
# 작업 폴더에 Template(UE 프로젝트)과 이 폴더의 스크립트를 복사한 뒤 잰다. UE가 만드는 Saved·
# Intermediate·DerivedDataCache와 결과(utrace·ue_load.txt)는 작업 폴더에만 생긴다.
PROJECT="$1"
TOOLS="$(cd "$(dirname "$0")" && pwd)"
[ -n "$PROJECT" ] || { echo "usage: run_baseline.sh <work dir>"; exit 2; }
# 저장소 안이면 UE의 Saved·Intermediate·DerivedDataCache와 utrace(수백 MB)가 작업 트리에 생긴다.
# 폴더를 만들기 전에 가장 가까운 있는 조상 폴더로 확인한다(거절할 때 빈 폴더를 남기지 않는다).
EXISTING="$PROJECT"
while [ ! -d "$EXISTING" ]; do EXISTING="$(dirname "$EXISTING")"; done
if git -C "$EXISTING" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    echo "work dir is inside a git work tree: $PROJECT"
    exit 2
fi

mkdir -p "$PROJECT/Config" || exit 1
cp "$TOOLS/Template/UeBaseline.uproject" "$PROJECT/" && cp "$TOOLS"/Template/Config/*.ini "$PROJECT/Config/" &&
    cp "$TOOLS/budget_setup.py" "$TOOLS/resize_and_gate.ps1" "$TOOLS/watch_load.ps1" "$PROJECT/" ||
    { echo "copy to work dir failed"; exit 1; }
EDITOR="/c/Program Files/Epic Games/UE_5.8/Engine/Binaries/Win64/UnrealEditor.exe"
LOG="$PROJECT/Saved/Logs/UeBaseline.log"
STAMP=$(date +%s)
[ -f "$PROJECT/measure.gate" ] && mv "$PROJECT/measure.gate" "$PROJECT/measure.gate.$STAMP"
[ -f "$PROJECT/measure.done" ] && mv "$PROJECT/measure.done" "$PROJECT/measure.done.$STAMP"
[ -f "$PROJECT/ui_budget.utrace" ] && mv "$PROJECT/ui_budget.utrace" "$PROJECT/ui_budget.$STAMP.utrace"
editor_running() {
    tasklist //FI "IMAGENAME eq UnrealEditor.exe" 2>/dev/null | grep -q UnrealEditor.exe
}
"$EDITOR" "$PROJECT/UeBaseline.uproject" -ExecutePythonScript="$PROJECT/budget_setup.py" \
    -trace=cpu,gpu,frame,region -statnamedevents -d3d11 -tracefile="$PROJECT/ui_budget.utrace" -NoSplash &
sleep 30
# RHI는 Rocks 판정 기계와 같은 D3D11로 고정한다(UE 5.8 Windows 에디터 기본은 D3D12 — 50.2절).
# RHI 모듈 줄은 시작 몇 초 안에 찍히므로 setup을 기다리는 동안 바로 확인한다.
# setup 완료 줄을 기다린다(최대 90분). 로그는 실행마다 새로 쓰인다.
for i in $(seq 1 5400); do
    if grep -q "Loading RHI module" "$LOG" 2>/dev/null && ! grep -q "Loading RHI module D3D11RHI" "$LOG"; then
        echo "editor is not on D3D11; see $LOG"
        exit 1
    fi

    if grep -q "UiBudget setup done" "$LOG" 2>/dev/null; then break; fi
    if ! editor_running; then echo "editor exited before setup"; exit 1; fi
    sleep 1
done
grep -q "UiBudget setup done" "$LOG" || { echo "setup timeout"; exit 1; }
echo "setup done"
grep -q "Loading RHI module D3D11RHI" "$LOG" || { echo "editor is not on D3D11; see $LOG"; exit 1; }
sleep 20
[ -f "$PROJECT/ue_load.txt" ] && mv "$PROJECT/ue_load.txt" "$PROJECT/ue_load.$STAMP.txt"
powershell -NoProfile -ExecutionPolicy Bypass -File "$PROJECT/resize_and_gate.ps1" -ProjectDir "$PROJECT" || { echo "resize failed"; exit 1; }
# 측정 동안 다른 프로세스 부하를 기록한다(50.6절 UB3c — measure.done까지).
powershell -NoProfile -ExecutionPolicy Bypass -File "$PROJECT/watch_load.ps1" -ProjectDir "$PROJECT" &
LOAD_PID=$!
ABORTED=0
for i in $(seq 1 1200); do
    if [ -f "$PROJECT/measure.done" ]; then break; fi
    if ! editor_running; then echo "editor exited before done"; ABORTED=1; break; fi
    sleep 1
done
for i in $(seq 1 300); do
    if ! editor_running; then break; fi
    sleep 1
done
wait $LOAD_PID; cat "$PROJECT/ue_load.txt"
# 끝 표시 전에 에디터가 끝난 실행은 기준값이 아니다(watch_load.ps1도 ABORTED로 적는다).
[ "$ABORTED" -eq 0 ] || exit 1
echo "editor running after done: $(editor_running && echo yes || echo no)"
ls -la "$PROJECT/ui_budget.utrace" "$PROJECT/measure.done"
