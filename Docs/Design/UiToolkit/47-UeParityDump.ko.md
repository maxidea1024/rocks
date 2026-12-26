## 47. UE 실행 기준값 덤프(UP — UD6, UT1 판정)

- 상태: 개정 23(2026-12-17 — 47.6절에 꼭짓점 픽셀 맞춤 차이(52장) 추가, 차이 표 표식 줄 — UP4a 검사가 한국어 머리글 문자열 대신 표식으로 차이 표를 찾음). 개정 22(2026-12-15 — UP4c: UT1 판정을 9.1절에 기록(UV1·UV2·UV4 통과, UV3·UV6 CPU 빈자리는 48장 UC1–UC3), 20.12절 남은 항목과 10장 UR9 정리, UP4a 리뷰 반영(항목을 줄 넘어 읽음, 47.6절 안 표 하나, 규칙 id 분리)). 개정 21(2026-12-15 — UP4 설계: UP4a 차이 표 대조 검사(헤더 항목과 47.6절 표가 같은 짝을 가짐), UP4b RenderTransform 무효화 결정(그 요소만 다시 배치 — 의도한 차이)과 시험, UP4c 20.12절·UR9 정리와 UT1 판정 기록. UP3b 리뷰 반영: 창 초점은 scope 없는 라우팅만(20.7절)). 개정 20(2026-12-15 — UP3b 구현: Rocks 창 초점·창 단계 navigation(20.7절)과 비활성 보유자의 초점 쥠(20.5절), 장면 열(창 초점 Tab·Shift+Tab·방향키, 요소 초점 뒤 빈 곳 누름, 비활성 직접 초점, 창이 바꾸는 navigation, 비활성 보유자 Tab·조상 키, 사용자 2명, 비활성·접힌 마디 건너뜀, Alt+Tab), 의도한 차이 넷(창 초점의 Shift+Tab, 빈 곳 누름이 요소 초점을 쥠, 비활성 직접 초점 거절, 초점 받지 않는 Custom 대상), 메뉴를 닫은 빈 곳 누름 뒤 창 초점. UP3a 리뷰 반영: Custom·Explicit·Escape의 Next·초점 받지 않는 대상 장면, 보조 키가 눌린 동안 다른 사용자 키 거부, 덤프 사용자 0의 에디터 navigation 설정, Ctrl+Tab 가로채는 명령 출처 정정). 개정 19(2026-12-15 — UP3a 구현: 장면 10개(Tab 순서·부모와 자식·bubble 변환·엇갈린 방향 탐색·규칙 6종), Ctrl+Tab 장면은 에디터 전역 명령이 가로채 뺌, 주 사용자(0)는 UE가 시작 때 만듦, 의도한 차이 둘(초점 받는 부모로 가는 Shift+Tab, Tab의 CustomBoundary)). 개정 18(2026-12-15 — UP3 설계: 초점·탐색 장면 정의(47.3.5절 — Probe `navigation`·`keyNavigation`, 보조 키는 키 단계, `Navigation` 기록 줄의 결과는 규칙 이름, `focus` 단계는 입력 뒤), Rocks 창 초점과 창 단계 navigation(20.7절), 비활성이 된 초점 보유자는 초점을 쥠(20.5절), UP3를 UP3a·UP3b로 나눔). 개정 17(2026-12-15 — UP2c 리뷰 반영: Rocks 시험이 `Menu` anchor 누름 장면을 거부). 개정 16(2026-12-15 — UP2c 구현: 메뉴 장면 넷, 초점을 넣어 여는 `openMenu`는 그 사용자의 입력 단계 뒤에만(UE는 없는 사용자에 초점을 넣지 않음), 의도한 차이 MenuOpenUnfocused와 메뉴 안 누름의 초점 원인, anchor 내용 누름 금지). 개정 15(2026-12-15 — UP2c 설계: `Menu` 마디(UE `SMenuAnchor` 같은 창 메뉴 ↔ Rocks `MenuAnchor`), `openMenu` 단계, 상태 줄 `menu`, 메뉴 내용은 배치 줄 없음, Rocks 바깥 누름은 아래 요소로 보낸 뒤 닫기(20.15절)). 개정 14(2026-12-15 — UP2b 리뷰 반영: 합성 이동은 그리기 판이 바뀐 때도 보내고, 창이 커서를 잃으면 기억을 지운다(20.14절), 풀린 뒤 두 번 나감·빠진 들어옴의 UE 원인 인용(20.12절), 비활성 보유자 초점 결과(20.5절)와 UP3 확인 항목). 개정 13(2026-12-15 — UP2b 구현: 장면 6개, 접힌 마디 검사는 마지막 `setVisibility` 값으로, 의도한 차이 둘(바뀌지 않은 프레임 FrameUnchanged, 비활성이 된 초점·capture 요소 DisableHolder), 풀린 뒤 captor 두 번째 나감은 FrameDuringCapture·DisableHolder에도). 개정 12(2026-12-15 — UP2b 설계: Rocks 합성 이동 규칙은 20.14절(hit grid가 바뀐 때만 보냄 — UE의 매 프레임 합성과 다른 점은 의도한 차이), `setVisibility`·`setEnabled`·`frame` 단계 키, 누름 hover 차이는 남김). 개정 11(2026-12-15 — UP2a 리뷰 반영: Probe `releases`(뗌 응답에서 capture 풀기), capture를 잡는 순간 captor 자손 나감을 UE에 맞춤, 풀린 뒤 captor 두 번째 나감·초점 불가 요소 초점의 의도한 차이와 장면(CaptureChild·CaptureReleaseOver·CaptureKeepOnUp·FocusNonFocusable), 활성 규칙의 포인터 자름·키 건너뜀 구분, UP2b에 `setEnabled` 단계와 누름 hover 재검토). 개정 10(2026-12-15 — UP2 설계: 모든 마디 `enabled`, 전처리기 단계의 기록(예약 마디 이름 `preprocessor`, `Preprocessor` 사건 이름은 뺌), `setVisibility`·`frame` 단계와 UE 합성 커서 이동(47.3.3절), UP2를 UP2a–c로 나눔). 개정 9(2026-12-15 — UP1c 리뷰 반영: Fit 사용자 배율에는 방향 제한을 쓰지 않음, 배율 무시를 None·Fill과 원하는 크기가 0인 축에도 적용, 생성기가 `userScale` 0 이하를 거부, 세로 Wrap 뒤집기 근거, 한 축 맞춤 되먹임 주의, Wrap 줄 정렬 위젯 후속, 장면 추가). 개정 8(2026-12-15 — UP1c: `FitBox::SetAlignment(StackAlignment, StackAlignment)`로 축별 Fill, `FitBox::SetIgnoreInheritedScale`, FitWidth·FitHeight 원하는 크기, `WrapStack::SetLineAlignment`(줄 정렬)와 Wrap 오른쪽→왼쪽을 UE대로 넣음, `ScaleBySafeZone`은 생성기가 거부(화면 없는 실행의 안전 영역 배율은 1), 기능 없음 장면 규칙). 개정 7(2026-12-15 — UP1b: Canvas `zOrder`는 수(UE `TOptional<float>`), Grid 채움 비중은 칸 번호 0–7의 비중 배열, Grid slot 정수 범위, Grid 칸 수에 접힌 자식 포함·모자란 공간의 음수 비중 칸을 Rocks에 맞춤, Canvas 음수 크기는 의도한 차이. 리뷰 반영: Canvas zOrder·Grid layer 순서를 누름 단계로 확인, Grid 끝 경계 번호 비중을 UE에 맞춤, 점 축 음수 크기·음수 Grid 칸 안 정렬을 차이 표에 고정, Canvas anchor 음수 허용). 개정 6(2026-12-15 — UP1a 구현과 리뷰 반영: 덤프 창 DPI를 1로 고정하고 앱 배율 × dpi로 만듦, 부모 없는 Inherit는 LTR(culture 따르기 설정 기본 거짓), 흐름 방향 계산값 cache, 줄 없는 마디 = 접힌 마디 검사, Overlay `zOrder` -1 금지, 차이 표 `*` 항목, UE 가운데 정렬 공식을 Rocks에 맞춤, UE 창 초점은 처리 여부와 관계없음). 개정 5(2026-12-15 — UP1 시작: 속성 대응 표(47.3.1절), 기하는 배치 걸음으로 읽고 접힌 마디는 줄이 없음, DPI 장면의 좌표, UP1을 UP1a–c로 나눔). 개정 4(2026-12-15 — UP0 구현 리뷰 반영: 커서 포인터 번호, 창 크기를 DPI로 고정, 사용자별 상태 줄, UE 창 초점을 `window`로 따로 표시, probe 키 기본 동작, 해시는 작업 폴더 복사본·실행 인자 포함, 끌기 들어옴 순서). 개정 3(2026-12-14 — UP0 구현 반영: 키 단계를 `keyDown`·`keyUp`으로 나눔, 단계 구분 정의, UE 창 초점 대응, 사용자를 미리 만들지 않음, 실제 파일 목록). 개정 2(2026-12-14 — 설계 리뷰 반영). 바뀐 점:
  - 포인터 입력은 `Process*` 경로로 보낸다.
  - 창 DPI를 고정한다.
  - UE 프로젝트를 `Extras/`로 옮긴다.
  - 생성·신선도 검사를 C#과 policy로 한다.
  - 장면 원본을 `.json5`로 둔다.
  - 해시는 BLAKE3로 하고 덤프 코드도 덮는다.
  - 생성 헤더 이름을 `*.generated.h`로 한다.
  - 단계에도 `id`를 둔다.
  - 기록 줄 어휘를 한 표로 정한다.
  - 개정 1(2026-12-14)은 초안이다.
- 관련: 8장 UV1·UV3·UV4, 11장 UD6, 10장 UR9, 20.12절(소스 근거 기준값), 44장(입력 전처리기), [Unreal 교환](../UnrealExchange/README.ko.md) 11.1절(`Extras/`의 UE 코드).

UT1 완료 판정에 쓸 UE 5.8 실행 기준값을 만든다. 흐름은 다음과 같다.

1. UE 5.8로 빌드한 독립 덤프 프로그램이 장면을 만든다.
2. 그 장면의 레이아웃·입력 라우팅·초점 결과를 JSON으로 쓴다.
3. C# 생성기가 그 결과를 Rocks 시험 헤더로 바꾼다.
4. Rocks 시험은 같은 장면을 Element로 만들어 결과를 비교한다.

덤프 프로그램은 UE API를 부르는 Rocks 자체 코드다. 저장소에는 UE 엔진 코드를 넣지 않는다. 기준값은 그 실행 결과다(UD6).

### 47.1 확인한 사실(2026-12-14 실행)

- 설치본 `C:\Program Files\Epic Games\UE_5.8`은 5.8.4, CL 58902052다. 로컬 클론 `C:\github\UnrealEngine`(5.8.4-release)과 같은 판이다.
- Editor 모듈 하나짜리 UE 프로젝트를 `Build.bat <Target> Win64 Development -Project=<uproject>`로 빌드했다(약 70초).
- `UnrealEditor-Cmd.exe <uproject> -ExecCmds="Automation RunTests Rocks.Parity;Quit" -unattended -nullrhi -nosplash -nosound -stdout`로 화면 없이 돌렸다. `FSlateApplication`이 초기화되어 있다.
- 레이아웃: `SVerticalBox` 높이 200에 Auto(높이 20)·Fill 1·Fill 2(최대 50)를 두면 20·60·50이 나왔다.
- 입력: `SWindow`를 `AddWindow`로 올리면 `-nullrhi`에서도 OS 창이 생긴다. `PaintWindow`가 hit grid를 채운다.
  - hit grid의 `GetBubblePath`로 얻은 경로를 `RoutePointerDownEvent`에 넘기면 preview(root→b)와 bubble(b→root) 순서가 기록된다.
  - `SetUserFocus` 뒤 `ProcessKeyDownEvent(Tab)`을 보내면 초점이 다음 Element로 옮겨진다.
- `RoutePointer*Event`는 tunnel·bubble만 한다. 실제 입력 경로 `ProcessMouseButtonDownEvent`(`SlateApplication.cpp` 5292행)는 다음을 차례로 거친 뒤 5414행에서 `RoutePointerDownEvent`를 부른다.
  - 전처리기(약 5320행)
  - 누른 버튼·drag-drop 처리
  - capture 중이면 captor 경로(5332–5370행)
  - 바깥 팝업 정리 `PopupSupport.SendNotifications`(약 5378행)

  up·move도 같은 구조다(`ProcessMouseButtonUpEvent` 6123행, `ProcessMouseMoveEvent` 6385행). 그래서 덤프는 `Process*`로 보낸다(47.3절).
- 창 그리기 전 prepass 배율은 앱 배율 × OS 창 DPI다(`SlateApplication.cpp` 1362행). 모니터 DPI가 기준값에 섞이지 않게, 창을 `SetManualManageDPIChanges(true)`로 만들고 `SetDPIScaleFactor`(`SWindow.h` 593–596행)로 고정한다.

### 47.2 도구 구성

| 경로 | 내용 |
|---|---|
| `Extras/UeUiParityDump/` | UE 프로젝트: `.uproject`, `Source/*.Target.cs`, UE 모듈. UE 코드를 두는 정해진 자리다(`ForeignEngineRoot`, Unreal 교환 11.1절 — Rocks 빌드·정책·서식 검사가 보지 않는다, 선례 `Extras/UnrealExport/RocksExport`). |
| `Extras/UeUiParityDump/Source/UeUiParityDump/` | 장면 JSON을 Slate 위젯으로 만드는 builder, 기록 위젯 `SParityProbe`, 자동화 시험 `Rocks.Parity.Layout`·`Rocks.Parity.Routing`·`Rocks.Parity.Focus` |
| `Extras/UeUiParityDump/Scenes/*.json5` | 장면 정의의 단일 원본(47.3절). 사람이 고치므로 JSON5다. |
| `Extras/UeUiParityDump/Baselines/*.json` | 덤프 결과 원본(도구가 쓴다). 머리에 판·CL·해시를 담는다(47.4절). |
| `Programs/Rocks.Tooling.Checks/UeUiParityTables.cs` | 생성기와 신선도 검사(47.5절). 선례 `CldrTables`·`MathTables`다. |
| `Programs/Rocks.ToolTests` 하위 명령 | `ue-ui-parity-dump`(덤프 실행, 47.4절 — `UeUiParityDump.cs`), `ue-ui-parity-tables [--write]`(생성) |
| `Engine/Source/Runtime/UiFramework/Tests/UeParity/` | Rocks 시험(47.5절) |

- UE 프로젝트는 저장소 안에서 빌드하지 않는다. 덤프 명령이 프로젝트를 작업 폴더(기본 `%LOCALAPPDATA%/Rocks/out/UeUiParityDump`)에 복사해 빌드·실행한다. `Binaries`·`Intermediate`·`Saved`가 저장소에 생기지 않는다.

### 47.3 장면 정의

장면 하나는 다음으로 이루어진다.

- 이름
- 창 크기
- 창 DPI 배율
- 앱 배율(`appScale`, 기본 1 — UE `SetApplicationScale`, Rocks 루트 배율에 곱함)
- 트리 하나
- 입력 단계 목록

마디와 단계는 모두 장면 안에서 유일한 `id`를 둔다. 기록과 차이 표는 번호가 아닌 `id`로 가리킨다. 단계를 끼워 넣어도 다른 항목이 밀리지 않는다.

마디 종류는 UE·Rocks 양쪽에 있는 것만 쓴다.

| 마디 | UE 5.8 | Rocks | 장면에서 쓰는 속성 |
|---|---|---|---|
| `Probe` | `SParityProbe`(`SCompoundWidget`) | 시험 Element `ParityProbe` | 원하는 크기, 보이기, 활성, focus 가능, 사건별 응답(처리·capture 잡기·풀기·초점 설정), navigation 규칙, 자식 하나 |
| `Box` | `SBox` | `SizeBox` | 폭·높이 지정, 최소·최대, 정렬, padding |
| `VStack`·`HStack` | `SVerticalBox`·`SHorizontalBox` | `VerticalStack`·`HorizontalStack` | slot 규칙 Auto·Fill·FillContent, 비중, 최소·최대, 정렬, padding, 흐름 방향 |
| `Canvas` | `SConstraintCanvas` | `AnchorCanvas` | anchor, offset, 정렬, 자동 크기, zOrder |
| `Grid` | `SGridPanel` | `Grid` | 행·열, span, layer, 행·열 채움 비중 |
| `Wrap`·`VWrap` | `SWrapBox`(가로·세로) | `WrapStack`(가로·세로) | 선호 크기, 안쪽 간격, 새 줄 강제, 채움 임계값, 빈 자리 채움 |
| `Fit` | `SScaleBox` | `FitBox` | stretch 방식·방향, 사용자 배율 |
| `Scale` | `SDPIScaler` | `ScaleLayer` | 배율 |
| `Overlay` | `SOverlay` | `Overlay` | slot 정렬, padding |
| `Menu` | `SMenuAnchor`(`Method(UseCurrentWindow)`, `Placement(MenuPlacement_BelowAnchor)`) | `MenuAnchor`(UP2c — 바탕·여백 없는 style, 초점 받지 않음, 자신은 hit되지 않음, 바깥 누름 닫기 켬, 아래 배치, 창 안 맞춤 켬) | 자식 정확히 둘: 첫째는 내용, 둘째는 메뉴 내용(메뉴가 열려야 트리에 붙는다) |

- 속성 이름·값의 대응(예: `EStretch` ↔ `FitMode`)은 47.3.1절에 둔다.
- 어느 쪽에 없는 속성은 장면에서 빼지 않는다. 차이 표(47.6절)에 "기능 없음"으로 올린다.

모든 장면은 창 하나로 돈다. 레이아웃 장면도 같다. 레이아웃·라우팅·초점이 같은 기하에서 나와야 하기 때문이다.

- UE 쪽:
  - 창 위치는 화면 (0, 0)이다. DPI는 고정한다(47.1절). native 창 DPI는 창 종류와 기계에 따라 다르다. `FWindowsWindow`는 모니터 DPI로 시작하고(`WindowsWindow.cpp` 72행), 기반 `FGenericWindow`는 늘 1이다(`GenericWindow.cpp` 195–203행). 이 덤프 실행에서는 `SetDPIScaleFactor(1.5)`가 루트 배율에 반영되지 않았다(덤프 루트 확인이 잡음). 그래서 덤프는 창 DPI를 `SetDPIScaleFactor(1)`로 고정한다. UE 배치는 앱 배율 × 창 DPI 곱만 쓰므로(`SWindow::GetLocalToWindowTransform` 828–831행, `SlatePrepass` 배율) `SetApplicationScale(앱 배율 × dpi)`로 같은 곱을 만든다. 고정한 뒤에도 native 창 DPI가 1이 아니면 실패한다. `SWindow::GetDPIScaleFactor()`를 따로 읽는 코드(팝업·툴팁 자리 등)는 이 방식에서 1을 보므로, 그런 장면(UP2 이후 라우팅)은 이 차이를 먼저 확인한다. 창 크기는 `AdjustInitialSizeAndPositionForDPIScale(false)`로 만들고 OS 픽셀 크기를 `장면 크기 × dpi`로 정한다. 만든 뒤 `GetClientSizeInScreen() / dpi`가 장면 크기와 다르면 실패한다. 덤프하는 기계의 모니터 DPI가 섞이지 않게 하기 위해서다(`SWindow.cpp` 335–366행).
  - 마우스 사건의 포인터 번호는 `FSlateApplication::CursorPointerIndex`다(실제 마우스 경로 `SlateApplication.cpp` 5280행). capture와 커서 상태가 그 번호에 걸린다.
  - 그리기는 prepass를 포함하는 경로로 한다. 순서: `ProcessWindowInvalidation` → `SlatePrepass(앱 배율 × 고정 DPI)` → `PaintWindow`. 이것이 `PrepassWindowAndChildren`·`PrivateDrawWindows`와 같은 순서다.
- Rocks 쪽: 같은 창 크기·배율로 프레임을 돈다(배치가 안정될 때까지 — 아래). 배율은 창 호스트와 같은 방법으로 준다: 루트 기하는 `Geometry::Root(장면 크기 ÷ 앱 배율, 배율 dpi × 앱 배율 변환)`, prepass 배율도 dpi × 앱 배율이다(`UiWindowSet.cpp` 758행, 19.2절). Rocks 창 좌표는 client 물리 픽셀이다.
- 처음 그린 뒤 기록을 비운다. `AddWindow`의 창 활성화(`WindowActivate` 초점 등) 같은 준비 사건은 기준값에 넣지 않는다.

입력 단계와 UE 호출은 다음과 같다. 포인터 좌표는 창 기준 장면 좌표(DPI 적용 전 논리 단위)다. 양쪽 모두 dpi를 곱해 물리 픽셀로 넘기고, UE에는 창 화면 위치를 더한다.

누름·뗌은 같은 사용자의 앞선 `move`가 옮긴 자리에서만 한다. 생성기가 이를 검사한다. 이유는 다음과 같다.

- OS는 누르기 전에 늘 이동 사건을 보낸다.
- 이동 없는 누름에서 hover를 갱신하는 시점이 둘이 다르다. UE는 다음 프레임의 합성 이동에서 갱신한다(`FSlateUser::SynthesizeCursorMoveIfNeeded`, `SlateUser.cpp` 736행). Rocks는 그 사건에서 바로 갱신한다.
- 이 차이는 실제 마우스에서는 생기지 않는다.

커서가 가만히 있는데 UI가 바뀌어 hover가 달라지는 경우(합성 이동의 본래 용도)는 UP2b에서 `setVisibility`·`frame` 단계로 따로 비교한다(47.3.3절).

| 단계 | UE 호출 | 기록 |
|---|---|---|
| `move(x, y, user)` | `ProcessMouseMoveEvent` | 받은 마디·사건(enter·leave·move)·순서 |
| `down(button, x, y, user)` | `ProcessMouseButtonDownEvent(창 native 창, 사건)` | 전처리기·preview·본 사건 순서, 처리한 마디, capture 소유자, 그 뒤 사용자별 초점 |
| `up(button, x, y, user)` | `ProcessMouseButtonUpEvent` | 위와 같음, capture 풀림 |
| `keyDown(key, user)`·`keyUp(key, user)` | `ProcessKeyDownEvent`·`ProcessKeyUpEvent`(`key`는 UE `FKey` 이름) | 전처리기·preview·본 사건 순서, navigation 변환 여부, 사용자별 초점과 원인 |
| `focus(id, user)` | `SetUserFocus(SetDirectly)` | 사용자별 초점, 받음·잃음 통지 순서 |
| `preprocessor(handles)` | `RegisterInputPreProcessor`(맨 뒤에 붙임) | 이후 단계에서 전처리기가 받은 사건과 처리 여부. Rocks는 `Application::AddInputPreprocessor`다. 장면에 하나만 둔다(두 번째는 생성기가 거부). `handles`는 Probe와 같은 사건 이름 목록이고 그 사건을 처리함(소비)으로 돌려준다. 기록 줄은 예약 마디 이름 `preprocessor`, 사건(아래 다섯 가지), 단계 구분 `Preview`, 결과다. UE `IInputProcessor`의 `HandleMouseMoveEvent`·`HandleMouseButtonDownEvent`·`HandleMouseButtonUpEvent`·`HandleKeyDownEvent`·`HandleKeyUpEvent`만 기록하고(Rocks는 `InputPreview`의 포인터 이동·누름·뗌과 키 누름·뗌), 다른 입력은 처리하지 않음으로 돌려주며 적지 않는다. 장면이 끝나면 양쪽 모두 뗀다 |
| `setVisibility(node, visibility)` | `SWidget::SetVisibility` | 이후 단계의 기록·기하(UP2b). Rocks는 `Element::SetVisibility`다. 커서를 옮기지 않으므로 hover는 다음 `frame` 단계까지 그대로다 |
| `openMenu(node, focus, user)` | `SMenuAnchor::SetIsOpen(true, focus, user)` | 이후 단계의 기록·초점과 상태 줄 `menu`(UP2c). Rocks는 `focus`면 `MenuAnchor::OpenFocused(user, FocusCause::Direct)`, 아니면 `Open()`이다. `node`는 `Menu` 마디다 |
| `setEnabled(node, enabled)` | `SWidget::SetEnabled` | 이후 단계의 기록·초점·capture(UP2b). Rocks는 `Element::SetEnabled`다. 초점·capture를 가진 요소나 그 조상이 비활성이 되는 경우를 본다 |
| `frame` | 합성 커서 이동(47.3.3절) | 그 이동으로 생긴 들어옴·나감·이동 기록(UP2b) |
| `setDpi(dpi)` | `SetApplicationScale(앱 배율 × dpi)`(위 헤드리스 DPI) 뒤 창 client 크기를 `창 크기 × dpi`로 바꿈(`Resize` — client 크기를 받는다) | 이후 기하·배치(실제 모니터를 옮길 때처럼 물리 크기가 함께 바뀐다). Rocks는 루트 배율만 바꾼다 |

- 단계마다 위의 그리기 순서를 한 번 돌아 hit grid를 갱신한다. 보이기·크기가 바뀐 단계도 prepass를 거친다.
- 사용자는 미리 만들지 않는다. UE는 시작 때 주 사용자(0)를 만들고(`SlateApplication.cpp` 946행), 다른 사용자는 입력 때 만든다(`GetOrCreateUser`는 protected). Rocks도 처음 입력에서 사용자 상태를 만든다.
- 장면이 끝나면 사용자마다 누른 버튼을 떼고 커서를 창 밖으로 옮긴다. 그다음 capture·초점을 지우고 창을 없앤다. 누른 버튼과 직전 커서 자리는 사용자별로 따로 둔다. 이 사건은 기록하지 않는다. 다음 장면에 hover가 남지 않게 하기 위해서다.
- 초점 원인은 UE `EFocusCause` 이름 그대로 기록한다(`Events.h` 24행). 생성기가 Rocks `FocusCause`로 바꾼다: Mouse → Pointer, Navigation → Navigation, SetDirectly → Direct. 다른 원인(Cleared·OtherWidgetLostFocus·WindowActivate)이 준비 뒤에 나오면 생성이 실패한다. 그때는 대응을 정하고 차이 표에 올린다.
- **UE 창 자체의 초점**(`<SWindow>`)은 덤프가 `window`로 따로 표시한다(없음은 `none`). Rocks에는 창 Element가 없어 그 자리가 "초점 없음"이다. 이 둘은 같은 동작이 아니다.
  - UE `SWindow`는 키보드 초점을 받는다(`SWindow.cpp` 1783행).
  - 창이 초점을 가지면 키가 창 경로로 가고, `SWidget::OnKeyDown`(`SWidget.cpp` 416–429행)이 Tab·방향키를 navigation으로 바꾼다. 그래서 빈 곳을 누른 뒤 Tab을 치면 안쪽 첫 Element로 초점이 간다.
  - Rocks는 초점이 없으면 키를 경로로 보내지 않는다.

  UP2까지는 이 경우를 차이 표에 "기능 없음(창 초점)"으로 두었다. UP3b에서 Rocks에 창 초점을 넣어(47.3.5절, 20.7절) 같은 값이 되었고 그 항목은 지웠다.
  - 이 초점이 생기는 경로: UE는 누름 뒤 처리기가 초점을 바꾸지 않았고 응답이 초점 받을 위젯을 정하지 않았으면, 처리 여부와 관계없이 경로에서 가장 안쪽의 초점 가능한 위젯에 Mouse 원인 초점을 준다(`SlateApplication.cpp` 5485–5503행). 장면 안에 초점 가능한 마디가 없으면 그 위젯은 창이다(UP0 덤프에서 확인).
  - 장면 준비의 `ClearAllUserFocus`는 실제 앱(창 활성화로 창이 초점을 받음)과 시작 상태가 다르다. 시작 상태를 Rocks와 같게 두려는 것이고, 창 초점 차이는 위 차이 항목이 다룬다.
- `SParityProbe`는 처리하지 않는 키에서 `SWidget` 기본 `OnKeyDown`을 부른다. 초점 가능한 위젯이 Tab·방향키를 navigation 응답으로 바꾸는 UE 기본 동작을 지키기 위해서다. 기록 결과는 그 응답의 처리 여부다.

**기록 줄 어휘.** UE `SParityProbe`와 Rocks `ParityProbe`가 같은 정의를 따르도록 기록 줄의 모양을 이 표 하나로 정한다. 생성기는 표에 없는 이름이 나오면 실패한다.

기록 줄 하나는 `(단계 id, 마디 id, 사건, 단계 구분, 결과)`다.

| 칸 | 값 |
|---|---|
| 마디 | 장면 마디 `id`, 또는 예약 이름 `preprocessor`(전처리기 단계의 전처리기). 예약 이름 `none`·`window`·`preprocessor`는 장면 마디 `id`로 쓸 수 없다 |
| 사건 | `PointerEnter`·`PointerLeave`·`PointerMove`·`PointerDown`·`PointerUp`·`KeyDown`·`KeyUp`·`Navigation`·`FocusReceived`·`FocusLost` |
| 단계 구분 | `Preview`(preview 처리기 — tunnel), `Bubble`(본 처리기 — 경로 bubble과 capture가 받은 사건 모두), `Direct`(응답 없는 통지 — 들어옴·나감·초점 받음·잃음) |
| 결과 | `Handled`·`Unhandled`·`None`(응답이 없는 통지). `Navigation` 줄은 돌려준 경계 규칙 이름 `Escape`·`Stop`·`Wrap`·`Explicit`·`Custom`·`CustomBoundary`다(47.3.5절) |

단계가 끝날 때마다 상태 줄 하나를 더 적는다. 상태 줄에는 사용자마다 capture 소유자, 초점 마디, 초점 원인이 들어간다(UE `FSlateUser::GetCursorCaptor`·`GetUserFocusedWidget`). 장면마다 열린 `Menu` 마디 하나(`menu` — 없으면 `none`, UE `SMenuAnchor::IsOpen`·Rocks `MenuAnchor::IsOpen`)도 적는다. 둘 이상 열리면 덤프·Rocks 시험 모두 장면 실패다. 아직 입력이 없어 UE가 만들지 않은 사용자는 capture·초점이 없다. 마디 위치·크기 줄(UV1)은 마디 `id`, 창 기준 위치(물리 픽셀), 로컬 크기(논리 단위), 누적 배율(DPI 포함)이다. 마지막 단계의 그리기 뒤(단계가 없으면 처음 그리기 뒤)에 읽는다.

**그리기는 배치가 안정될 때까지 되풀이한다.** 한 번 그려서는 배치가 확정되지 않는 UE 위젯이 있다. `SScaleBox`는 첫 prepass에 배율이 없고, 그리기에서 영역을 기억한 뒤 prepass를 다시 요청한다(`SScaleBox.cpp` 98–128·293–301행). `SWrapBox` `UseAllottedSize`는 Tick에서 선호 크기를 고친다(`SWrapBox.cpp` 47–55행). 그래서 처음 그리기와 단계마다의 그리기를, 양쪽 모두 배치 걸음 결과가 두 번 연달아 같을 때까지 되풀이한다. 상한은 8번이고 넘으면 장면 실패다.

- **배치 걸음으로 읽는다.** UE `GetPaintSpaceGeometry`는 그려진 위젯만 갱신되어, 접히거나 잘려 안 그려진 마디는 옛 값이 남는다. 그래서 그리기 결과가 아니라 배치를 다시 걸어 읽는다. UE는 `SWindow::GetWindowGeometryInWindow()`에서 시작해 `ArrangeChildren(기하, FArrangedChildren(EVisibility::All))`을 재귀로 부른다(hit test 경로가 쓰는 것과 같은 배치 함수). Rocks는 루트에서 자식 순서대로 각 Element의 배치 기하를 읽는다.
  - UE 걸음은 위젯마다 `TGuardValue<EFlowDirection>(GSlateFlowDirection, 위젯->ComputeFlowDirection())` 안에서 `ArrangeChildren`과 재귀를 한다. UE는 이 전역 값을 `SWidget::Paint`에서만 바꾸는데(`SWidget.cpp` 1603행), 패널 배치가 이 값을 읽는다(`SBoxPanel.cpp` 123·127행, `SOverlay.cpp` 148–149행, `SCompoundWidget.cpp` 73행, `SWrapBox.cpp` 338행). 걸지 않으면 오른쪽→왼쪽 장면이 왼쪽→오른쪽 기하로 덤프된다.
- **접힌 마디와 그 아래는 줄이 없다.** 생성기는 줄 없는 마디가 정확히 접힌 마디와 그 자손인지 본다(지금 마디 종류는 모두 자식을 전부 배치한다 — 다르면 덤프 걸음 잘못이라 생성이 실패한다). 자기 보이기가 Collapsed인 마디는 양쪽 모두 걸음을 멈추고 줄을 내지 않는다. UE 패널이 배치에서 빼서 걸음에 나오지 않는 마디도 줄이 없다. `EVisibility::All` 필터는 Collapsed도 통과시키므로(`Visibility.h` 107행) 접힘은 걸음이 위젯 보이기를 직접 본다. Rocks stack은 접힌 자식을 배치하지 않아 그 기하가 낡은 값이므로, 같은 규칙으로 읽지 않는다. 생성기는 줄이 없는 마디를 `absent`로 담고, 시험은 Rocks 쪽도 같은 마디가 빠졌는지 본다.
- **잘림은 기하를 바꾸지 않는다.** 부모 밖으로 나간 마디도 배치되므로 줄이 있다. 잘림(그리기·hit test 영역)은 UV3에서 입력으로 본다.
- **장면 루트를 확인한다.** 걸음에서 장면 루트의 기하가 창 영역(위치 0, 크기 = 창 크기 ÷ 앱 배율, 배율 = dpi × 앱 배율)과 다르면 덤프가 실패한다. `SWindow` 안쪽 구성(제목 막대·테두리)이 바뀌어 조용히 어긋나는 것을 막는다.
- **창 픽셀은 정수다.** 생성기는 장면의 모든 dpi(처음 값과 `setDpi` 값)에서 `창 크기 × dpi`가 정수인지 본다. OS가 반올림하면 덤프 끝의 크기 확인에서야 실패하기 때문이다.
- **앱 배율은 장면이 정한다.** UE 덤프는 장면마다 `SetApplicationScale(appScale × dpi)`를 부르고 끝나면 1로 되돌린다. 시작 때 앱 배율이 1이 아니면 실패한다(에디터 설정이 섞이지 않게).

#### 47.3.1 속성 대응

장면의 속성 이름은 아래 표 하나로 정한다. 생성기는 표에 없는 키를 거부한다. 장면에서 뺀 속성은 UE 기본값을 쓴다(UE가 기준선이므로). 생성기가 그 기본값을 채워 양쪽에 같은 값을 넘긴다.

공통 값의 철자:

- 정렬 `hAlign`·`vAlign`: `Fill`·`Start`·`Center`·`End`. UE `HAlign_Fill·Left·Center·Right`, `VAlign_Fill·Top·Center·Bottom` ↔ Rocks `StackAlignment::Fill·Start·Center·End`. 기본은 `Fill`이다(Fit는 `Center`).
- 여백 `padding`: `[왼쪽, 위, 오른쪽, 아래]`. UE `FMargin` 순서와 같다.
- 크기·위치는 논리 단위다.

**모든 마디**

| 장면 키 | UE | Rocks |
|---|---|---|
| `visibility`: `Visible`·`Collapsed`·`Hidden`·`HitTestInvisible`·`SelfHitTestInvisible`(기본 `Visible`) | `SWidget::SetVisibility(EVisibility::…)` | `Element::SetVisibility(Visibility::…)` |

**마디 속성(`props`)**

| 마디 | 장면 키 | UE | Rocks |
|---|---|---|---|
| `Probe` | `size [w, h]` | `SParityProbe` 원하는 크기 = max(size, 자식) | `ParityProbe` 같은 규칙 |
| `Probe` | `navigation {방향: {rule, target}}`(UP3) | `OnNavigation`이 만드는 `FNavigationReply`(47.3.5절) | `SetNavigationRule`·`SetNavigationIdentity`·`SetNavigationHandler` |
| `Probe` | `keyNavigation`(UP3, 기본 참) | 거짓이면 `SWidget::OnKeyDown`을 부르지 않음 | 거짓이면 `Super::OnKeyEvent`를 부르지 않음 |
| | `handles`·`previewHandles`·`captures`·`releases`(사건 이름 목록) | `handles`(bubble)·`previewHandles`(preview)에 든 사건은 `FReply::Handled()`다. 처리한 bubble 응답에 `captures`면 `CaptureMouse`, `releases`면 `ReleaseMouseCapture`를 더한다 | `PointerReply`의 `handled`·`capture`·`releaseCapture` |
| `Box` | `width`·`height`(없으면 지정 없음) | `WidthOverride`·`HeightOverride` | `SetWidthOverride`·`SetHeightOverride` |
| | `minWidth`·`minHeight`·`maxWidth`·`maxHeight`(없으면 지정 없음) | `MinDesiredWidth`·`MinDesiredHeight`·`MaxDesiredWidth`·`MaxDesiredHeight` | `SetSizeRange(최소, 최대)` — 지정 없음은 0과 float 최대 |
| | `minAspect`·`maxAspect`(없으면 지정 없음) | `MinAspectRatio`·`MaxAspectRatio` | `SetAspectRatioRange` — 지정 없음은 0 |
| | `padding`·`hAlign`·`vAlign` | `SBox` `Padding`·`HAlign`·`VAlign` | 자식의 `SlotPlacement`(20.10절) |
| `VStack`·`HStack` | `flow`: `Inherit`·`LeftToRight`·`RightToLeft`(기본 `Inherit`) | `FlowDirectionPreference`(`EFlowDirectionPreference`, 기본 Inherit — `SWidget.cpp` 244행) | `Element::SetFlowDirectionPreference`(47.3.2절 — UP1a에서 Rocks에 상속을 넣는다) |
| `Canvas` | 없음 | | |
| `Grid` | `columnFill`·`rowFill`: `[[번호, 비중], …]`(번호 0–7, 같은 번호 두 번은 받지 않는다) | `SetColumnFill`·`SetRowFill` | `SetColumnFill`·`SetRowFill`. 생성 헤더는 칸마다 비중 배열(길이 8)로 넘긴다. 비중 0은 지정 없음과 같다 — UE는 0인 칸을 측정 크기로 쓰고(`CalculateStretchedCellSizes`, `SGridPanel.cpp` 185행) 채움 배열은 열·행 수를 늘리지 않는다(410–420행) |
| `Wrap`·`VWrap` | 방향은 마디 종류로 정한다 | `Orientation` 가로·세로 | `WrapStack` 생성 방향 |
| | `preferredSize`(기본 100) | `PreferredSize` | `SetPreferredExtent` |
| | `innerPadding [x, y]` | `InnerSlotPadding` | `SetSpacing` |
| | `useAllottedSize` | `UseAllottedSize` | `SetUseAllottedSize` |
| | `hAlign`(줄 정렬, 기본 `Start` = UE `HAlign_Left` — `SWrapBox.h` 143행) | `SWrapBox` `HAlign` | `WrapStack::SetLineAlignment`(UP1c에서 넣음). UE와 같이 가로 Wrap에만 쓴다(`SWrapBox::OnArrangeChildren` 374–425행): `End`·`Center`는 줄 시작을 `floor(할당 폭 - 줄 폭)`·`floor((할당 폭 - 줄 폭) / 2)`로 옮기고, `Fill`은 줄의 slot 폭을 `slot 폭 / (줄 폭 - 간격 합) × (할당 폭 - 간격 합)`으로 늘린다. 줄 폭은 간격을 포함하고, 줄의 마지막 자식이 빈 자리 채움이면 줄 길이 한도다. UMG `UWrapBox` `HorizontalAlignment`에 해당하는 UiWidget `WrapStackWidget`의 줄 정렬 속성은 위젯 후속이다 |
| `Fit` | `stretch`: `None`·`Fill`·`ScaleToFit`·`ScaleToFitX`·`ScaleToFitY`·`ScaleToFill`·`UserSpecified`·`ScaleBySafeZone`·`UserSpecifiedWithClipping`(기본 `None` — Slate `SScaleBox.h` 86행. UMG `UScaleBox` 기본 `ScaleToFit`과 다르지만 덤프는 Slate 위젯이 기준이다) | `EStretch` 같은 이름 | `FitMode` `None`·`Fill`·`Fit`·`FitWidth`·`FitHeight`·`Cover`·`User`. `UserSpecifiedWithClipping`은 배율 계산이 `UserSpecified`와 같고 잘림만 달라 `User`에 대응한다(잘림은 기하를 바꾸지 않음). `ScaleBySafeZone`은 Rocks에 없고, 화면 없는 실행에는 게임 viewport가 없어 UE 안전 영역 배율이 늘 1이다(`SScaleBox::RefreshSafeZoneScale`). 덤프해도 얻는 것이 없어 생성기가 받지 않는다. 기능은 안전 영역(`SafeArea`) 단계에서 넣는다 |
| | `direction`: `Both`·`DownOnly`·`UpOnly` | `EStretchDirection` | `FitDirection` `Both`·`ShrinkOnly`·`GrowOnly`. UE와 같이 영역을 보는 방식(맞춤·가로·세로 맞춤·덮기)에만 쓰고 사용자 배율에는 쓰지 않는다(`SScaleBox::ComputeContentScale` 169–173행은 사용자 배율을 방향 제한 앞에서 돌려준다) |
| | `userScale`(기본 1, 0보다 커야 함) | `UserSpecifiedScale` | `SetUserScale`. UE는 거의 0인 배율이면 자식을 배치하지 않고(`OnArrangeChildren` 253–256행) Rocks는 배율 0으로 배치해 비교할 기하가 없으므로 생성기가 0 이하를 거부한다 |
| | `hAlign`·`vAlign`(기본 `Center`) | `HAlign`·`VAlign`(`Fill` 포함 — `SScaleBox.cpp` 269–279행) | `SetAlignment(StackAlignment 가로, StackAlignment 세로)`(UP1c에서 넣음). `Start`·`Center`·`End`는 연속 정렬 0·0.5·1과 같다. `Fill`이면 그 축은 자식에게 `영역 / 배율`을 주고 위치 0이다(UE `OnArrangeChildren`, `Stretch`가 `Fill`이면 정렬을 쓰지 않는다). 연속값 `SetAlignment(Vec2)`는 그대로 두고 Fill을 끈다. UiWidget `ScaleLayerWidget`의 정렬 속성에 Fill을 넣는 것은 위젯 후속이다 |
| | `ignoreInheritedScale` | `IgnoreInheritedScale` | `FitBox::SetIgnoreInheritedScale`(UP1c에서 넣음). 계산한 배율을 부모 배치 배율로 나눠 자식의 절대 배율이 창 DPI·앱 배율과 관계없게 한다(UE `SScaleBox::CustomPrepass` 119–125행). 모든 방식에 적용된다: `None`·`Fill`과 원하는 크기가 0인 축이 있어 배율 1로 남은 경우도 1/부모 배율이 된다. 원하는 크기도 `None`·`Fill`·사용자 배율은 자식 × 그 배율이다(`ComputeDesiredSize` 415–418행), `Fill`은 영역 크기의 자식을 원점에 그 배율로 둔다(239–242·282–287행) |
| `Scale` | `scale`(기본 1) | `SDPIScaler` `DPIScale` | `ScaleLayer::SetScale` |
| `Overlay` | 없음 | | |
| `Menu` | 없음(배치·방식은 마디 표에 고정) | | |

**slot 속성(`slot`, 부모 종류로 정한다)**

| 부모 | 장면 키 | UE | Rocks |
|---|---|---|---|
| `VStack`·`HStack` | `rule`: `Auto`·`Fill`·`FillContent`(필수) | `Auto…`·`Fill…`·`FillContent…`(높이·폭) | `StackSlot::rule` |
| | `weight`(기본 1)·`shrink`(FillContent 축소 비중, 기본 = `weight` — UE는 지정하지 않으면 늘림 비중을 쓴다, `BasicLayoutWidgetSlot.h` 499–510행) | `Fill…(weight)`·`FillContent…(weight, shrink)` | `weight`·`shrinkWeight` |
| | `min`·`max`(기본 0 = 제한 없음) | `Min…`·`Max…` | `minSize`·`maxSize`(0은 float 최대) |
| | `padding` | slot `Padding` | 주축 앞·뒤 = `before`·`after`, 가로지르는 축 앞·뒤 = `crossBefore`·`crossAfter`(VStack은 위·아래가 주축, HStack은 왼쪽·오른쪽) |
| | `hAlign`·`vAlign` | slot `HAlign`·`VAlign` | VStack: `vAlign` → `mainAlignment`, `hAlign` → `alignment`. HStack: `hAlign` → `mainAlignment`, `vAlign` → `alignment` |
| `Overlay` | `zOrder`(정수, 기본 지정 없음. -1은 받지 않는다 — UE `AddSlot`은 `INDEX_NONE`(-1)을 지정 없음으로 받아 지정한 -1과 구별되지 않는다) | `AddSlot(ZOrder)`. 지정 없음(`INDEX_NONE`)이면 마지막 slot의 zOrder + 1이다(`SOverlay.cpp` 238–244행) | 지정하면 `TryAddSlot(child, zOrder)`, 없으면 `TryAddChild`(같은 규칙인지 덤프로 본다) |
| | `padding`·`hAlign`·`vAlign` | slot `Padding`·`HAlign`·`VAlign` | 자식의 `SlotPlacement` |
| `Canvas` | `anchors [minX, minY, maxX, maxY]`(기본 0, 음수 허용 — UE `FAnchors`도 범위를 강제하지 않는다. min ≤ max — Rocks `CanvasSlot::IsValid`가 거꾸로 된 anchor를 받지 않는다) | `FAnchors` | `CanvasSlot::anchorMin`·`anchorMax` |
| | `offset [l, t, r, b]`(기본 `[0, 0, 1, 1]`, 음수 허용) | `Offset`(`FMargin`) | `CanvasSlot::offset` |
| | `alignment [x, y]`(기본 `[0.5, 0.5]`, 음수 허용) | `Alignment` | `CanvasSlot::alignment` |
| | `autoSize`(기본 거짓) | `AutoSize` | `autoSize` |
| | `zOrder`(수, 기본 0, 음수 허용) | `ZOrder`(`TOptional<float>`, 지정 없음은 0 — `SConstraintCanvas.h` 52행) | `zOrder`(float). 같은 값은 넣은 순서, 큰 값이 뒤다(UE `AddSlot` 정렬 — `SConstraintCanvas.cpp` 132–177행) |
| `Grid` | `column`·`row`·`columnSpan`·`rowSpan`·`layer`(정수, 기본 0·0·1·1·0. 칸 번호 0 이상, span 1 이상, layer 음수 허용) | `AddSlot(Column, Row, Layer)`·`ColumnSpan`·`RowSpan` | `GridSlot` 같은 이름 |
| | `nudge [x, y]`·`padding`·`hAlign`·`vAlign` | `Nudge`·`Padding`·`HAlign`·`VAlign` | `nudge`·`padding`·`horizontal`·`vertical` |
| `Wrap`·`VWrap` | `forceNewLine`·`fillEmptySpace`(기본 거짓) | 같은 이름 | `WrapSlot` 같은 이름 |
| | `fillLineWhenSizeLessThan`(없으면 지정 없음) | `FillLineWhenSizeLessThan`(`TOptional`) | `fillLineWhenSizeLessThan` — 지정 없음은 0 |
| | `padding`·`hAlign`·`vAlign` | slot `Padding`·`HAlign`·`VAlign` | `WrapSlot::placement` |
| `Probe`·`Box`·`Fit`·`Scale` | 없음(자식 하나) | | |

- `zOrder`가 같은 Overlay 자식, 기본값만 다른 Canvas `offset`처럼 UE와 Rocks 기본값이 다른 속성은 생성기가 늘 UE 값을 채워 넘긴다. 그래서 Rocks 기본값 차이는 비교에 나오지 않는다. Rocks 기본값을 UE에 맞출지는 해당 장의 일이다.
- "기능 없음" 속성을 쓴 장면은 Rocks builder가 그 속성을 무시하고 경고 로그를 남긴다. 차이는 차이 표가 받는다. 조용히 건너뛰는 것이 아니라 차이 표 항목이 그 장면을 가리켜야 시험이 통과한다. 그래서 기능 없음 장면은 차이가 기하에 드러나게 꾸민다. UP1c 덤프가 처음 찾은 기능 없음 둘(Wrap 줄 정렬, Fit `ignoreInheritedScale`)은 47.6절 원칙대로 Rocks에 넣어 지금은 기능 없음 속성이 없다.

#### 47.3.2 흐름 방향 상속(UP1a에서 Rocks에 넣음)

UE는 흐름 방향을 위젯마다 정하고 자손이 물려받는다(3장 "흐름 방향"이 정한 구조). Rocks는 `StackPanel` 하나에만 흐름 방향이 있어 RTL stack 아래의 Overlay·Frame·중첩 stack이 뒤집히지 않았다. 47.6절 원칙(기본은 Rocks를 고친다)에 따라 UP1a에서 UE 구조대로 넣는다.

- **값과 계산(UE `SWidget::ComputeFlowDirection`, `SWidget.h` 1356행):**
  - `FlowDirection`(`LeftToRight`·`RightToLeft`)과 `FlowDirectionPreference`(`Inherit`·`Culture`·`LeftToRight`·`RightToLeft`)를 UiCore `FlowDirection.h`에 둔다. `StackPanel.h`의 `FlowDirection`을 이리로 옮긴다.
  - `Element::SetFlowDirectionPreference`·`GetFlowDirectionPreference`. 기본은 `Inherit`(UE `SWidget.cpp` 244행)다. 바꾸면 그 Element의 배치를 다시 한다.
  - `Element::ComputeFlowDirection()`: `LeftToRight`·`RightToLeft`는 그대로, `Culture`는 `GetLocalizedLayoutDirection()`, `Inherit`는 부모의 계산값이다. 부모가 없으면 `RootFlowDirection()`이다: `SetFlowDirectionFollowsCultureByDefault`(UE CVar `Slate.ShouldFollowCultureByDefault`, 기본 거짓)가 참이면 culture 방향, 아니면 `LeftToRight`다(UE `SlateInvalidationRoot.cpp` 385–389행 — 창 루트가 Inherit면 `GSlateFlowDirection` 기본 LTR). 그래서 RTL culture여도 `Culture`를 명시한 Element 아래만 뒤집힌다.
  - 계산값은 Element마다 cache한다. 흐름 방향을 바꿀 수 있는 일(선호 변경, 부모 바뀜, culture 방향·따르기 설정 변경)이 전역 세대를 올리면 다시 계산한다. `ArrangeIfNeeded`는 지난 배치의 흐름 방향을 기억해, 기하가 같아도 흐름 방향이 바뀌었으면 다시 배치한다(부모를 옮긴 Element도 이 경로로 맞는다).
  - `GetLocalizedLayoutDirection()`·`SetLocalizedLayoutDirection()`: 프로세스 하나의 값이다. UE `FLayoutLocalization::GetLocalizedLayoutDirection`(현재 culture의 RTL 여부)에 대응한다. 기본은 `LeftToRight`다. `Application`이 배치 전마다 그 창의 화면 언어로 알린다(Localization 9.4a절).
  - `ElementArgs::flowDirection`(기본 `Inherit`)으로 선언형에서도 준다. `StackPanel::Args::flow`·`StackPanel::SetFlowDirection`은 없앤다(쓰는 곳이 없다 — UE처럼 공통 인자 하나로 준다).
- **slot 배치:** `SlotPlacement::PlaceChild`·`ArrangeChild`가 흐름 방향을 인자로 받는다. RTL이면 여백 왼쪽·오른쪽과 가로 정렬 `Start`·`End`를 바꾼다(UE `ArrangeSingleChild`·`LayoutPaddingWithFlow`). `Element::ArrangeInSlot`은 부모 호스트가 정한 방향을 쓴다. 호스트는 `virtual FlowDirection SlotFlowDirection() const`로 알리고, 기본은 자기 `ComputeFlowDirection()`이다(UE `SCompoundWidget.cpp` 73행 — compound 위젯은 흐름 방향을 따른다).
- **UE가 흐름 방향을 읽는 호스트**(`GSlateFlowDirection`을 쓰는 UE 위젯 — SBorder·SBoxPanel·SCompoundWidget·SOverlay·SWidgetSwitcher·SWrapBox·SScrollBox):
  - `Frame`(SBorder): 자기 여백 좌우와 가로 정렬도 뒤집는다.
  - `StackPanel`(SBoxPanel): 지금 뒤집기 코드를 `ComputeFlowDirection()`으로 돌린다.
  - `Overlay`·`Switcher`·compound 컨트롤: 기본값(자기 계산값)을 쓴다.
  - `WrapStack`(SWrapBox): slot 자리를 뒤집고 slot 안 정렬은 뒤집지 않는다(UP1c 덤프로 맞춤). UE `FinalizeLine`(337–340행)은 `x = 줄 길이 한도 - x - slot 폭`으로 slot 자리를 뒤집는다. slot 안 정렬은 흐름 방향 인자가 없는 `AlignChild`를 불러 늘 왼쪽→오른쪽이다. 그래서 `WrapStack::SlotFlowDirection`은 `LeftToRight`다. 세로 Wrap에서도 UE는 같은 식에 세로 한도(높이)를 써서 x를 뒤집는다. 높이로 가로 자리를 뒤집는 것은 UE 결함으로 보고, Rocks는 세로 Wrap을 자기 폭으로 뒤집는다(47.6절 차이 표). 자기 폭인 까닭: 오른쪽→왼쪽에서는 첫 열이 오른쪽 끝에 붙어야 한다(`StackPanel`과 같다). 원하는 폭(열 폭 합)으로 뒤집으면 할당 폭이 더 넓을 때 열 묶음이 왼쪽에 남아 왼쪽→오른쪽과 구분되지 않는다.
  - 한 축 맞춤 되먹임 주의: `FitBox`의 `FitWidth`·`FitHeight`는 다른 축에 지난 배율을 곱한 크기를 원한다(UE `SScaleBox::ComputeDesiredSize`). 이런 상자를 서로 안에 겹치거나 원하는 크기를 그대로 할당하는 부모 안에 두면 배치마다 배율이 되먹임되어 크기가 계속 커질 수 있다. UE도 같아 동작은 바꾸지 않고 `FitBox.h` 주석에 적는다.
- **UE가 흐름 방향을 읽지 않는 호스트**: `SizeBox`(SBox, `SBox.cpp` 196–197행)·`ScaleLayer`(SDPIScaler)는 `SlotFlowDirection`을 `LeftToRight`로 재정의한다. `WindowTitleBarArea`(`SWindowTitleBarArea.cpp` 217행)도 재정의한다(`Frame`은 자기 여백·정렬 뒤집기도 `SlotFlowDirection`으로 정한다). 앞으로 넣을 `SafeArea`(SSafeZone, `SSafeZone.cpp` 207행)도 같다 — 기본값(흐름 방향을 따름)이 아니므로 만들 때 재정의한다. `Grid`(SGridPanel, `SGridPanel.cpp` 267–268행)·`UniformGrid`·`AnchorCanvas`(SConstraintCanvas)는 `LeftToRight`로 놓는다.
- **이번에 넣지 않는 것**(UV1 기하 밖): 그리기 반전(SImage `bFlipForRightToLeftFlowDirection`·SProgressBar), 팝업 자리(SMenuAnchor), 가로 스크롤(SScrollBox), 컨트롤이 자식을 손으로 놓는 자리(NoticeBox·SectionHeader 등 — UE는 안쪽 stack이 뒤집는다). RTL 컨트롤 단계에서 한다. 9장 후속에 적는다.

#### 47.3.3 활성과 합성 커서 이동(UP2)

- **활성(`enabled`, 기본 참).** 모든 마디에 둔다. UE는 `SWidget::SetEnabled(false)`, Rocks는 `Element::SetEnabled(false)`다. UE는 포인터와 키를 다르게 다룬다. 포인터 경로는 루트에서 내려가 첫 비활성 위젯에서 자른다(`HittestGrid.cpp` 236–245행 — 그 위젯과 아래는 사건을 받지 않고 그 부모가 받는다). 키 경로는 초점 경로를 그대로 쓰고 비활성 위젯 하나씩만 건너뛴다(`SlateApplication.cpp` 4937행 글자, 5027행 KeyDown preview, 5049행 KeyDown bubble의 `IsEnabled()` 검사 — 비활성 부모 아래의 활성 자식은 키를 받는다). Rocks의 경로 자름(20.5절)과 비활성 하위 트리 초점 거절(20.12절)이 이와 어떻게 다른지 장면의 기록 줄로 비교한다.
- **합성 커서 이동(UP2b).** UE는 UI가 바뀌어도 커서가 가만히 있으면 OS 이동 사건이 없으므로, 깨어 있는 프레임마다 사용자별로 지금 커서 자리에 이동 사건을 만들어 `ProcessMouseMoveEvent(사건, bIsSynthetic = true)`로 보낸다(`FSlateUser::QueueSyntheticCursorMove`·`SynthesizeCursorMoveIfNeeded`, `SlateUser.cpp` 720–770행, 호출은 `SlateApplication.cpp` 1731·1805행). 합성 이동은 다음이 실제 이동과 다르다.
  - 전처리기를 부르지 않는다(`ProcessMouseMoveEvent` 6399행).
  - 끌기 감지를 시작하지 않는다(`RoutePointerMoveEvent` 5705행).
  - capture 중이면 captor에 `OnMouseMove`를 보내지 않는다(5873–5878행). capture가 없으면 커서 아래 경로에 들어옴·나감과 `OnMouseMove` bubble을 실제 이동과 같이 보낸다.

  Rocks에는 이 경로가 없어 커서가 가만히 있으면 UI가 바뀌어도 hover가 낡은 채 남는다. 47.6절 원칙대로 UP2b에서 Rocks에 넣는다: `Application`이 사용자마다 마지막 실제 포인터 사건(이동·누름·뗌)의 자리·범위(scope)·버튼을 기억하고, 호스트가 프레임마다 부르는 `Application::SynthesizePointerMoves()`가 그 자리에 위 세 규칙의 합성 이동을 보낸다. 부르는 때(hit grid가 바뀐 때만)·창 밖 커서·입력 끊김의 처리는 20.14절이다.
  - "이동 없이 온 누름에서도 hover를 갱신한다"(20.12절 의도한 차이)는 남긴다(20.14절 — 누름 처리기가 낡은 hover를 보지 않게). 장면 PreprocessorMove의 차이 항목도 그대로다.
  - UP2b는 `setEnabled` 단계도 넣는다. 초점·capture를 가진 요소나 그 조상이 장면 중 비활성이 될 때의 초점·capture·hover를 본다.
  - 기하는 모든 단계를 돈 뒤 읽으므로, 생성기의 "줄 없는 마디 = 접힌 마디" 검사는 마디마다 마지막 `setVisibility` 값(없으면 마디 `visibility`)으로 본다.
  - 단계 키: `setVisibility`는 `node`·`visibility`(마디 `visibility`와 같은 이름 다섯), `setEnabled`는 `node`·`enabled`(참·거짓), `frame`은 키가 없다. 세 단계 모두 장면 마디만 가리킨다(예약 마디 금지).
  - 덤프의 `frame` 단계: 사용자별로 그 사용자의 마지막 `move` 자리(이전 자리도 같은 자리)와 누른 버튼으로 사건을 만들어 `ProcessMouseMoveEvent(사건, true)`를 부른다. `SynthesizeCursorMoveIfNeeded`를 그대로 부르지 않는 까닭: 사용자 0의 커서는 플랫폼 커서라 `GetCursorPosition`이 실제 OS 마우스 자리를 읽는다(화면 없는 실행에서도 같다). 사건 모양(같은 자리 두 개·`EKeys::Invalid`·포인터 번호)은 `SynthesizeCursorMoveIfNeeded`와 같다. 아직 `move`가 없는 사용자는 건너뛴다(UE에도 그 사용자가 없다). Rocks는 `SynthesizePointerMoves()`를 한 번 부른다.

#### 47.3.4 메뉴(UP2c)

UE 같은 창 메뉴는 화면 없는 실행에서도 열린다. `SWindow`가 창 겹침 층을 갖고(`SWindow.cpp` 605–615·1333–1339행), `SMenuAnchor`는 `PushHostedMenu`로 메뉴 stack에 넣고 자기 둘째 자식으로 메뉴를 그린다(SMenuAnchor.cpp 476–508행). 바깥 정리는 `Process*` 누름 경로의 초점 바뀜으로 일어나 47.3절 호출로 관찰할 수 있다.

- 메뉴 내용(둘째 자식과 그 자손)은 배치 줄이 없다. 팝업 자리는 UV1 기하 밖이다(47.2절 "넣지 않는 것"). 양쪽 걸음이 그 마디를 건너뛰고, 생성기는 그 마디에 줄이 있으면 실패한다.
- 장면은 메뉴 영역과 바깥 마디가 겹치지 않게 짠다(UE 메뉴 감싸개 `SMenuContentWrapper`의 바탕·외곽선이 메뉴 내용 둘레에 붙는다 — 누름은 메뉴 내용 가운데를 누른다).
- `openMenu` 단계 키: `node`(`Menu` 마디), `focus`(참·거짓, 기본 참), `user`. 다른 마디 종류를 가리키면 생성기가 실패한다.
- 초점을 넣어 여는 `openMenu`는, 사용자 1 이상이면 그 사용자의 입력 단계(이동·누름·뗌·키) 뒤에만 둔다. UE는 주 사용자(0)만 시작 때 만들고 다른 사용자는 입력 때 만든다. 아직 없는 사용자의 `SetUserFocus`는 아무것도 하지 않아(`SlateApplication.cpp` 2721–2724행) 메뉴가 초점 없이 열린다. 생성기가 어기면 실패한다. (UP2c 첫 덤프에서 메뉴가 초점을 받지 못한 실제 원인은 정규화 JSON에 `focus` 키가 빠진 것이었다 — 47.3.4절 덤프 쪽 `TryGetBoolField`.)
- UE 덤프는 메뉴를 열 때 `SetIsOpen(true, focus, user)`만 부른다. 열린 메뉴는 다음 단계 그리기에서 자리를 잡는다(그리기 안정까지 되풀이 — 47.3절).
- Rocks `Menu` 마디의 메뉴 생성기는 미리 만든 둘째 자식 마디를 돌려준다(장면 마디 표 순서는 그대로 앞 순회다).
- Rocks `Menu` 마디는 `MenuAnchor`(단추)라 내용(첫째 자식) 누름이 단추로 올라가 메뉴를 여닫는다. UE `SMenuAnchor`는 누름을 받지 않는다. 장면은 anchor 내용을 누르지 않는다(Rocks 덤프는 단추 바탕·초점을 끄지만 누름 처리는 남는다). Rocks 시험은 `down` 단계의 맞은 요소가 `Menu` 마디 안이면 장면 실패로 본다 — 그런 장면의 차이가 동작 차이로 잘못 고정되지 않게 한다. anchor 누름(여는 버튼의 누를 때 활성·터치 재열기 방지)은 UE 기준 없이 Rocks 시험(`MenuOutsidePressTests`)으로만 본다.

#### 47.3.5 초점·탐색(UP3)

UE의 키 탐색 흐름은 다음과 같다. 장면은 이 흐름의 각 고리를 하나씩 드러내게 짠다.

1. 키는 초점 경로를 preview로 내려가고 bubble로 올라간다. 비활성 위젯은 건너뛴다(`SlateApplication.cpp` 5027·5049행).
2. 초점을 받을 수 있는 위젯의 기본 `OnKeyDown`이 Tab·방향키를 navigation 응답으로 바꾼다(`SWidget.cpp` 416–429행, `NavigationConfig.cpp` 59–81행 — Shift+Tab은 Previous, Ctrl·Alt·Command가 눌리면 Tab을 바꾸지 않는다).
3. 초점 경로 맨 위의 `SWindow`도 초점을 받을 수 있다(`SWindow.cpp` 1783행). 그래서 경로의 어떤 위젯도 처리하지 않은 Tab·방향키는 마지막에 창이 navigation으로 바꾼다. 창 자체가 초점일 때도 같다.
4. navigation 응답이 나오면 초점 경로를 잎에서 올라가며 활성 위젯의 `OnNavigation`을 부른다. 처음으로 Escape가 아닌 규칙을 돌려준 위젯, 또는 창에서 멈춘다(`SlateApplication.cpp` 3681–3693행).
5. 목적지는 `CalculateDestinationWidget`(6498–6597행)이 정한다.
   - Explicit는 받는 위젯이 활성이고 초점을 받을 수 있을 때만 간다.
   - Custom은 위임을 부른다.
   - Next·Previous는 트리 순서로 찾는다(`FWeakWidgetPath::ToNextFocusedPath`, `WidgetPath.cpp` 441–474행 — 규칙 위젯에서 Stop은 멈추고 Wrap은 처음·끝으로 간다).
   - 방향은 창 hit grid를 훑는다(`FindNextFocusableWidget`).

장면 정의는 다음을 더한다.

- **Probe `navigation`.** 방향 이름(`Left`·`Right`·`Up`·`Down`·`Next`·`Previous`)을 키로, `{rule, target}`을 값으로 둔다. 뺀 방향은 Escape다.
  - `rule`은 경계 규칙 여섯 가지다. Explicit·Custom·CustomBoundary는 `target`(장면 마디 `id`)이 있어야 한다. 다른 규칙에 `target`이 있으면 생성기가 실패한다.
  - UE `SParityProbe`는 `OnNavigation`을 고쳐 이 표로 `FNavigationReply`를 만든다. Explicit는 받는 위젯, Custom·CustomBoundary는 그 위젯을 돌려주는 위임이다(`FNavigationMetaData`와 같은 모양 — `SWidget.cpp` 653–661행).
  - Rocks `ParityProbe`는 `SetNavigationRule`로 규칙을 정한다. 대상은 navigation identity(마디 `id`에서 만든 Guid, 장면 공통 domain)로 가리키고, Custom·CustomBoundary는 `SetNavigationHandler`로 같은 Guid를 돌려준다.
  - 두 Probe 모두 `OnNavigation`이 불리면 `Navigation` 줄(단계 구분 `Bubble`, 결과는 돌려준 규칙 이름)을 적는다.
- **Probe `keyNavigation`(기본 참).** 거짓이면 처리하지 않는 KeyDown에 기본 `OnKeyDown`을 부르지 않고 Unhandled를 돌려준다. 키를 navigation으로 바꾸지 않는 초점 위젯(UE에서 `OnKeyDown`을 고쳐 `SWidget` 기본을 부르지 않는 위젯)이다. bubble 중 변환이 조상이나 창으로 넘어가는 장면에 쓴다. Rocks는 `OnKeyEvent`에서 `Super`를 부르지 않는다.
- **보조 키는 키 단계로 누른다.** Shift+Tab은 `keyDown LeftShift` → `keyDown Tab` → `keyUp Tab` → `keyUp LeftShift`다. 실제 OS 순서와 같다.
  - Rocks는 사용자별 chord가 보조 키 사건으로 바뀐다(`UpdateChord`).
  - UE `FKeyEvent`는 보조 키 상태를 사건마다 받는다. 덤프는 누른 보조 키(`LeftShift`·`RightShift`·`LeftControl`·`RightControl`·`LeftAlt`·`RightAlt`)를 기억해 이후 키 사건의 `FModifierKeysState`를 만든다. UE 플랫폼 보조 키 상태는 사용자 구분이 없으므로, 생성기는 보조 키 단계가 두 사용자에 걸친 장면과 보조 키가 눌린 동안 다른 사용자의 키 단계가 있는 장면을 거부한다(UE는 그 키에도 보조 키를 싣고 Rocks chord는 사용자별이다).
  - Ctrl+Tab 장면은 두지 않는다. 덤프는 에디터 프로세스라 UnrealEd 전역 명령 `FGlobalEditorCommonCommands::SummonControlTabNavigation`(`GlobalEditorCommonCommands.cpp` 48행, 대응 94–107행)이 Ctrl+Tab을 가로채고, 화면 없는 창에서 `GetFullScreenInfo` fatal로 죽는다(UP3a 덤프에서 확인). 보조 키가 눌린 Tab을 바꾸지 않는 규칙(`NavigationConfig.cpp` 71–76행)은 에디터에 바인딩이 없는 Alt+Tab 장면 `TabWithAlt`로 확인한다(Ctrl은 Rocks 단위 시험 `KeyNavigationTests`).
  - 덤프는 에디터 프로세스라 사용자 0이 `FEditorNavigationConfig`를 쓴다(`SlateApplication.cpp` 4803–4813·950행). Tab·방향키 규칙은 런타임 기본과 같고, 다른 점은 `bIgnoreModifiersForNavigationActions = false` 하나다. 보조 키와 함께 누른 Enter·Escape 같은 동작 장면을 넣으면 기준값이 런타임 UE와 달라질 수 있으니 그때 이 점을 차이 사유로 적는다.
  - 생성기는 보조 키를 두 번 누르거나 누르지 않은 보조 키를 떼는 장면, 장면 끝에 보조 키가 눌린 채 남는 장면을 거부한다.
- **사용자 1 이상의 `focus` 단계는 그 사용자의 입력 단계 뒤에만.** 초점을 넣어 여는 `openMenu`(47.3.4절)와 같은 까닭이다. UE는 없는 사용자의 `SetUserFocus`를 무시한다. 생성기가 어기면 실패한다.

UP3에서 Rocks에 넣는 두 가지(20.7절 "창 단계 navigation", 20.5절 "비활성이 된 초점 보유자")는 다음과 같다.

- **창 초점(`window`).** 47.3절 "UE 창 자체의 초점" 차이를 Rocks에 사용자별 창 초점 상태로 넣는다(`Application::HasWindowFocus`). 상태 줄은 UE처럼 `window Pointer`를 적는다. `WindowFocusReason` 차이 항목은 없어졌다(UP3b).
  - 빈 곳 누름이 쥔 요소 초점이 같은 누름의 관찰자(바깥 누름으로 닫히는 메뉴)로 경로를 잃으면, 누름 처리 끝에서 그 초점을 지우고 창 초점을 준다. UE는 이 누름에서 창이 초점을 가져가 메뉴가 닫힌다(장면 MenuOutsideEmpty).
- **비활성이 된 보유자는 초점을 쥔다.** UE처럼 초점이 남고, 키는 막힌 부분을 건너뛰어 조상이 받으며, 탐색은 그 자리에서 시작한다. DisableHolder 차이 항목은 capture만 남았다(UP3b).

### 47.4 덤프 실행

`Rocks.ToolTests ue-ui-parity-dump [--engine <UE 설치 경로>] [--work <작업 폴더>]`

1. 엔진 경로를 정한다. 우선순위는 인자 → `ROCKS_UE_ROOT` → 기본값 `C:\Program Files\Epic Games\UE_5.8`이다.
2. `Engine/Build/Build.version`이 5.8.4, CL 58902052인지 확인한다. 다르면 이유를 출력하고 실패한다. 다른 판의 기준값은 받지 않는다.
3. `Scenes/*.json5`를 정규화한 JSON(키 정렬, float는 최단 왕복 표기, LF)으로 바꿔 작업 폴더에 `Scenes.json`으로 쓴다.
4. `Build.bat`으로 빌드한다.
5. `UnrealEditor-Cmd.exe`로 `Rocks.Parity` 시험을 돌린다. 시험이 실패하거나 결과 파일이 없으면 로그 위치를 출력하고 실패한다.
6. 결과를 `Baselines/`에 쓴다.
7. 생성(`--write`)을 부른다.

- 결과 JSON 머리에 적는 것:
  - 엔진 판과 CL
  - 장면 해시: 정규화한 `Scenes.json`의 BLAKE3
  - 덤프 코드 해시: `Source/**`, `.uproject`, UE 빌드·실행 인자의 BLAKE3다. 경로를 정렬하고 줄 끝을 LF로 맞춘 뒤 잰다.
  - 두 해시는 작업 폴더에 복사한 바이트로 잰다. 덤프가 도는 몇 분 동안 저장소의 장면이나 소스가 바뀌어도, 실제로 덤프한 입력의 해시가 남는다.
  - 생성 날짜
- 덤프는 기준값을 바꿀 때만 돈다. CI는 돌리지 않는다(UE 설치가 필요하다).

### 47.5 생성기와 Rocks 시험

생성기(`UeUiParityTables`)는 `Scenes/*.json5`, `Baselines/*.json`, 덤프 코드를 읽는다.

- 지금 장면 해시나 덤프 코드 해시가 기준값 머리와 다르면 실패하고 "다시 덤프하라"고 알린다. 장면이나 builder·`SParityProbe`·속성 대응을 고치고 덤프하지 않은 상태를 막는다.
- `Engine/Source/Runtime/UiFramework/Tests/UeParity/UeParityBaselines.generated.h`를 쓴다.
  - 첫 줄은 영어로 쓴다: `// Generated file. Do not edit by hand: Rocks.ToolTests ue-ui-parity-tables --write`.
  - 표는 이름 있는 namespace 안의 `inline constexpr`다. 시험 묶음이 unity build로 파일마다 고유 namespace를 쓰기 때문이다.
  - 출력은 clang-format을 거친 모양 그대로 낸다.
  - 담는 것: 장면 표(마디 종류·속성·자식 범위, `id` 이름 표), 단계 표, 기대값(UV1 마디 위치·크기·누적 배율, UV3·UV4 기록 줄과 상태 줄).
- policy 검사 `ue-ui-parity-tables`가 두 가지를 본다.
  - 저장소의 생성 헤더가 지금 원본으로 만든 결과와 byte 단위로 같은가.
  - 해시가 맞는가.

  그래서 장면만 고치고 덤프하지 않으면 policy가 실패한다. 하위 명령은 기본으로 차이만 보고하고, `--write`면 파일을 고친다.

Rocks 쪽 파일(`Engine/Source/Runtime/UiFramework/Tests/UeParity/` — 시험 하위 폴더 선례 `ObjectRuntime/Tests/Reflection/`):

| 파일 | 내용 |
|---|---|
| `UeParityTypes.h` | 장면·기록 형식(손으로 쓴다). 생성기가 쓰는 열거 이름과 같아야 한다. |
| `UeParityBaselines.generated.h` | 생성 결과 |
| `UeParityScene.h/.cpp` | 장면 표로 Element 트리를 만들고 단계를 실행한다. 지원하지 않는 마디·단계·배율이면 로그를 남기고 실패한다(조용히 건너뛰지 않는다). |
| `ParityProbe.h/.cpp` | 기록 Element. 47.3절 어휘로 적는다. |
| `UeParityCheck.h/.cpp` | 묶음 비교와 차이 표 적용 |
| `UeParityDifferences.h` | 알려진 차이 표(47.6절) |
| `UeParityTests.cpp` | 묶음마다 시험 하나(`UiFramework_UeParityLayout`·`Routing`·`Focus`) |

판정 기준:

- 위치·크기는 차이 허용값 `LayoutTolerance = 0.01f`(px)로 비교한다. 두 쪽 모두 float이고 계산 순서가 같으면 같은 값이 나와야 한다. 허용값은 누적 오차만 받는다.
- 기록 줄과 상태 줄은 정확히 같아야 한다.
- 시험 실패 메시지에는 장면 이름, 마디·단계 `id`, UE 값, Rocks 값을 모두 적는다.

### 47.6 차이 처리

UE 기준값과 Rocks 결과가 다르면 다음 순서로 처리한다.

1. **기본은 Rocks를 고친다.** 같은 단계 안에서 UE에 맞추고, 고친 내용은 해당 장(20장 등)에 적는다.
2. **의도한 차이**만 차이 표에 남긴다. 이미 문서에 결정된 것이어야 한다(예: 26.10절 Space 선택의 Single·None 동작). 새로 의도한 차이를 만들면 그 장에 결정을 먼저 적는다.
3. **기능 없음**(어느 쪽에 그 속성·사건이 없음)도 차이 표에 남기고, 기능을 만들 단계를 적는다.

`UeParityDifferences.h` 항목에 담는 것: 장면 이름, 항목, UE 값, Rocks 값, 사유와 문서 근거 절. 항목 이름은 `layout.<마디>`·`records.<단계>`·`capture.<단계>.<사용자>`·`focus.<단계>.<사용자>`다. 마디 이름 `none`·`window`·`preprocessor`는 값 문자열·기록 줄에 쓰므로 장면에서 쓸 수 없다. 값은 비교 실패 로그에 나오는 문자열 그대로다.

시험이 차이 항목을 다루는 방식:

- 항목이 있으면 Rocks 값이 항목의 Rocks 값과 같아야 한다. 기준값도 항목의 UE 값과 같아야 한다. 그래서 기준값이 바뀌면 낡은 항목이 드러난다.
- 쓰이지 않은 항목이 있으면 실패한다. 어느 장면에도 없는 장면 이름의 항목도 실패한다(장면 이름을 바꾸거나 지운 뒤 남은 항목).
- 같은 원인이 여러 장면에 나오는 차이는 장면 `*`(모든 장면)와 `*`로 끝나는 항목(앞부분이 같은 항목)으로 한 줄에 담는다. 값 문자열은 그대로 정확히 같아야 한다. `*` 항목은 쓰임 검사에서 빠지므로, 같은 원인의 고정 장면 항목 하나를 그 앞에 둔다. 차이가 사라지면 고정 항목이 실패해 둘을 함께 지운다.

**UE에 맞춰 고친 차이.** 덤프가 찾아 Rocks를 고친 항목이다. 차이 표에는 남기지 않는다.

| 단계 | 항목 | UE 근거 | 고친 곳 |
|---|---|---|---|
| UP0 | 마우스 들어옴 통지 순서: UE는 잎→루트(bubble)다. Rocks는 루트→잎이었다. 나감(잎→루트)과 나감 먼저 보내기는 같았다. | `SlateApplication.cpp` 5752행(나감, 경로 끝에서 앞으로), 5910행(들어옴, `FBubblePolicy`) | `Application::UpdateHover`(`ApplicationHover.cpp`) |
| UP0 | 끌기 들어옴 통지 순서: UE는 `OnDragEnter`도 잎→루트다. Rocks는 바깥부터였다(리뷰가 같은 근거로 찾음). | `SlateApplication.cpp` 5897행(`FBubblePolicy`) | `ApplicationDragDrop.cpp`, 29장 29.3절 |
| UP1a | 흐름 방향 상속: Rocks는 `StackPanel`에만 흐름 방향이 있었다(47.3.2절). | `SWidget::ComputeFlowDirection`(`SWidget.h` 1356행), `SWidget.cpp` 1603행 | `Element::SetFlowDirectionPreference`·`ComputeFlowDirection`, `SlotPlacement`·`Frame`·`StackPanel`, 3장 |
| UP1a | 여백이 있는 가운데 정렬: UE는 여백을 포함한 칸 기준 `(칸 - 자식) / 2 + 앞 여백 - 뒤 여백`이다. Rocks는 여백 안쪽의 가운데(여백 차이의 절반만 반영)였다. stack 주축·가로지르는 축, `Frame`, `SlotPlacement`(Grid·UniformGrid·Overlay·SizeBox 등) 모두다. | `LayoutUtils.h` 664·716행(`AlignChild`) | `SlotPlacement::PlaceChild`, `Frame::Arrange`, `StackPanel::Arrange`(주축 여백도 slot 배치에 넣음), 20.10절 |
| UP1b | Grid 칸 수: UE는 보이기와 관계없이 slot이 칸을 만든다. Rocks는 보이는 자식만 셌다. 접힌 자식만 있는 열에 비중이 있으면 UE에서는 공간을 받는다. | `SGridPanel.cpp` 410–420행(`NotifySlotChanged`) | `Grid::ComputeDesiredSize` |
| UP1b | Grid 공간 부족: UE는 남은 공간(공간 - 측정 칸 합)이 음수여도 비중대로 나눠 비중 칸이 음수 폭이 되고 뒤 칸이 앞으로 겹친다. 자식 크기만 0에서 자른다. Rocks는 남은 공간을 0에서 잘랐다. | `SGridPanel.cpp` 185–215행(`CalculateStretchedCellSizes`), `LayoutUtils.h` 653·656행(`AlignChild`) | `Grid::ArrangeTracks` |
| UP1b | Grid 끝 경계 번호의 비중: UE 칸 배열은 끝 번호 + 1칸이고, 마지막(끝 경계) 칸의 비중도 비중 합에 넣어 몫을 나눈 뒤 부분합에서 버린다. 그래서 칸 수와 같은 번호에 준 비중은 보이지 않는 빈 칸처럼 공간을 가져간다. Rocks는 칸 수 미만 번호만 셌다(리뷰가 찾음, 장면 GridFillEnd). | `SGridPanel.cpp` 410행(`+ 1`), 185–215행, 361행(`ComputePartialSums`) | `Grid::ArrangeTracks` |
| UP1c | Wrap 줄 정렬: Rocks에 없었다(처음 덤프에서 기능 없음으로 나옴). | `SWrapBox.cpp` 374–425행(`OnArrangeChildren`) | `WrapStack::SetLineAlignment`, 47.3.1절 |
| UP1c | Wrap 오른쪽→왼쪽: UE는 slot 자리를 줄 길이 한도로 뒤집고 slot 안 정렬·padding은 뒤집지 않는다. Rocks는 slot 자리를 그대로 두고 slot 안 정렬만 뒤집었다. | `SWrapBox.cpp` 337–340행(`FinalizeLine`), 414–415행(흐름 방향 없는 `AlignChild`) | `WrapStack::Arrange`·`SlotFlowDirection`, 47.3.2절 |
| UP1c | Fit 가로·세로 맞춤의 원하는 크기: UE는 맞추지 않는 축에 지난 그리기 영역에서 계산한 배율을 곱한다. Rocks는 자식 원하는 크기 그대로였다. | `SScaleBox.cpp` 378–421행(`ComputeDesiredSize`) | `FitBox::ComputeDesiredSize`·`Arrange`(배율이 바뀌면 다시 측정) |
| UP1c | Fit 배율 무시(`IgnoreInheritedScale`): Rocks에 없었다(처음 덤프에서 기능 없음으로 나옴). | `SScaleBox.cpp` 119–125행(`CustomPrepass`) | `FitBox::SetIgnoreInheritedScale` |
| UP1c | Fit 축별 Fill 정렬: Rocks에 없었다(47.3.1절에서 미리 정함). | `SScaleBox.cpp` 269–279행 | `FitBox::SetAlignment(StackAlignment, StackAlignment)` |
| UP1c 리뷰 | Fit 사용자 배율의 방향 제한: UE는 사용자 배율에 방향 제한을 쓰지 않는다. Rocks는 `ShrinkOnly`·`GrowOnly`로 사용자 배율을 잘랐다(장면 FitUserIgnoresDirection). | `SScaleBox.cpp` 169–173행(`ComputeContentScale`) | `FitBox::DesiredFactor`·`Arrange` |
| UP2a | capture 중 들어옴·나감: UE는 captor 경로(captor와 조상)에 든 위젯에만 보낸다. Rocks는 커서 아래 경로 전체에 보냈다(장면 CaptureOutside·CaptureRepress). | `SlateApplication.cpp` 5800–5832행(`RoutePointerMoveEvent`) | `Application::RoutePointerWithin`(hover 경로를 맞은 요소와 captor의 공통 조상까지로), 20.12절 |
| UP2a 리뷰 | capture를 잡는 순간의 나감: UE는 capture를 정한 응답을 처리할 때 지난 hover 경로를 잎에서 captor 앞까지 돌며 나감을 보낸다. Rocks는 다음 이동에서야 captor의 자손에 나감을 보냈다(장면 CaptureChild). | `SlateApplication.cpp` 3497–3535행(`ProcessReply`) | `Application::NarrowHoverToCaptor`(capture 저장 직후), 20.12절 |
| UP1c 리뷰 | Fit 배율 무시의 범위: UE는 `None`·`Fill`과 원하는 크기가 0인 축이 있는 경우에도 배율 1을 부모 배율로 나눈다. Rocks는 사용자 배율과 영역을 보는 방식에만 나눴다(장면 FitIgnoreInheritedModes). | `SScaleBox.cpp` 119–125행, 415–418행 | `FitBox::DesiredFactor`·`Arrange` |

차이 표 본문은 이 절 아래에 함께 둔다. 행마다 장면 칸(`·`로 나눈 장면 이름 — 이름을 감싼 backtick은 벗겨 보므로 모든 장면은 `*`나 backtick 없는 *로 쓴다)과 항목 칸(backtick으로 감싼 항목 이름)이 가리키는 (장면, 항목) 짝 전부가 `UeParityDifferences.h` 항목과 하나씩 맞아야 한다(UP4a 검사 — 47.8절). 검사는 표 바로 위 표식 줄 `<!-- ue-ui-parity-differences -->`로 차이 표를 찾는다(이 절에는 위의 고친 차이 표도 있다).

<!-- ue-ui-parity-differences -->
| 장면 | 항목 | UE | Rocks | 사유·근거 |
|---|---|---|---|---|
| CanvasStretchShort | `layout.wide`·`layout.tall`·`layout.point` | `60 10 -20 10 1`·`10 30 10 -10 1`·`75 5 -10 8 1` | `60 10 0 10 1`·`10 30 10 0 1`·`75 5 0 8 1` | 의도한 차이: UE `SConstraintCanvas`는 늘어나는 축 여백이 공간보다 크거나 점 축의 offset 크기가 음수면 음수 크기를 자식에게 그대로 준다(`SConstraintCanvas.cpp` 262–281행). Rocks `Geometry` 크기는 0 이상이 계약이라(패널 `Arrange`와 `PaintList` 그리기가 음수 크기를 실패로 본다) 0에서 자른다. 위치는 같고 그 마디 자신은 둘 다 그리기와 hit test가 없다. 자손 배치는 다를 수 있다 — UE에서는 자손이 음수 칸 기준으로 놓인다(가운데 정렬이면 칸 / 2, 부모 크기로 자르지 않는 자손은 보이는 자리도 달라질 수 있다). |
| GridFillShort | `layout.across` | `110 0 0 40 1` | `120 0 0 40 1` | 의도한 차이: 공간이 모자란 비중 칸은 양쪽 모두 음수 폭이다. UE `AlignChild`는 그 안의 가운데·끝 정렬 자식을 음수 칸 기준으로 놓는다(`LayoutUtils.h` 657·663행 — 가운데 = 칸 / 2). Rocks는 자식에게 주는 칸 크기를 0에서 자른 뒤 정렬해 칸 시작에 놓는다. 자식 크기는 둘 다 0이라 그리기·hit test 차이는 없다. |
| TunnelBubble·PreviewStops | `focus.focus.0`·`focus.keyDown.0`·`focus.keyUp.0` | `inner Pointer` | `inner Direct` | 의도한 차이: 누름으로 초점을 받은 요소에 다시 직접 설정하면 Rocks는 원인을 바꾸고(외곽선은 마지막 입력을 따름 — 9장 UW4f1), UE `SetUserFocus`는 같은 위젯이면 아무것도 바꾸지 않는다(`SlateApplication.cpp` 3026–3032행, 20.12절). |
| MenuInsidePress | `focus.down.0`·`focus.up.0` | `menuContent Direct` | `menuContent Pointer` | 위와 같은 원인의 반대 방향: 직접 초점을 받은 메뉴 내용을 누르면 Rocks는 원인을 누름으로 바꾼다. |
| MenuOpenUnfocused | `menu.down`·`menu.up` | `menu` | `none` | 의도한 차이: UE 메뉴는 메뉴 내용이 초점을 잃을 때만 닫혀(`MenuStack.cpp` 165–171·752–790행) 초점 없이 연 메뉴는 바깥 누름에도 열린 채 남는다. Rocks는 누른 자리로 닫는다(20.15절). |
| TabNested | `records.back3`·`records.back3Up`·`records.shiftUp`, `focus.back3.0`·`focus.back3Up.0`·`focus.shiftUp.0` | 첫 자식 `x`에서 Shift+Tab이 움직이지 않는다 | 초점 받는 부모 `group`으로 간다 | 의도한 차이: UE `ToNextFocusedPath`의 `MoveFocus`는 초점 경로 마디의 형제만 찾고 조상 자신에는 가지 않는다(`WidgetPath.cpp` 441–474행). 그래서 Tab은 부모 → 자식으로 들어가지만 Shift+Tab은 그 부모로 돌아가지 못한다. Rocks Shift+Tab은 Tab 순서(앞 순회)의 정확한 역순이다. |
| RuleCustomBoundary | `records.tab`·`records.tabUp`, `focus.tab.0`·`focus.tabUp.0` | Tab이 경계를 넘어 다음 마디 `out`으로 간다(위임을 부르지 않음) | 경계에서 위임이 돌려준 `far`로 간다 | 의도한 차이: UE `ToNextFocusedPath`는 Next·Previous에서 Stop·Wrap만 보고 CustomBoundary를 Escape처럼 지나간다(`WidgetPath.cpp` 451–471행). 방향키에서는 경계에서 위임을 부른다(같은 장면 `edge` 단계는 양쪽이 같다). Rocks는 `FNavigationReply::CustomBoundary` 설명(`NavigationReply.h` 83행 — 경계에 닿으면 위임을 부른다)대로 Tab에도 같은 규칙을 쓴다. |
| WindowFocusShiftTab | `records.back`·`records.backUp`·`records.shiftUp`, `focus.back.0`·`focus.backUp.0`·`focus.shiftUp.0` | 창 초점에서 Shift+Tab이 움직이지 않는다 | 마지막 마디 `b`로 간다 | 의도한 차이: UE는 잎(창)에서 Previous면 `MoveFocus`가 false라 창에 머문다(`WidgetPath.cpp` 172–181행). Rocks Shift+Tab은 Tab의 역이다(20.7절 — TabNested와 같은 결정). Tab은 양쪽 모두 첫 마디로 간다(WindowFocusTab). |
| WindowFocusFromElement | `records.press`·`records.tab`·`records.tabUp`, `focus.press.0`·`focus.release.0`·`focus.tab.0`·`focus.tabUp.0` | 빈 곳을 누르면 `b`가 초점을 잃고 창이 가진다. 그 뒤 Tab은 첫 마디 `a`로 | `b`가 초점을 쥐고(원인 Pointer) Tab은 `b` 다음으로 | 의도한 차이: 편집 중인 값의 확정을 피하려고 요소 초점을 쥐고 외곽선만 끈다(9장 UW4f1, 20.7절). |
| FocusDisabledDirect | `records.focus`, `focus.focus.0` | 비활성 `b`가 직접 초점을 받는다 | 거절해 초점이 없다 | 의도한 차이: UE `SetUserFocus`는 활성을 보지 않는다. Rocks `SetFocus`는 비활성 하위 트리를 거절하고, 이미 쥔 초점만 비활성이 되어도 남긴다(20.5절). |
| RuleCustom | `records.toPlain`·`records.toPlainUp`, `focus.toPlain.0`·`focus.toPlainUp.0` | 위임이 돌려준 초점 받지 않는 `plain`에 `SetUserFocus`를 불러 초점이 창으로 떨어진다(`window Navigation`) | 옮기지 않아 `g1`이 초점을 쥔다 | 의도한 차이: UE Custom은 위임 결과를 검사 없이 목적지로 쓴다(`SlateApplication.cpp` 6534–6548·6646–6650행). Rocks 탐색은 초점 받는 대상으로만 옮긴다(Explicit과 같다 — 20.7절). |
| CaptureOutside | `capture.upB.0`·`capture.moveAfter.0`, `records.moveAfter` | `a`, `a:PointerMove/Bubble/Handled` | `none`, `b:PointerEnter/Direct/None, b:PointerMove/Bubble/Handled` | 의도한 차이: Rocks capture는 잡은 버튼의 뗌에서 풀린다. UE는 `ReleaseMouseCapture` 응답까지 쥔다(20.12절). |
| CaptureRepress | `capture.upLeft.0` | `a` | `none` | 위와 같음. |
| DisabledPath | `records.focusChild`·`records.keyDown`·`records.keyUp`, `focus.focusChild.0`·`focus.keyDown.0`·`focus.keyUp.0` | 비활성 부모 아래 `offChild`가 초점(`Direct`)과 키를 받는다 | 초점 거절(`none None`), 키 기록 없음 | 의도한 차이: Rocks는 비활성 하위 트리에 초점을 주지 않는다. UE `SetUserFocus`는 활성을 보지 않는다(20.5절). 앞 누름으로 Rocks도 창 초점이라 Rocks 초점 값은 `window Pointer`다(UP3b). |
| PreprocessorMove | `records.down` | 들어옴 없이 누름 | 누름 앞에 `a`·`root` 들어옴 | 의도한 차이: Rocks는 이동 없이 온 누름에서도 hover를 갱신한다. UE는 다음 프레임 합성 이동에서 갱신한다(47.3절, 20.12절). 전처리기가 이동을 삼켜서 드러난다. |
| FrameUnchanged | `records.frame` | `a` 이동 | 없음 | 의도한 차이: UE는 깨어 있는 프레임마다 합성 이동을 보낸다. Rocks는 hit grid나 그리기 판이 바뀐 때만 보낸다. 아무것도 바뀌지 않은 프레임에서 빠지는 것은 중복 이동뿐이다(20.14절). |
| DisableHolder | `records.moveWhile`·`records.up`, `capture.disable.0`·`capture.keyDown.0`·`capture.keyUp.0`·`capture.moveWhile.0` | 비활성이 된 `a`가 capture를 쥐고 이동·뗌을 받는다 | capture가 풀려 이동·뗌은 `root`로 간다 | 의도한 차이: Rocks는 비활성 하위 트리를 포인터에서 막아 쥐고 있던 capture를 놓는다(20.5절). 초점은 UP3b부터 양쪽 모두 쥔다(키는 `a`를 건너뛰어 `root`가 받는다). |
| CaptureReleaseOver | `records.moveAfter` | `a` 나감, `b` 들어옴·이동 | `b` 들어옴·이동 | 의도한 차이: UE는 capture 중 커서가 captor를 떠날 때 나감을 보내고, 풀린 뒤 첫 이동에서 같은 captor에 나감을 또 보낸다. Rocks는 들어옴·나감을 늘 짝지어 보낸다(20.12절). |
| FrameDuringCapture | `records.frameAfter` | `a` 나감, `cover` 들어옴·이동 | `cover` 들어옴·이동 | CaptureReleaseOver와 같은 원인: capture가 풀린 뒤의 합성 이동에서 UE는 이미 나감을 받은 captor `a`에 나감을 또 보낸다(20.12절, 20.14절). |
| DisableHolder | `records.frame` | `a` 이동 | `a` 들어옴·이동 | CaptureReleaseOver와 같은 원인: capture 중 나감을 받은 `a` 위로 돌아온 뒤 UE는 들어옴 없이 이동만 보낸다(`SlateUser.cpp` 299–303행 — 20.12절). Rocks hover 경로에는 들어옴을 받은 요소만 있어 들어옴을 먼저 보낸다. |
| FocusNonFocusable | `records.focusLeaf`·`records.keyDown`·`records.keyUp`, `focus.focusLeaf.0`·`focus.keyDown.0`·`focus.keyUp.0` | 초점 가능한 조상 `root`가 초점(`Direct`)과 키를 받는다 | 초점 거절(`none None`), 키 기록 없음 | 의도한 차이: UE `SetUserFocus`는 잎에서 루트로 올라가 처음 만나는 초점 가능한 위젯에 준다(`SlateApplication.cpp` 3017–3037행). Rocks는 다른 요소에 조용히 주지 않고 `InvalidArgument`로 거절한다(20.12절). |
| VWrapRightToLeft | `layout.a`·`layout.b` | `20 0 30 30 1`·`0 0 20 30 1` | `170 0 30 30 1`·`150 0 20 30 1` | 의도한 차이: UE `FinalizeLine`은 오른쪽→왼쪽에서 세로 Wrap도 `x = PreferredSize - x - 폭`으로 뒤집는데, 세로 Wrap의 `PreferredSize`는 높이 한도다(`SWrapBox.cpp` 337–340행). 높이로 가로 자리를 뒤집는 것은 UE 결함으로 보고, Rocks는 세로 Wrap의 열을 자기 폭으로 뒤집는다(47.3.2절). |

장면으로 덤프하지 않는 의도한 차이(단계로 만들 수 없음):

- **꼭짓점 픽셀 맞춤**(52장 — 그리기 정점이라 덤프 기하에 드러나지 않음): (1) 벡터 래스터 상자는 축 정렬이면 왼쪽 위만 맞추고 크기를 래스터 화소 크기(`PaintBox::snapSize`)로 둔다 — UE는 꼭짓점마다 맞춰 폭이 래스터와 1px 다를 수 있다(52.2절 4). (2) 흐림·유리·배경 복사(CopyBackdrop) 합성 상자는 맞추지 않는다 — UE에 없는 요소다. (3) 점별 색 AA 선도 맞추지 않는다 — UE는 점별 색 `MakeLines`만 AA여도 맞춘다(`DrawElementTypes.cpp` 712–714행). (4) 기록 일부의 맞춤은 RAII `PaintList::PixelSnappingScope`로 바꾼다 — UE `PushPixelSnappingMethod`·`Pop`과 같은 뜻이고 짝을 보장한다. (5) 벡터 입력 칸 축 막대와 글자 사이 5(UE 3 — 사용자 확인, 52.4절). (6) 비AA 실선은 두께와 관계없이 중심선 점을 맞춘 뒤 정수 픽셀 폭(두께 × 배율 반올림, 최소 1 — 홀수 폭은 픽셀 가운데 중심)으로 넓힌다 — UE는 두께 1이면 하드웨어 LineList(늘 1px), 그 밖의 두께는 사각형 꼭짓점을 맞춰 얇은 대각선이 폭 0으로 접힐 수 있고, UE 두께는 화면 픽셀이다(`ElementBatcher.cpp` `AddLineElements`, 52.2절 3). 두께 1 선은 배율과 관계없이 1px이라 UE LineList와 같은 결과다.

- **Grid slot을 뺀 뒤의 칸 수**: UE `SGridPanel::RemoveSlot`은 칸 배열을 줄이지 않는다(`ClearChildren`만 비운다 — `SGridPanel.cpp` 77–87행). 그래서 맨 끝 칸의 자식을 빼도 그 칸이 남고, 비중이 있으면 공간을 계속 받는다. Rocks는 지금 slot들로 칸 수를 다시 센다. 지난 slot이 배치에 남는 것은 UE 구현의 부작용으로 보고 따르지 않는다.

### 47.7 장면 범위

8장 장면 구성을 그대로 따른다. 덤프할 수 없는 항목은 이유와 함께 남긴다.

- **UV1 레이아웃:**
  - 가로·세로 stack의 Auto·Fill·FillContent·최소·최대·축소(공간 부족) 조합.
  - 흐름 방향 반전(오른쪽→왼쪽).
  - AnchorCanvas의 anchor(점·늘어남)·offset·정렬·자동 크기.
  - Grid span과 layer.
  - WrapStack의 새 줄 강제·채움 임계값.
  - FitBox 방식 전부.
  - ScaleLayer.
  - 창 DPI 1.0·1.5·2.0, 앱 배율, 장면 중 DPI 바꿈(`setDpi` 단계).
- **UV3 입력 라우팅:**
  - preview tunnel·bubble.
  - capture(누름에서 잡고 밖에서 뗌, capture 중 다시 누름, captor 자식 위에서 누름, 뗌 응답의 풀기·다시 잡기).
  - 초점 받을 수 없는 요소에 초점 설정.
  - 장면 중 보이기·활성 바꿈과 합성 커서 이동(UP2b).
  - 보이기 5종.
  - 겹친 Overlay layer.
  - 비활성 Element 경로 자름.
  - 전처리기 처리·미처리(Rocks `Application::AddInputPreprocessor` — 44장).
  - 팝업 바깥 클릭: UE 같은 창 메뉴가 화면 없는 실행에서 열린다(47.3.4절). UP2c 장면: 초점을 넣어 연 메뉴의 바깥 초점 가능 마디 누름(아래 마디가 누름·hover를 받고 메뉴가 닫힘), 메뉴 안 누름(열린 채), 초점 받지 않는 빈 곳 누름, 초점 없이 연 메뉴의 바깥 누름(MenuOpenUnfocused — 20.15절 의도한 차이).
  - 넣지 않는 항목은 다음 둘이다. 둘 다 소스 근거 기준값을 유지한다.
    - modal 창: Rocks에 기능이 없다(20.12절).
    - IME 조합 중 게임 전처리기: UE 화면 없는 실행에서 IME 조합 상태를 만들 수 없다.
- **UV4 focus·navigation:**
  - tab 순서(Shift+Tab 포함).
  - bubble 중 navigation 변환(처리하지 않은 방향키가 navigation이 됨).
  - 기하 navigation(엇갈린 배치).
  - 규칙 6종(Escape·Stop·Wrap·Explicit·Custom·CustomBoundary).
  - 사용자 2명.
  - 비활성·접힌 Element 건너뜀.

### 47.8 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UP0 | 도구 뼈대: 덤프 하위 명령(판 확인·정규화·복사·빌드·실행·수집), 생성기와 policy 검사(해시·byte 비교), UE 프로젝트·builder·`SParityProbe`, Rocks builder·`ParityProbe`·차이 표 틀. 장면은 둘이다: 47.1절 stack, 그리고 `Process*` 경로로 누름·뗌 한 번. | 덤프 → 생성 → Rocks 시험 통과까지 한 번에 돈다. 장면을 고치고 덤프하지 않으면 policy가 실패한다. `ProcessMouseButtonDownEvent`가 화면 없는 실행에서 장면 창을 찾는다. |
| UP1a | 속성 대응 표(47.3.1절), 기하 배치 걸음·접힘 규칙, 양쪽 DPI 장면, 모든 마디 `visibility`, `Box`·`Overlay`·stack slot 속성 전부(정렬·padding·흐름 방향·FillContent 축소). 장면: stack 조합(공간 남음·모자람·최소·최대·오른쪽→왼쪽·접힌 자식), Box, Overlay, 창 DPI 1.5·2.0. | 레이아웃 시험 통과 또는 차이 처리(47.6절) |
| UP1b | `Canvas`·`Grid` 장면(anchor 점·늘어남, offset·정렬·자동 크기·zOrder, span·layer·채움 비중·nudge) | 같음 |
| UP1c | `Wrap`·`VWrap`·`Fit`·`Scale` 장면(새 줄 강제·채움 임계값·빈 자리 채움·줄 정렬·오른쪽→왼쪽, stretch 방식·방향 전부(`ScaleBySafeZone` 제외 — 47.3.1절)·정렬·배율 무시, 배율) | 같음. UV1 장면 전부(47.7절)가 들어갔다. 리뷰 반영으로 마지막이 아닌 빈 자리 채움, 접힌 자식(줄 처음·채움 뒤·세로 Wrap), 세로 Wrap 할당 크기·채움, 오른쪽→왼쪽과 줄 정렬, 방향 제한이 통과하는 맞춤·가로·세로 맞춤·덮기, 방향 제한을 받지 않는 사용자 배율, `None`·`Fill`·원하는 크기 0의 배율 무시 장면을 더했다. |
| UP2a | 모든 마디 `enabled`, `preprocessor` 단계. 장면: preview tunnel·bubble, capture(누름에서 잡고 밖에서 뗌, capture 중 다시 누름), 보이기 5종, 겹친 Overlay layer, 비활성 경로, 전처리기 처리·미처리(포인터·키) | 라우팅 시험 통과 또는 차이 처리 |
| UP2b | `setVisibility`·`setEnabled`·`frame` 단계와 Rocks 합성 커서 이동(47.3.3절, 20.14절). 장면: 가만한 커서 아래에서 보이기·활성 바뀜(들어옴·나감), capture 중 합성 이동, 바뀌지 않은 프레임(FrameUnchanged — 의도한 차이), 초점·capture를 가진 요소의 비활성 | 같음 |
| UP2c | 팝업 바깥 클릭: `Menu` 마디·`openMenu` 단계·상태 줄 `menu`(47.3.4절), Rocks 메뉴 바깥 누름을 UE 순서로(20.15절 — 누름 관찰자는 라우팅 뒤·소비 없음, 메뉴 층은 hit되지 않음, anchor는 누를 때 활성), 장면 넷(47.7절) | 같음. UV3 장면 전부가 들어갔다 |
| UP3a | 장면 정의(47.3.5절 — Probe `navigation`·`keyNavigation`, 보조 키 단계, `Navigation` 줄, `focus` 단계 검사). 장면: tab 순서(Shift+Tab, 끝에서), 초점 가능한 부모와 자식의 tab 순서, bubble 중 navigation 변환(초점 가능한 조상이 바꿈), 기하 navigation(엇갈린 배치 네 방향), 규칙 6종(방향과 Next) | 초점 시험 통과 또는 차이 처리 |
| UP3b | Rocks 창 초점과 창 단계 navigation(20.7절), 비활성이 된 초점 보유자(20.5절). 장면: 빈 곳 누름 뒤 Tab·Shift+Tab·방향키, 초점 조상 없이 변환하지 않는 초점 위젯(창이 바꿈), 누르면 스스로 비활성이 되는 초점 위젯 뒤 Tab·조상 키, 사용자 2명, 비활성·접힌 마디 건너뜀 | 같음. UV4 장면 전부가 들어갔다 |
| UP4a | 차이 표 대조 검사(`UeUiParityDifferenceTable` — policy 규칙 `ue-ui-parity-differences`), 빠진 행 채움 | 헤더 항목과 47.6절 표의 짝이 같다. 도구 자체 시험의 양성·음성 통과 |
| UP4b | UV2 RenderTransform 무효화 결정과 시험(20.12절) | 결정이 20.12절에 있고 시험 통과 |
| UP4c | 20.12절 남은 항목·10장 UR9 정리, UT1 판정 기록(9.1절), UV6 CPU 빈자리 단계 설계(48장) | 남은 차이가 모두 의도한 차이·기능 없음이고 근거 절이 있다. UV1–UV4, UV6 CPU 판정을 9.1절에 적는다. |

순서는 UP0 → UP1a → UP1b → UP1c → UP2a → UP2b → UP2c → UP3a → UP3b → UP4a → UP4b → UP4c다. 단계마다 리뷰어 하나가 확인한다.

**UP4 상세.**
- **UP4a 차이 표 대조.** `Rocks.Tooling.Checks`의 `UeUiParityDifferenceTable.Check(root)`가 `UeParityDifferences.h`의 `ParityDifference` 항목(장면, 항목)과 47.6절 장면 표의 짝을 맞춘다. policy가 `UeUiParityTables.Check` 뒤에 부른다.
  - 헤더는 `KnownDifferenceTable` 본문의 `{"장면", "항목",` 항목을 줄을 넘어서도 읽는다(clang-format이 나눈 항목). 값 문자열·사유는 보지 않는다. 본문에서 `{`로 시작하지만 항목으로 읽지 못한 줄(이어 붙인 문자열 등)은 실패다 — 조용히 빠지지 않는다.
  - 표는 `### 47.6` 제목부터 다음 `### ` 제목 앞까지에 있는 표식 줄 `<!-- ue-ui-parity-differences -->` 바로 아래 머리 줄(다음 줄이 구분 행) 다음부터 표가 끝날 때까지의 행이다. 표식 줄은 문서 전체에 하나여야 하고 47.6절 안이어야 한다. 표식이 없는 표(고친 차이 표 등)는 보지 않는다. 머리글 문구로 찾지 않는 것은 검사 소스에 한국어 문자열을 두지 않기 위해서다(source-literal-english). 47장을 장별 폴더로 나누면(500줄 기준) 검사의 문서 경로와 47.6절 찾기 규칙을 함께 고친다.
  - 행의 짝은 장면 칸 이름 × 항목 칸 이름 전부다. 이름 사이 구분은 장면 `·`, 항목 backtick이다.
  - 위반: 헤더 항목에 맞는 행이 없음(헤더 줄을 가리킴), 행의 짝에 맞는 항목이 없음(문서 줄), 같은 짝이 헤더나 표에 두 번 나옴. 메시지는 영어다.
  - 이번에 빠진 행을 채운다: FrameDuringCapture `records.frameAfter`, DisableHolder `records.frame`(풀린 뒤 captor 두 번째 나감 — CaptureReleaseOver와 같은 원인).
  - 시험: `Rocks.ToolTests` 자체 시험에 맞는 표(통과)와 빠진 행·남는 행·중복 짝·여러 장면 행(실패 줄 번호)을 넣는다.
- **UP4b RenderTransform.** UE는 RenderTransform을 바꾸면 그 위젯에 `Layout | RenderTransform`을 걸고(`SWidget.cpp` 191행), fast path가 원하는 크기와 상관없이 부모에 Layout을 건다(`WidgetProxy.cpp` 164행 — 자식 기하는 부모의 ArrangeChildren으로만 다시 얻는다). Rocks는 원하는 크기를 다시 재지 않고 배치만 다시 한다(`Element::InvalidateArrangement` — 조상 사슬이 다시 배치하고, 할당이 같은 형제는 건너뛰며, 그 요소는 새 render 변환으로 기하를 다시 만든다). render 변환은 원하는 크기를 바꾸지 않으므로 결과 기하는 같고, 원하는 크기 재계산만 빠진다(의도한 차이 — 처리 횟수만 다르다). 시험 `UiFramework_ParityRenderTransformRearrangesWithoutMeasure`: 어느 요소도 원하는 크기를 다시 재지 않고, 형제는 다시 배치하지 않으며, 그 요소의 기하·hit·그리기는 새 변환을 따른다.
- **UP4c 판정.** 20.12절 남은 항목을 덤프·결정으로 닫고, 10장 UR9를 해소로 적고, 9.1절에 UV별 판정(근거 시험·덤프 장면, 빈자리)을 적는다. UV6 CPU에 빈자리(clip 방식 5종 중 3종, 지연 그리기)가 있으면 그 단계를 48장에 스펙으로 쓰고, UT1 판정은 그 단계 뒤에 끝낸다.
