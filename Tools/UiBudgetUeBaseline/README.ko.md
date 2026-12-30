# UI 예산 UE 기준값 도구

UE 5.8 에디터에서 UI 비교 기준값을 잰다([UiToolkit 50장](../../Docs/Design/UiToolkit/50-Ut3Completion/README.ko.md) 50.2절 "UE 기준값", 50.6절 UB3c·UB3d).

- 필요: 설치본 `C:/Program Files/Epic Games/UE_5.8`, Git Bash, Python.
- 작업 폴더는 저장소 밖에 둔다(`run_baseline.sh`가 저장소 안 경로를 거절한다). UE가 만드는 파일과 결과는 작업 폴더에만 생긴다.
- `.ps1`은 UTF-8 BOM으로 둔다. `powershell`(5.1)은 BOM 없는 파일을 시스템 코드 페이지로 읽어 한국어가 깨진다.

## 순서

1. 모든 세션의 빌드·시험을 멈추고 부하가 낮은지 본다.
2. 대조 창(UE 없이 같은 식 — UnrealEditor가 떠 있으면 거절한다): `powershell -File watch_load.ps1 -ProjectDir <작업 폴더> -ControlSeconds 30` → `ue_load_control.txt`.
3. 측정: `sh run_baseline.sh <작업 폴더>` → `ui_budget.utrace`, `ue_load.txt`. RHI는 D3D11로 고정하고 로그로 확인한다.
   - `ue_load.txt`가 REJECT나 ABORTED(끝 표시 전에 에디터가 끝남)면 그 기준값을 버리고 다시 잰다.
4. 내보내기: `powershell -File export_insights.ps1 -WorkDir <작업 폴더>` → `ue_events.csv`.
5. 집계: `python -I analyze_frames.py <작업 폴더>/ue_events.csv` → 구간별 p50·p95·최대.

## 파일

| 파일 | 하는 일 |
|---|---|
| `Template/` | 빈 UE 프로젝트(Python 플러그인, `Template_Default` 맵, vsync·배경 절전 끔) |
| `run_baseline.sh` | 작업 폴더에 Template과 스크립트를 복사하고 에디터를 띄워 잰다 |
| `budget_setup.py` | 에디터 안: 액터 1만·Details 하나·로그 줄 1만, gate 뒤 데움 120·측정 600프레임을 `UiBudget` 영역으로 |
| `resize_and_gate.ps1` | 주 창 client를 1920×1080으로 맞춘 뒤 gate 파일을 쓴다 |
| `watch_load.ps1` | 다른 프로세스 부하(인터럽트·DPC를 뺀 식) 평균과 250 ms 구간 최대, raw·인터럽트·DPC 몫 |
| `export_insights.ps1` | UnrealInsights로 `UiBudget` 영역 이벤트 CSV 내보내기 |
| `analyze_frames.py` | Slate 구간을 자기 스레드 프레임마다 합해 백분위를 낸다 |
