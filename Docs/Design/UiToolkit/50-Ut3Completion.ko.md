## 50. UT3 판정과 예산 측정(UB)

- 상태: 개정 14(2026-12-16) — UB3d 최종 측정 끝, UT3 완료.
  - 개정 1: 49장 UO1–UO3로 UT2가 끝난 뒤, 9장 UT3의 완료 조건과 범위를 지금 코드·시험과 맞춰 본 판정이다. 완료 조건은 에디터 규모 Element 수에서 레이아웃·그리기 예산 측정과 UV9 독·명령 부분이다. 범위는 UiFramework 표준 Element와 ToolElements 독·색 선택·메뉴 막대·툴바다. 빈자리(예산 측정)의 설계도 담았다.
  - 개정 2(26c3fffaf 리뷰 반영):
    - GPU 측정 경로: UI 렌더러가 RenderGraph에 `GpuTrace`를 넘기고 trace 파일을 TraceAnalysis로 읽는다.
    - CPU 측정 경계: 게임 lane과 렌더 lane을 따로 판정한다. slot 대기는 뺀다. vsync는 끈다.
    - 판정 표 근거를 고쳤다. UV9 명령 부분을 "부분"으로 내리고 시험 보강을 UB1에 넣었다.
    - Element 층 부분집합이라고 적었다. 실행 조건을 강제한다.
    - VirtualList는 결정적 횟수를 주 판정으로 삼는다.
  - 개정 3(UB1 구현, e0106e951 리뷰 반영):
    - GPU 판정 값은 pass 구간 합(바쁜 시간)이다. 프레임 시작~끝 간격은 pass 사이 빈틈이 들어가 참고로만 쓴다.
    - 렌더 lane UI CPU에서 장치 제출·present를 뺀다. 뺀 값(실행 잔여)은 따로 보고한다(UE `PresentWindow_RenderThread`처럼).
    - timestamp 칸 수(4)와 pass 수를 UB2가 장면마다 확인한다.
    - 보이는 Element 정의를 "자기 그리기를 낸 Element"로 고치고, 세는 hook(`PaintList::PaintingElements`)과 따로 기록하는 셈을 적었다.
    - `VirtualList`에 잰 높이 목록을 더했다. 구현에서 찾은 O(N) 경로를 UB3 후보로 적었다.
    - 구현 결정: 잠금 확인은 PlatformWindow, vsync는 창 표면 기본값, 드라이버 버전은 기록에 손으로 적는다, UE 기준값은 Insights 내보내기로 잰다.
  - 개정 4(UB2 설계 보강 — 구현 앞):
    - trace 집계(렌더 lane CPU·GPU 프레임)를 Developer 모듈 `UiBudgetAnalysis`로 옮긴다. 입력이 TraceModel 배열이라 EngineTests가 배열을 지어 시험한다.
    - 측정 프레임은 lane 프레임 번호 범위로 맞춘다(`LaneUiRenderer::LastFrameNumber`). GPU 완료는 `WaitFramesIdle`로 기다린다. 측정 실행의 장부는 debug marker를 끈다.
  - 개정 5(39ab9dfea 리뷰 반영 — UB2와 함께):
    - 실행 잔여를 장치 제출·획득 구간(RenderGraph `GraphSubmit`·`GraphAcquire`)의 합으로 바꾼다. 그래프 compile·업로드·자원 준비·정리는 렌더 lane UI CPU에 든다. `UiLaneBuild` 합을 따로 낸다(UE `Slate::DrawWindow_RenderThread` 대응).
    - `Game`의 모델 갱신 시간(`ModelUpdate`)을 게임 lane UI CPU에 넣는다.
    - 보이는 Element 정의에 빠지는 경우(지역 cache 아래·overlay 단계)를 적고, 이름을 "그리기를 낸 Element 수"로 맞춘다. hook 시험을 더한다.
    - `VirtualList`는 경우마다 스크롤이 실제로 줄을 다시 썼는지 본다. 행 글은 고정 폭이다.
    - timestamp 칸: K는 장치 기록 수다. 해결안(lane slot 1)을 지운다.
    - GPU 완료 순서: `WaitFramesIdle` 뒤 marker를 한 번 더 기다린다(통지는 lane이 inbox를 처리할 때 나온다).
    - 잠금 확인을 경우마다 한다. `drawnWindows`는 다시 그린 창만 센다.
  - 개정 6(69530cf28 리뷰 반영):
    - 게임 lane UI CPU는 프레임마다 단계 합과 갱신 시간을 먼저 더한 뒤 백분위를 낸다(백분위 계산이 배열을 정렬하므로 짝이 깨지지 않게).
    - 측정 장부는 clock calibration을 세션 첫 프레임에서 한 번만 한다(측정 중 GPU idle 대기가 렌더 lane UI에 들지 않게).
    - 측정 시작 전에도 GPU 완료를 기다려 통지를 넘긴 뒤 장부 기준값을 읽는다(데움 프레임의 무효가 측정 경우에 붙지 않게). 측정은 GPU가 빈 상태에서 시작한다.
    - 병렬 기록 때의 UI 값, 통지 소비의 게임 스레드 일을 적었다. 시험: 한 lane 프레임 대상 둘, Thread lane의 완료 대기 순서.
  - UB1 코드·시험이 들어갔다. 측정은 50.5절.
  - 개정 7(첫 실측, 2026-12-16): 첫 실측에서 찾은 문제를 고치고 세 장면 측정을 50.5절에 적었다.
    - 표본 칸: 실행기가 `FrameSamples`를 데움 전에 창 집합에 달고 칸은 데움 뒤에 잡아, 데움 프레임마다 CapacityExceeded Error가 났다. 장면 시작 때 칸을 잡고 측정 직전에 `FrameSamples::Clear`(행만 버림 — 할당 없음)로 데움 행을 비운다.
    - 창 테두리: 직접 그린 테두리(`WindowFrame::Custom`)로 바꿨다(50.2절 "실행 조건" 창). 모니터 구성이 1920×1200 두 대와 세로 한 대로 바뀌어, OS 테두리 창은 client가 1904×1080이 되었다.
    - `ProgressBar` 원하는 크기: Frame 기본(여백+내용)이라 내용 없는 막대가 세로 쌓기에서 높이 0을 받아 그리지 않았다. 그래서 `Game`의 그리기 Element가 500이 아니라 400이었다. UE `SProgressBar::ComputeDesiredSize`(`SProgressBar.cpp` 518–521행)처럼 스타일 marquee 이미지 크기(`ProgressBarStyle::marqueeImageSize`, 기본 20×12 — `StarshipCoreStyle.cpp` 566행)를 바닥으로 둔다. `desiredSize`로 정한 축은 바닥 없이 그 값이다(Sandbox 4 px·Strata 8·3 px 막대 — fb0618532 리뷰 H1). 시험 `UiFramework_ProgressBarDesiredSizeIsAtLeastMarqueeImage`.
    - `Editor`·`MeasuredList`가 목표를 넘었다. UB3에서 원인을 고친다(50.5절).
    - UE 5.8 기준값을 쟀다(50.5절). 실행 인자에 trace 채널 `region`을 더했다(영역 표시가 이 채널이다). 배경 절전은 끄지 않았다. 그래서 프레임 전체 시간은 쓰지 않고 Slate 구간만 프레임마다 합한다(50.2절 "UE 기준값").
    - 첫 실측 동안 다른 세션의 빌드가 CPU를 거의 다 써서 시간 값은 잠정이다. 판정 측정은 모든 세션의 빌드를 멈추고 한다(50.2절 "기계 부하").
  - 개정 8(UB3 설계 — 구현 앞): 50.6절. Output Log 새 줄 증분(sink `ReadSince`, 목록 `RefreshItems`), 잰 높이 목록 위치 누적 트리, 실행기 CPU 부하 확인, 최종 측정 절차. 50.3절 UB3 행을 UB3a–UB3d로 나눴다.
  - 개정 9(3c138d783 리뷰 반영 + UB3a 구현): `RefreshItems`가 번호로 쥔 상태를 키로 이어 가고 누름 기록·맨 위 항목 자리를 지킨다, 가상 함수·`TreeView` 재정의·배치 중 미룸, `ReadSince` 결과·빈 sink 정의, 줄 상한 경고는 새 항목만, UB3b 할당 수 출처·시험 격자, UB3c 바쁜 시간 식·구간 최대·시간 헤더, UE 근거 나눔.
  - 개정 10(f15471100 리뷰 반영 + UB3b 구현): `ReadSince` 덧붙이기는 두 배 성장(정확한 크기 재할당이 tick마다 전체를 옮겼다), 배치 전 입력도 붙은 행의 키로 번호를 낸다, `SelectRange` 범위 검사, 맨 위 항목 찾기 범위, `Editor` 장면 덧붙이기 판정, UB3b 위치 누적 트리·잰 높이 표 성장 수(`heightCacheGrowths`)를 뺀 할당 비교(결정).
  - 개정 11(924e5a053 리뷰 반영 + UB3c 구현): 잰 높이 배치의 높이는 키로 찾는다, 잰 높이 표 상한 없음·할당 근거 정정, UB3c 결과 enum·250 ms 구간·데움 프레임 사전 확인·Busy 거절, 시험(잰 높이 `RefreshItems`, 배치 중 원본 축소, `TreeView` `RefreshItems`, 끝 경계).
  - 개정 12(9070974a9·796ec309f 리뷰 반영): 부하 표본 규칙을 UiBudgetAnalysis 누적기 `BudgetCpuLoadWatch`로 옮겨 주입 값으로 시험, 데움은 장면 120프레임 뒤 1초가 될 때까지 장면 갱신 없는 빈 프레임(부하를 읽을 때만 — 측정 첫 프레임의 장면 상태는 시간과 무관), 결과에 구간 수·창 길이·빈 데움 프레임 수·최소 데움 길이, 프로세서 그룹이 여럿이면 Unsupported, UE 쪽 부하 창.
  - 개정 13: 측정 창 화면 정정 — 예산 host `Frame`이 기본 brush(흰 사각형)로 창 전체를 칠해 UB1부터 밝은 글자·아이콘이 보이지 않았다. host는 칠하지 않는다(`StyleBrush::None()`). `Game` 칸의 아이콘은 단추 안에 두고 단추를 칸 왼쪽에 제 크기로 둔다(그리는 Element 수는 그대로 500). 앞선 측정 수치는 다시 잰다.
  - 개정 14(UB3d 최종 측정): 모든 세션을 멈춘 구간에서 Rocks 세 장면과 UE 기준값을 다시 쟀다(50.5절). 모든 장면이 목표 안이다. `Editor` 목표를 확정하고 할당 수는 기록만 한다(결정). UE 쪽 부하 확인의 구간 최대는 프로세스별 합으로 본다(50.6절 UB3c — 어느 프로세스에도 속하지 않는 커널 시간). 50.1절 예산 측정 행을 "통과"로 고치고 9장 UT3를 완료로 적었다.
- 근거:
  - 9장 UT3 행, 8장 UV9.
  - [엔진 구현 계획](../EngineImplementationPlan.ko.md) 21.5절: 500개 visible widget·초당 100번 model update에서 UI CPU p95 ≤1 ms·GPU p95 ≤0.75 ms. virtual list 비용은 전체 item 수가 아니라 visible 수에 비례한다.
  - 19.5절 `--frame-stats`(`FrameStats` 단계).
  - UE 기준은 5.8이다(`C:\github\UnrealEngine`, 읽기만).
- 9장 UT3 행의 옛 표기 "UR3"은 10장 위험 표의 UR3(이중 작성 비용)이 아니다. 위 21.5절 예산을 가리켰다. 9장 행을 "21.5절 — 50장 UB"로 고쳤다.

### 50.1 판정(2026-12-16)

"통과"는 근거 시험이 지금 EngineTests·EditorTests·UiDemo self-test에서 통과한다는 뜻이다(2026-12-16 UO3c 뒤 실행 — UiFramework_ 679, ToolElements 256).

| 항목 | 판정 | 근거 |
|---|---|---|
| 텍스트 편집 | 통과 | `EditableText`·`EditableTextBox`·`SearchBox`·`SuggestionTextBox`·`InlineEditableText`. 시험 `EditableTextTests`(36)·`EditableTextCaretTests`·`SearchBoxTests`·ToolElements `InlineEditableTextTests`. IME는 49.3절 UO2b |
| 목록·트리 가상화 | 통과(비용 비례는 50.2절) | `ListView`·`TreeView`·`TileView`·`HeaderRow`. 시험 `ListViewTests`(23 — `UiFramework_ListRecyclesVisibleRowsAndReleasesFocus`·`UiFramework_ListNavigationRealizesOnlyRequestedRowsAndKeepsSelectionByKey`)·`TreeViewKeyTests`·`EditorBasicsTests` 트리 항목·`HeaderRowTests`. 보이는 줄만 만드는지는 시험한다. 비용이 item 수와 무관한지는 재지 않았다 |
| 스크롤 | 통과 | `ScrollView`·`ScrollBar`. 시험 `ScrollBarPolicyTests`·`ScrollViewInputTests`·`TouchPanTests` |
| 콤보 | 통과 | `ComboBox`·`ComboButton`·`EditableComboBox`·`TextComboBox`·ToolElements `SearchableComboBox`. 시험 `ComboFilterTests`·`ComboStyleTests`·`SearchableComboBoxTests` |
| 숫자 입력 | 통과 | `SpinBox`·`NumericEntryBox`·`VectorInputBox`·`RotatorInputBox`·단위(`Numeric/`). 시험 `SpinBoxTests`(13)·`NumericEntryBoxTests`·`NumericFormatTests`·`NumericUnitTests`·`VectorInputBoxTests`·`RotatorInputBoxTests`·ToolElements `TransformInputTests` |
| 메뉴 | 통과 | `MenuBuilder`·`MenuPanel`·`MenuAnchor`. 시험 `MenuTests`·`MenuOutsidePressTests`·`PopupWorkAreaTests`(14) |
| tooltip | 통과 | `ToolTip`·`TextToolTip`. 시험 `ToolTipTests`(14) |
| 알림 | 통과 | `NotificationList`·`NotificationItem`. 시험 `NotificationTests`(9) |
| viewport Element | 통과 | `Effects/Viewport.h`·`ViewportSource`. 시험 UiCore `RenderContractTests`, UiRender viewport 합성(9.1절 UW6) |
| 명령 | 통과 | `Application/Commands.h`·`Menus/CommandDelegates.h`. 시험 `CommandsTests`(8 — `UiFramework_CommandsHandledKeyBlocksGlobal`·`UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers`·`UiFramework_BindingManagerSetsSlotsFindsChordsAndRoundTripsJson5`·`UiFramework_CommandsCommandKeyRunsControlShortcutOnMac`)·`KeyChordTextTests`. 바인딩 편집 UI는 ToolElements `ToolElements_CommandBindingTable*`(6) |
| 독 배치와 저장 | 통과 | ToolElements `DockManager`. 시험 `DockManagerTests`(11 — `ToolElements_DockTransferAndRestorePreserveOpenTabs`·`ToolElements_DockRestoreSkipsUnknownTabs`·`ToolElements_DockRestoreKeepsLayoutWhenNoTabRemains`, 형식·배치 버전 거절)·`DockClosedPlaceTests` |
| 색 선택 | 통과 | ToolElements `ColorPicker`·`ColorWheel`·`ColorSpectrum`·`ColorThemeBar`·`EyeDropperButton`. 시험 `ColorPickerTests`·`ColorAreaTests`·`ColorSliderTests`·`ColorThemeBarTests`·`ColorThemeStoreTests`·`ColorPaletteComboTests`·`EyeDropperButtonTests` |
| 메뉴 막대·툴바 | 통과 | ToolElements `MenuBar`·`ToolBar`. 시험 `MenuBarTests`(22)·`ToolBarTests`(15)·UiFramework `ToolBarFoundationTests` |
| UV9 독 부분(배치 저장·복원·버전 올림) | 통과 | 위 독 시험. `layoutVersion`이 다르면 저장본을 버리고 기본 배치로 간다(`DockManager::RestoreLayout`). Strata 배치 파일은 시험 `LayoutFile_VersionChangedIsOverwritten`(EditorFramework `LayoutFileTests.cpp` 134행) |
| UV9 명령 부분(단축키 처리 순서·미처리 키의 전역 명령) | 통과(UB1) | `UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers`는 "focus 경로의 명령 목록이 전역보다 먼저"와 "경로가 처리하지 않은 키는 전역"을 본다. `UiFramework_CommandsHandledKeyBlocksGlobal`은 "초점 Element가 키를 처리하면 같은 키의 전역 명령이 돌지 않는다"를 본다(아래) |
| 예산 측정(21.5절) | 통과(UB3d) | `UiDemo --budget=Game`·`Editor`·`VirtualList`가 모든 목표 안이다(50.5절 최종값). 개정 13 전에는 `--frame-stats`뿐이었다(60프레임 평균 로그 — 진단용) |

**UV9 명령 처리 순서.**
- UE 5.8 `FSlateApplication::ProcessKeyDownEvent`(`SlateApplication.cpp`)의 순서:
  - focus 경로 tunnel `OnPreviewKeyDown`(5025행)
  - bubble `OnKeyDown`(5047행)
  - 아무 위젯도 처리하지 않은 키만 `UnhandledKeyDownEventHandler`(5071행). 에디터는 이 처리기를 `MainFrameActions.cpp` 97행에서 묶는다.
  - 명령 목록(`FUICommandList::ProcessCommandBindings`)은 위젯의 `OnKeyDown` 안에서 돈다(`SLevelEditor.cpp` 1971·1978행).
  - 그래서 글 상자가 Delete를 처리하면 레벨 편집기의 Delete 명령은 돌지 않는다.
- Rocks `Application::RouteKeyEvent`도 같은 순서다.
  - 경로의 Element마다 먼저 그 Element의 명령 목록을, 다음에 `OnKeyEvent`를 부른다.
  - 처리되지 않으면 부모로 간다.
  - 경로 끝까지 처리되지 않은 키만 전역 명령 목록이 받는다.
- UB1은 시험 `UiFramework_CommandsHandledKeyBlocksGlobal`을 더한다.
  - 전역 명령을 Delete에 묶는다.
  - 글 "ab"가 있는 `EditableText`에 초점을 두고 caret을 첫 글자 앞에 둔 뒤 Delete를 보낸다. 글이 "b"가 되고 전역 명령은 돌지 않는다.
  - 같은 Delete를 키를 처리하지 않는 `Button`에 초점을 두고 보내면 전역 명령이 돈다.
- UB1에서 이 시험이 통과해 행을 "통과"로 적었다.

빈자리(예산 측정)를 UB로 채우고 UV9 명령 시험을 더하면 9장 UT3를 완료로 적는다. UB3d로 두 행이 모두 통과해 9장 UT3를 완료로 적었다(개정 14).

### 50.2 예산 측정(UB)

UE는 아래 통계로 UI 비용을 본다(5.8).
- 게임 스레드:
  - `STAT_SlateTickTime` "Total Slate Tick Time"(`SlateApplication.cpp` 595행 선언, 1638행 구간 — 입력 뒤 UI tick·배치·그리기 전체)
  - `STAT_SlatePrepass` "SlatePrepass"(`SWidget.h` 57행 — 원하는 크기 계산)
  - `STAT_SlateDrawWindowTime` "Draw Window And Children Time"(`SlateApplication.cpp` 596행)
- 렌더 스레드: 구간 `Slate::DrawWindow_RenderThread`(`SlateRHIRenderer.cpp` 1235행)
- GPU: `SlateUI`(`SlateRHIRenderer.cpp` 75행)

Rocks는 같은 경계를 이렇게 잰다.
- 게임 lane: `FrameStats` 단계
- 렌더 lane: trace CPU 구간
- GPU: 렌더 lane timestamp(`GpuTrace`)

#### 실행

`UiDemo --budget=<장면>`이 장면 하나를 주 창의 내용으로 두고 정한 프레임 수를 돈 뒤 결과를 남기고 끝난다.
- 창을 띄우는 실제 경로다. `UiWindowSet` 프레임의 입력·배치·기록·paint cache·영역 지도·batch·제출을 그대로 탄다.
- 장면 갱신은 프레임 번호로 정한다(60 Hz 기준 — 실제 시계를 기다리지 않는다).
- 앞 120프레임은 데움으로 버린다(글리프·아이콘 atlas·표면 첫 생성). 다음 600프레임을 잰다. `--budget-frames=`로 바꿀 수 있다. 다른 프로세스 부하를 읽을 수 있으면(50.6절 UB3c) 데움이 1초가 될 때까지 장면 갱신 없는 빈 프레임을 더 돈다 — 장면 프레임 번호는 늘 데움 0–119, 측정 120부터다.

**실행 조건.** 아래 조건을 시작 때 확인하고, 하나라도 어기면 측정하지 않고 Error로 끝난다(종료 코드 1). 조용히 다른 조건으로 재지 않는다.
- 빌드 구성: Development다. 컴파일 정의로 확인하고, Debug·Release면 거절한다. Debug 숫자는 판정에 쓰지 않는다.
- 장치: 하드웨어 adapter다. `DeviceInfo`가 소프트웨어 장치(WARP·lavapipe)면 거절한다.
- 장치 timestamp: `GpuTrace` queue의 timing이 거짓이면(timestamp·calibration 미지원) 거절한다(UB2부터).
- 창:
  - 프로세스 DPI 인식을 켠다(`EnableHighDpiAwareness` — 지금 `Main.cpp` 474–476행은 offscreen 모드가 아닐 때만 켠다. `--budget`은 offscreen이 아니므로 켜진다).
  - 창을 둔 모니터의 배율이 1이어야 한다.
  - 작업 영역이 1920×1080 이상이어야 한다.
  - 창은 제품 주 창처럼 테두리를 직접 그린다(`WindowFrame::Custom`). 제목 막대는 client 안에 들고, 장면 영역은 그만큼 낮다. UE 에디터 주 창도 제목 막대를 client 안에 그린다. 그래서 게임 lane UI 값에 제목 막대·단추 그리기(`UiWindowSet`의 `WindowTitleBar`)가 든다 — UE 주 창의 Slate 값에도 창 장식이 든다.
    - 바깥 크기가 client와 같아, 폭 1920 작업 영역에도 1920×1080 client가 들어간다.
    - OS 테두리(`System`)면 좌우 테두리 16 px가 더해져 폭 1920 작업 영역에서 잘린다. 그러면 client가 1904×1080이 된다(개정 7 — 첫 실측에서 찾음).
    - 직접 그린 테두리를 지원하지 않는 플랫폼은 창 생성이 Unsupported로 실패하고 측정하지 않는다.
  - 창 client 크기가 1920×1080 논리 화소로 잡혔는지를 첫 측정 프레임에서 다시 본다.
- 표시: 창 표면은 vsync 없음이다(`UiWindowSurfaceDesc::vsync = false` — 기본값). `UiWindowSet`이 창 표면을 이 기본값으로 만든다(창 집합에는 따로 넣는 자리가 없어 기본값에 기댄다). present가 화면 갱신을 기다리지 않는다.
- 세션: 화면 잠금(LogonUI) 중이면 거절한다. 잠금 중에는 창 present가 막혀 시간이 늘어난다. Windows `WTSQuerySessionInformationW(WTSSessionInfoEx)`의 `SessionFlags`가 잠금이면 거절하고, 경우마다 측정이 끝난 뒤에도 다시 본다(측정 중에 잠겼다 풀린 경우를 잡는다 — 경우 사이 간격보다 짧은 잠금은 잡지 못한다). 확인은 PlatformWindow `QueryDesktopSessionLocked`다.
  - Windows 10 이상의 플래그 뜻이다(Windows 7은 LOCK·UNLOCK이 반대다 — 엔진은 Windows 10 이상만 지원한다).
  - 다른 플랫폼은 Unsupported다. 실행기는 경고를 남기고 진행한다(UT3 판정은 Win64 — 50.4절).
  - 화면 보호기가 아니라 세션 연결 끊김(원격 연결 종료)도 잠금으로 보인다.
- 기계 부하: 판정 측정은 이 기계의 다른 작업(다른 세션의 빌드·시험)을 멈춘 상태에서만 한다. 개정 7의 첫 실측은 다른 빌드가 CPU를 거의 다 쓰던 때라 시간 값이 잠정이다(50.5절).
  - 측정 전에 모든 세션에 빌드·시험 멈춤을 공지하고, 끝나면 재개를 공지한다.
  - Rocks 세 장면과 UE 기준값을 같은 멈춤 구간에 이어서 잰다(서로 견줄 수 있게).
  - 실행기가 부하를 확인하는 조건(다른 프로세스 CPU 사용률 — 넘으면 거절)은 50.6절 UB3c다.
- 렌더 lane 방식: Thread다(제품 경로). `--lane=inline`이면 결과에 "참고"로 적고 판정하지 않는다. inline에서는 렌더 lane 기록이 게임 lane 제출 단계 안에서 돌아 두 lane을 나눌 수 없다.

#### CPU 측정

**게임 lane.**
- `FrameStats`에 표본 모드를 더한다.
  - 프레임마다 단계별 시간과 합계를 표본 배열에 쌓는다.
  - 측정이 끝나면 단계마다 p50·p95·최대를 낸다. 백분위는 정렬한 표본의 nearest-rank다.
  - 표본 배열은 측정 시작 때 프레임 수만큼 잡는다(측정 중 할당 없음).
  - 시계는 기존 `FrameStats` 시계다.
- 제출 단계를 둘로 나눈다. 지금은 `UiWindowSet::Step`의 `submitStats_`가 `DrawFrame` 전체를 Submit으로 잰다(`UiWindowSet.cpp` 1272–1275행).
  - `SlotWait`: `LaneUiRenderer::DrawWindows`의 `RenderLane::BeginFrame` 대기(`LaneUiRenderer.cpp` 736행 — 앞 프레임이 slot을 비울 때까지).
  - `Submit`: 나머지다. packet 기록 `RecordWindows`와 `SubmitFrame` 넣기다.
  - 구현: `LaneUiRenderer`가 마지막 `DrawWindows`의 대기 시간을 재서 내준다(UiRender는 UiWindowHost를 모르므로 값만 내준다). `UiWindowSet`이 그 값을 `FrameStage::SlotWait`로 적고 Submit에서 뺀다.
- 모델 갱신: 장면의 `Update`(글·진행률 바꾸기)는 `Step` 밖에서 돈다. 그런데 `FontText::SetText`는 그 자리에서 글자를 shaping한다. UE `STextBlock::SetText`는 무효화만 하고 shaping은 Slate tick·prepass 안이다(`STAT_SlateTickTime`에 든다).
  - 그래서 실행기가 `Update`를 재서 표본 열 `ModelUpdate`로 둔다(실행기 시계 — `FrameStats`와 같은 단조 시계). 21.5절의 "초당 100번 model update에서"를 지키려고 게임 lane UI CPU에 넣는다.
  - `FrameStats` 단계는 더하지 않는다. 보통 프레임에는 장면 갱신이 없다.
- 게임 lane UI CPU는 Input·Layout·Record·PaintCache·Regions·Batch·Submit과 `ModelUpdate`의 합이다. `SlotWait`은 넣지 않는다.
  - `SlotWait`은 따로 p50·p95·최대를 보고한다.
  - p95가 크면 렌더 lane이나 GPU가 병목이라는 신호다. 예산 판정에는 쓰지 않는다.

**렌더 lane.**
- `UiLaneRenderer::Render`의 trace CPU 구간이다.
  - `UiLaneRender`: `Render` 전체(셰이더 교체 확인, 대상마다 그래프 짓기·실행)
  - `UiLaneBuild`: 대상 하나의 그래프 짓기(`AddPasses`)
  - `UiLaneExecute`: 대상 하나의 그래프 실행. 그 안에 RenderGraph의 일이 다 든다.
    - compile, 업로드(UI 정점·index — `ExecuteUploads`), 풀 자원 확보·view·전이, pass별 CPU 구간(`UiSceneBatch`·`UiSurface`·`UiTarget` 등 — 명령 기록), 정리(`FinishGraph`의 회수·반납)
    - 장치 제출과 present: `GraphSubmit`(`CloseRecording`의 `Device::EndFrame` — present하는 기록이면 present도 여기다)
    - 스왑 체인 획득: `GraphAcquire`(스왑 체인 pass의 `Device::BeginFrame`)
  - `GraphSubmit`·`GraphAcquire`는 UB2가 RenderGraph에 더하는 CPU 구간이다. 관측만 더하고 동작은 바꾸지 않는다. 다른 그래프(장면 렌더러)의 trace에도 같은 이름으로 나온다.
- UE는 그리기와 present를 나눈다.
  - `Slate::DrawWindow_RenderThread`(`SlateRHIRenderer.cpp` 1235행)는 RDG에 pass를 더하는 일만 담는다. `GraphBuilder.Execute()`(1493행)는 그 구간 밖이고, `ParallelExecute`(1478행)라 pass 기록은 worker가 한다.
  - `PresentWindow_RenderThread`(1286행 — 1501–1503행에서 부름)는 따로다. present 시간은 `GSwapBufferTime`(1322–1324행)으로 따로 잰다.
  - 그래서 UE 기준값과 견줄 수치는 `UiLaneBuild` 합이다(Build ≈ `DrawWindow_RenderThread`, 그래프 실행 ≈ RDG Execute).
- Rocks도 같게 나눈다.
  - 실행 잔여 = `UiLaneRender` 안의 `GraphSubmit`·`GraphAcquire` 구간 길이의 합(깊이와 상관없이 — 서로 겹치지 않는다)
  - 렌더 lane UI CPU = `UiLaneRender` 길이 − 실행 잔여
  - 짓기 = `UiLaneRender` 바로 아래 `UiLaneBuild` 길이의 합
  - 프레임마다 세 값을 표본으로 삼는다. 판정은 렌더 lane UI CPU로 한다. 실행 잔여와 짓기는 p50·p95·최대를 따로 보고만 한다(잔여는 GPU 병목이면 커진다 — 판정에 넣으면 GPU 병목이 렌더 lane CPU로 보인다).
  - 잔여가 pass 구간에 기대지 않으므로 나중에 UI 그래프가 병렬 기록(pass CPU 구간이 worker 스레드)을 켜도 정의가 그대로다. 제출은 lane 스레드에서 한다. 다만 그때 렌더 lane UI 값에는 worker 기록 시간이 아니라 lane의 join 대기 시간이 든다.
- 측정 구간 맞춤:
  - 게임 lane이 측정 프레임을 trace CPU 구간 `UiBudgetMeasure`로 감싼다(경우마다 하나, 경우 순서대로).
  - 구간을 열기 전과 닫기 전에 `PostMarker`·`WaitMarker`로 lane을 비운다. 그래서 구간 안에서 시작하고 끝난 `UiLaneRender`가 측정 프레임과 하나씩 맞는다.
  - 그 수가 측정 프레임 수와 다르거나, 어느 스레드에 trace 손실·짝 없는 끝이 있거나, 쓰는 구간에 끝이 없으면 Error다.
  - 손실 검사는 trace 전체다(손실 기록에는 tick이 없어 측정 창으로 좁힐 수 없다). 엄격한 쪽을 고른다.
  - 측정 창 뒤에 시작한 구간은 끝이 없어도 보지 않는다(다음 경우의 데움 등).

**trace 세션.**
- `--budget`은 UiDemo 안에서 `TraceSession`을 연다. 설정은 `TraceSessionSettings` 기본값이고(writer Thread 모드), 장면마다 새 세션이다. 아래 채널을 켠다.
  - CPU 구간 채널
  - GPU 채널 "gpu"(UB2 — `RegisterGpuTraceTypes`)
- 출력은 `Saved/UiDemo/Budget/<장면>.rtrace`다(`AttachFileOutput`). 측정이 끝나면 세션을 멈춘다.
- 파일을 TraceAnalysis `TraceModel::Build`로 읽는다. CPU 구간·GPU 구간·GPU 프레임을 꺼낸다.
- UiDemo는 TraceAnalysis(Core Developer 모듈)에 의존을 더한다(Sandbox·Commandlet과 같다).
- 파일은 결과와 함께 남긴다. 숫자가 이상하면 같은 파일을 trace 도구로 본다.

**판정.** 게임 lane UI CPU p95와 렌더 lane UI CPU p95를 각각 목표와 비교한다. 둘 다 목표 안이어야 통과다. UE도 게임 스레드와 렌더 스레드 통계를 따로 본다.

#### GPU 측정

- RenderGraph는 이미 GPU 계측을 갖는다.
  - `RenderGraphDesc::trace`(`GpuTrace*`)를 주면 그래프가 `GpuTrace::BeginFrame`·`EndFrame`을 부른다(`GraphExecute.cpp` 262·1150행).
  - pass마다 `GpuScope`를 연다(1269·1306행).
- UI 렌더러는 지금 `MakeRenderGraphDesc(context, *pool_)`로 trace 없이 그래프를 짓는다.
- UB2가 하는 일:
  - `UiLaneRenderer`에 `SetGpuTrace(render::GpuTrace*)`를 둔다. 장부는 host가 갖고, lane보다 오래 산다. 이 렌더러가 짓는 그래프에 그 장부를 넘긴다.
  - `StandaloneUiLaneProcessor::Ui()`가 그 렌더러를 내준다.
  - `--budget`이 장부를 만들어 lane 시작 전에 넣는다(Main — 장부는 lane보다 늦게 만들고 먼저 부순다, 장치보다 먼저 부순다). 설정은 timestamp 켬, debug marker 끔이다(marker 기록이 렌더 lane CPU에 들어가지 않게). lane이 도는 동안 장부를 바꾸지 않는다(렌더 lane이 그래프를 지으며 읽는다).
  - RenderBase는 바꾸지 않는다. 장부·`GpuScope`·`Consume`은 렌더 세션의 기존 공개 API다. RenderGraph에는 CPU 구간 둘(`GraphSubmit`·`GraphAcquire`)만 더한다(위 렌더 lane).
  - `UiLaneRenderer::Stats`에 장치 기록 수 `recordings`(그래프 `GraphStats::recordings`의 합)를 더한다. 아래 timestamp 칸 확인에 쓴다.
- 완료 통지:
  - `GpuTrace::Consume`은 lane 통지(`RenderNoticeKind::GpuTimestamp`)를 받아 끝난 구간을 trace에 쓴다.
  - UiDemo에서 UI lane 통지를 가져가는 쪽은 하나뿐이어야 한다(`GalleryMaterials::Tick` 주석). `--budget`은 갤러리를 띄우지 않으므로 budget 실행기가 유일한 소비자다.
  - 실행기는 프레임마다 `Notices().TakeAll` 뒤 `Consume`을 부른다. 이 일은 `FrameStats` 단계 밖이라 게임 lane 판정에 들지 않지만, 제품에는 없는 게임 스레드 일이 프레임 사이에 낀다.
  - 측정 장부의 calibration 간격은 `uint32` 최대값이다. 장부는 세션 첫 프레임(첫 경우의 데움)에서 한 번만 calibration한다. D3D11 `CalibrateClocks`는 GPU idle을 기다리므로(`D3D11Timing.cpp`) 측정 중에 돌면 그 프레임의 렌더 lane UI가 커지고 GPU 파이프라인이 비어 뒤 프레임도 달라진다. 몇 분 동안의 두 시계 drift는 구간 길이에 영향이 없다.
  - 측정 시작 전(데움·lane 비우기 뒤)에도 아래 완료 대기를 한 번 해서 데움 프레임의 통지를 모두 넘긴 뒤 장부 기준값(`invalid`)과 프레임 번호를 읽는다. 그래서 측정은 GPU가 빈 상태에서 시작하고, 데움의 무효가 측정 경우에 붙지 않는다.
  - 측정이 끝나면 아래 순서로 기다린다. 시간으로 기다리지 않는다.
    - `PostMarker`·`WaitMarker`로 lane을 비운다(CPU).
    - `WaitFramesIdle`로 모든 프레임 slot의 GPU 완료를 기다린다. slot은 fence 통지 때 비지만, timestamp 통지는 lane이 inbox의 프레임 완료를 처리할 때 나온다(`RenderLane::PublishTimestamps`).
    - 그래서 marker를 한 번 더 기다린다. marker 작업은 inbox를 먼저 처리한다.
    - 남은 통지를 `Consume`하고 장부의 `pending`이 0인지 본다. 0이 아니면 Error다.
  - 경우마다 GPU 채널을 켠 채 같은 장부를 쓴다. 장부 `Stats`의 `invalid`는 경우 앞뒤 차이로 경우에 붙인다.
- 값:
  - 프레임 GPU 시간은 그 프레임 번호의 깊이 0 pass GPU 구간(`TraceModelGpuScope`) 길이의 합이다(GPU가 UI를 실제로 그린 바쁜 시간).
  - `TraceModelGpuFrame`의 `endTick − beginTick`은 참고로만 쓴다. pass마다 따로 제출하므로 pass 사이 빈틈(CPU 기록 대기)이 들어간다.
  - 한 프레임에 그래프가 여럿이면(창·대상마다 하나) 같은 프레임 번호의 합을 더한다.
  - pass별 GPU 구간(`TraceModelGpuScope` — `UiSceneBatch`·`UiSurface`·`UiTarget`·`UiWindowPresent` 등)은 원인 찾기용으로 결과에 함께 쓴다.
  - 측정 프레임 범위(데움 뒤 600프레임)의 프레임 번호만 쓴다. 범위는 측정 앞뒤의 `LaneUiRenderer::LastFrameNumber()`(마지막 `DrawWindows`가 받은 lane 프레임 번호) 사이 (앞, 뒤]다. 범위 길이가 측정 프레임 수와 다르면 Error다(한 Step이 프레임 하나를 낸다 — `drawnWindows` 1 확인과 같은 뜻).
  - 집계 함수(`UiBudgetAnalysis`):
    - `ReadBudgetLaneFrames`(UB1에서 옮김): 스레드 배열·이름 id(측정·`UiLaneRender`·`UiLaneBuild`·`GraphSubmit`·`GraphAcquire`)·tick 빈도 → 프레임마다 UI·짓기·실행 잔여
    - `ReadBudgetGpuFrames`: GPU 구간·프레임 배열, queue, 프레임 범위, tick 빈도 → 프레임마다 바쁜 시간(깊이 0 구간 합)·프레임 간격(같은 번호 프레임 기록의 처음 시작~마지막 끝)·깊이 0 구간 수
    - `ListBudgetGpuPassNames`: 같은 범위의 깊이 0 GPU 구간 이름 id 목록(처음 나온 순서)
    - `ReadBudgetGpuPassFrames`: 같은 범위에서 pass 이름 하나의 프레임마다 합(pass별 p95용)
    - `FindBudgetScopeNameId`: 모델의 구간 이름 id 찾기(CPU·GPU 구간이 같은 이름 표를 쓴다)
  - 측정 범위의 프레임 가운데 GPU 프레임이 없는 프레임이 있으면 Error다. 값을 추정하지 않는다.
- timestamp 칸:
  - 장치 timestamp 칸은 `TimestampFrameSlots`(4)개 장치 프레임이다. 장치 프레임은 pass가 아니라 장치 기록(제출 — `Device::EndFrame`)마다 하나다. 앞 칸의 결과가 회수 전이면 `WriteTimestamp`가 Busy를 돌려준다.
  - lane 프레임 하나의 장치 기록 수 K는 대상마다 그래프 `GraphStats::recordings`의 합이다. 차 있는 칸 수는 K와 lane slot 수(최소 2 — `RenderLane.h` `MinFrameSlots`)만이 아니라 GPU 완료 지연(DXGI 큐)에도 달려 있다.
  - UB2는 경우마다 K(측정 프레임 평균 — `UiLaneRenderer::Stats().recordings` 차이 ÷ 프레임 수)와 장부 `invalid` 차이를 결과에 쓴다.
  - 무효가 0이 아니면 측정 Error다. 해결은 Graphics의 `TimestampFrameSlots`를 늘리거나 ring을 lane 프레임 단위로 바꾸는 것이다. 둘 다 렌더 세션 소관이라 그때 렌더 세션에 요청하고 이 장에 적는다.
  - 바쁜 시간을 깊이 0 GPU 구간 합으로 보는 것은 UI 그래프가 그래프 구간(`GraphScope`)을 쓰지 않는 동안만 "깊이 0 = pass"다. UI가 그래프 구간을 쓰게 되면 이 정의를 고친다.
- UB2 시험(EngineTests — 시간에 기대지 않음):
  - 가짜 장치(RenderBase 시험의 `RecordingDevice`처럼 timestamp를 정해 돌려주는 장치)로 UI 렌더러가 그래프를 실행한다.
  - 통지를 `Consume`한 trace를 `TraceModel`로 읽으면 UI pass 이름의 GPU 구간과 프레임이 나온다.
  - 장부를 넣지 않으면 GPU 구간이 없다.
  - 측정 집계 함수(프레임 번호로 맞춤·pass 구간 합·여러 그래프 합·빠진 프레임 Error)는 주입한 `TraceModelGpuScope`·`TraceModelGpuFrame` 배열로 시험한다.

#### 결과

- `Saved/UiDemo/Budget/<장면>.json`(도구가 쓰는 파일 — JSON)에 아래를 쓴다.
  - 장치(backend·adapter)·빌드 구성·lane 방식·장면 데움(`warmupFrames`)·최소 데움 길이(`minimumWarmupMs`)·측정 프레임 수·창 크기·배율
  - 드라이버 버전은 `DeviceInfo`에 없어 JSON에 쓰지 않는다. 50.5절 기록에 손으로 적는다.
  - 보이는 Element 수(아래 정의)
  - 게임 lane 단계별·합계 p50·p95·최대, `SlotWait`
  - 렌더 lane UI CPU·짓기·실행 잔여의 p50·p95·최대
  - `ModelUpdate`의 p50·p95·최대
  - GPU 바쁜 시간 p50·p95·최대, 프레임 간격 p50·p95(참고), pass별 GPU p95, K, timestamp 무효 수
  - 다른 프로세스 부하(평균·구간 최대·구간 수·창 길이)와 경우별 빈 데움 프레임 수(`warmupIdleFrames` — 50.6절 UB3c)
  - 목표·판정
  - VirtualList 장면이면 아래 횟수
- 요약은 Info로, 목표를 넘은 항목은 Error로 남긴다. 목표를 넘으면 종료 코드 1이다.

#### 장면

- 장면은 코드로 짓는다(`Programs/UiDemo/Private/Budget/`). 글꼴은 도구 글꼴, 테마는 기본 어두운 테마다.
- **Element 층 부분집합.** 이 측정은 UiFramework Element 층이다. Widget·WidgetTree·결합 표(UT5)·ViewModel 바인딩(UT6)은 아직 없다.
  - 21.5절의 "widget"은 이 장에서 Element로 센다.
  - "model update"는 장면 코드가 Element 속성(글·진행률)을 직접 바꾸는 것으로 대신한다.
  - UT5에서 같은 장면을 Widget과 결합으로 다시 짓고 같은 목표로 다시 잰다. 9장 UT5 완료 조건에 적는다.
- **보이는 Element 수의 정의.**
  - 셈에 넣는 Element: 자기 `OnPaint`가 그리기 목록에 상자를 하나 이상 낸 Element다. 잎만이 아니다. 예: `TextLabel`·`ProgressBar`·`Image`, 자식을 가진 `Button`의 배경.
  - 셈에서 빼는 Element: 자기 그리기가 없는 패널(`UniformGrid`·`VerticalStack`, 바탕 없는 `Frame` 등).
  - 단추 안 글처럼 자식이 따로 그리면 각각 센다. 한 Element가 상자를 여럿 내도(진행 막대의 바탕·채움) 하나로 센다.
  - hook: `Element::PaintContents`가 cache를 쓰지 않고 자기 `OnPaint`를 부른 뒤 목록의 상자 수가 늘었으면 `PaintList::PaintingElements`를 하나 올린다.
  - 셈 방법: 데움 뒤 장면 부분 나무(창 장식 제외)를 창 Application의 테마·아이콘 해석기·프레임 시각을 단 새 `PaintList`에 따로 기록해 센다. 창 그리기 목록으로 세지 않는다 — paint cache가 다시 쓴 부분은 기록하지 않고 창 장식이 섞인다.
  - 빠지는 것:
    - 지역 `CachePanel` 아래 Element는 세지 않는다(cache가 기록을 붙이기만 한다 — `PaintList.h` 주석). 지금 세 장면에는 `CachePanel`이 없다.
    - overlay 단계(`PaintOverlayPass`)로만 그리는 Element는 세지 않는다.
    - 따로 그릴 때 창 clip이 없으므로 창 밖 Element도 센다. 그래서 정확히는 "그리기를 낸 Element 수"다. `Game`의 `UniformGrid`는 창을 채우므로 같다.
  - hook 시험(UB2): 패널 0, 자식 있는 `Button`은 배경과 자식이 각각 1, `ProgressBar`는 상자가 여럿이어도 1, `CachePanel` 아래 0.
- **`Game`**(21.5절 고정 장면):
  - 보이는 Element 500개다. 격자 칸 100개를 `UniformGrid`에 둔다. 칸마다 다섯 개다: 이름 `TextLabel`·값 `TextLabel`·`ProgressBar`·`Button`(글 없는 아이콘 단추 — 배경)·그 안의 아이콘 `Image`. 단추는 칸 왼쪽에 제 크기로 둔다(슬롯 가로 정렬 `StackAlignment::Start` — 기본 Fill이면 칸 너비로 늘어난다).
  - 위 정의로 센 수가 500이 아니면 Error다.
  - 모델 갱신은 초당 100번이다. 프레임마다 칸 몇 개의 값 글과 진행률을 바꾼다. 60 Hz에서 프레임당 평균 100/60이고, 누적 분수로 정확히 초당 100이 되게 한다.
- **`Editor`**(에디터 규모): Strata 배치를 본뜬 독 셋이다.
  - 왼쪽: `TreeView`. item 10만을 펼친 상태로, 보이는 줄은 ~40이다.
  - 가운데: `PropertyGrid`. 줄 300, 보이는 줄 ~45 — 숫자·색·체크·콤보 값이다.
  - 오른쪽: `OutputLog`. 줄 1만, 프레임마다 한 줄 더한다.
  - 위: `MenuBar`·`ToolBar`(버튼 30). 아래: 상태 막대.
  - 갱신: 프레임마다 로그 한 줄, PropertyGrid 값 몇 개.
- **`VirtualList`**(비용 비례):
  - 보기 셋 × item 100·1만·100만이다. 보기는 고정 높이 `ListView`, 모두 펼친 `TreeView`(뿌리마다 자식 9), 잰 높이(`ListRowHeightMode::Measured`) `ListView`다. 경우 이름은 `List100`·…·`MeasuredList1000000`이다.
  - 창을 채운 보기가 프레임마다 한 줄(20 화소)씩 스크롤한다. 끝에 닿으면 되돌아온다(삼각파 — 매 프레임 위치가 바뀐다).
  - 구현에서 찾은 것: 잰 높이 모드는 배치마다 `RebuildTops`(O(N))를 부른다. 이 경우는 횟수 판정을 넘을 것으로 본다. UB3 후보다(아래 "넘을 때").
  - 판정의 중심은 결정적 횟수다. 시간은 보조다.
  - 횟수는 측정 범위에서 센다. `ListView`·`TreeView`가 진단 횟수(`ListViewStats`)를 내준다(UB1에서 더한다).
    - 만든 줄 수(새 줄 Element 생성)
    - 다시 쓴 줄 수(재사용)
    - `Refresh` 호출 수
    - `RebuildTops` 호출 수
    - `TreeView::RebuildHierarchy` 호출 수
    - 장면 allocator를 감싼 세는 allocator의 할당 횟수
  - 행 글은 고정 폭이다(`Item ` 뒤 0을 채운 8자리 key — key는 (index+1)×16이라 100만 item에서 8자리). 글 길이가 index를 따라 바뀌면 다시 쓴 줄의 glyph 배열이 커지며 할당이 잡혀, 크기 탓이 아닌 거짓 실패가 난다.
  - 횟수 판정(시험과 같은 성질 — 기계마다 같다):
    - 경우마다 다시 쓴 줄 수가 측정 프레임 수 이상이고 만든 줄 수가 0이다. 보기가 움직이지 않으면(배치가 안 되었거나 스크롤할 길이가 없으면) 세 크기가 모두 0으로 같아 통과해 버리므로 먼저 본다.
    - 세 크기에서 만든 줄 수·다시 쓴 줄 수·할당 횟수가 같다.
    - 스크롤 중 `Refresh`·`RebuildTops`·`RebuildHierarchy`가 0번이다. 셋은 item 수에 비례하는(O(N)) 작업이다.
  - 시간 판정(보조):
    - item 100만의 게임 lane UI CPU p95 ≤ item 100의 p95 × 1.25 + 0.05 ms다.
    - 0.05 ms는 짧은 시간에서 비가 흔들리는 것을 막는 절대 여유다.

#### 목표

목표는 초기값이다. 측정 후 확정하고, 바꿀 때는 개정한다.
- `Game`: 21.5절 수치다.
  - 게임 lane UI CPU p95 ≤ 1 ms
  - 렌더 lane UI CPU p95 ≤ 1 ms
  - GPU p95 ≤ 0.75 ms
- `Editor`:
  - 게임 lane UI CPU p95 ≤ 4 ms
  - 렌더 lane p95 ≤ 2 ms
  - GPU p95 ≤ 1.5 ms
  - 근거: 1080p 한 창이다. 60 Hz 프레임 16.6 ms의 1/4 이하를 에디터 UI에 준다. UE에는 정한 수치 목표가 없어 Rocks가 정한다. 20.12절 차이 목록에 적는다.
- `VirtualList`: 위 횟수 판정과 시간 판정.

#### UE 기준값

- UB1 측정 때 UE 5.8 에디터에서 비교 기준을 한 번 잰다.
  - 같은 크기 창(client 1920×1080, 배율 1)에서 기본 레벨 편집기 배치를 둔다. 설치본 `Epic Games/UE_5.8`(Development 에디터)이다.
  - 빈 프로젝트(Python 플러그인)를 `Template_Default` 맵으로 연다. 시작 Python 스크립트가 액터 1만(`TargetPoint` — Outliner)을 놓고 하나를 골라 Details를 채우고, 로그 줄 1만을 쓴다. UE5 기본 배치의 Output Log는 아래 서랍이라 닫힌 채다.
  - 창이 1920×1080 client가 된 뒤 데움 120프레임, 측정 600프레임을 trace 영역 `UiBudget`(`Trace.RegionBegin`·`RegionEnd`)으로 표시한다. 에디터 실행 인자는 `-trace=cpu,gpu,frame,region -statnamedevents`다.
    - `-ExecutePythonScript`는 스크립트가 끝나면 에디터를 닫는다(`EditorPythonExecuter.cpp` 76행). 시작 스크립트가 `EditorPythonScripting.set_keep_python_script_alive(True)`로 측정 끝까지 살려 둔다.
    - 배경 절전(최대 tick 빈도 대기)은 끄지 않았다. 대기는 Slate 구간 밖이라 프레임 전체 시간만 부풀린다. 그래서 프레임 전체 시간은 쓰지 않는다.
  - UnrealInsights `TimingInsights.ExportTimingEvents -region=UiBudget`로 구간을 CSV로 내보낸다. 명령 인자는 `-ExecOnAnalysisCompleteCmd="…"`처럼 값만 따옴표로 감싼다(인자 전체를 감싸면 읽히지 않는다 — UE `ExportCommandsTests.cpp`와 같은 꼴).
  - 대상 구간마다 자기 스레드의 `Frame` 구간에 넣어 프레임마다 합한 뒤 p50·p95·최대를 낸다. 같은 timer가 겹치면 바깥 하나만 센다. 영역 경계에서 잘린 첫·끝 프레임은 뺀다.
  - 대상 구간: `Total Slate Tick Time`(`STAT_SlateTickTime`)·`Draw Window And Children Time`(`STAT_SlateDrawWindowTime`), 렌더 스레드 `Slate::DrawWindow_RenderThread`, GPU `SlateUI`.
- 값은 목표가 아니라 `Editor` 목표의 타당성 근거로 50.5절에 적는다.

#### 넘을 때

- 목표를 넘으면 단계별 숫자로 원인을 찾는다(기억 규칙 — 구간별 측정). 고친 뒤 다시 잰다.
- 원인과 고침은 이 장 개정으로 적는다.
- 목표 자체를 바꾸려면 측정 근거(위 UE 기준값 등)를 적는다.
- 후보(UB3에서 숫자로 판단 — 넘지 않으면 하지 않는다):
  - 창 전체 cache(global invalidation — 3장 UD11, UE처럼 기본 꺼짐). `Editor` 장면이 목표를 넘고 원인이 배치·기록 단계일 때 켜기를 판단한다.
  - UI 정점·index의 바뀐 범위 갱신(18.4절 — 지금은 대상마다 매 프레임 전체를 올린다). 렌더 lane UI CPU나 GPU가 넘고 원인이 업로드일 때 판단한다.
  - 잰 높이 목록의 줄 위치표 증분 갱신. 지금 `ListView`는 잰 높이 모드에서 배치마다 `RebuildTops`로 위치표 전체를 다시 만든다(item 수 비례). `VirtualList`의 `MeasuredList` 경우가 횟수 판정을 넘으면 바뀐 줄 높이만 반영하게 고친다(UE `SListView`는 잰 높이를 보이는 줄로만 계산한다).

### 50.3 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UB1 | `FrameStats` 표본 모드(단계별 p50·p95·최대)와 `SlotWait` 단계, `LaneUiRenderer` 대기 시간, `UiLaneRender`·`UiLaneBuild`·`UiLaneExecute` CPU 구간과 실행 잔여, `PaintList::PaintingElements`, `QueryDesktopSessionLocked`. `UiDemo --budget=`·`--budget-frames=`: 실행 조건 확인, trace 세션·파일, 데움·측정, 결과 JSON·로그·종료 코드. 장면 `Game`·`Editor`·`VirtualList`, 보이는 Element 수, `ListViewStats`·세는 allocator. CPU 목표 대조. 시험 `UiFramework_CommandsHandledKeyBlocksGlobal`. UE 5.8 기준값 측정 | `FrameStats` 백분위 시험(주입 표본 — 시간에 기대지 않음). `ListViewStats` 시험(스크롤이 `Refresh`·`RebuildTops`·`RebuildHierarchy`를 부르지 않음). 명령 시험 통과. 세 장면 CPU 측정과 UE 기준값을 이 장에 적음 |
| UB2 | `UiLaneRenderer::SetGpuTrace`(그래프에 장부를 넘김)·`recordings`, `LaneUiRenderer::LastFrameNumber`, RenderGraph `GraphSubmit`·`GraphAcquire` 구간, Developer 모듈 `UiBudgetAnalysis`(lane·GPU 집계), budget 실행기의 통지 `Consume`·끝의 GPU 완료 대기, 경우마다 K·timestamp 무효 수, timestamp 미지원 거절, GPU 목표 대조. 39ab9dfea 리뷰 반영(잔여 정의·짓기·`ModelUpdate`·VirtualList 확인·고정 폭 행 글·경우마다 잠금 확인·`drawnWindows`) | UI 렌더러 GPU 구간 시험(가짜 timestamp 장치 → `TraceModel`에 UI pass GPU 구간), 집계 시험(주입 구간·프레임 — 측정 창·잔여·짓기·손실 Error, GPU 맞춤·pass 합·그래프 합·빠진 프레임 Error), 그리기 Element hook 시험. 세 장면 GPU 측정을 이 장에 적음 |
| UB3a | Output Log 새 줄 증분(50.6절): `RingLogSink::ReadSince`, `OutputLog` 덧붙이기·앞 버림·거르기 변경 때만 전체, `ListView::RefreshItems`·`TableRowSource::UpdateRow` | sink·Output Log·목록 시험(새 줄만 묶음, 키가 같은 행은 유지, 거르기 변경은 전체). `Editor` 장면 측정 중 목록 `Refresh` 0·만든 행 0·`RefreshItems` 프레임 수 이상 |
| UB3b | 잰 높이 목록 위치 누적 트리(50.6절) | 위치·시작 줄이 단순 합과 같다는 시험, 스크롤 중 `RebuildTops` 0. `VirtualList` 세 크기 할당(잰 높이 표 성장 제외) 같음 |
| UB3c | 실행기 CPU 부하 확인(50.6절): 플랫폼 `QueryCpuTimes`, 경우마다 다른 프로세스 부하·거절, 결과 JSON | 부하 계산·표본 규칙·한도 판정 시험(`BudgetOtherCpuLoad`·`BudgetCpuLoadWatch`, 주입 값) — 실행기는 OS 값을 읽어 넘기고 Busy만 낸다 |
| UB3d | 최종 측정(50.6절): 모든 세션 멈춤 공지, Rocks 세 장면과 UE 기준값을 이어서, 재개 공지 | 모든 장면이 목표 안, 50.5절에 확정 값·UE 기준값 |

- 순서는 UB1 → UB2 → UB3a → UB3b → UB3c → UB3d다. 단계마다 리뷰어 하나가 확인한다.
- 끝나면 50.1절 표의 두 행(UV9 명령 부분·예산 측정)을 "통과"로 고친다. 9장 UT3는 완료로 적는다.

### 50.4 UT3 밖으로 남기는 것

- **Mac·Metal 측정.** 플랫폼 단계(Mac 빌드 환경)에서 같은 장면을 돌린다. UT3 판정은 Win64 하드웨어 기준이다. 이 기계에서는 D3D11 NVIDIA GeForce GTX 1060 3GB이고, 드라이버는 50.5절 기록에 적는다(드라이버 560.94).
- **Widget 층 다시 재기.** UT5(위 "Element 층 부분집합").

### 50.5 측정 기록

- 기계: Windows 11, D3D11 NVIDIA GeForce GTX 1060 3GB, 드라이버 560.94(32.0.15.6094). UiDemo Development, lane Thread, 창 직접 그린 테두리 client 1920×1080.
  - 모니터: 1920×1200 두 대(배율 1, 작업 영역 1920×1152)와 1080×1920 세로 한 대다. 창은 주 모니터에 둔다.
  - 개정 6까지 적은 3440×1440 모니터는 측정 때 없었다.
- 실행: `UiDemo --budget=Game`·`--budget=Editor`·`--budget=VirtualList`(작업 디렉터리 = 저장소 루트). 결과 `Saved/UiDemo/Budget/<장면>.json`·`.rtrace`.
- 경과:
  - 06:08 첫 실행: 실행 조건 확인이 "세션 잠김"으로 거절했다.
  - 12:07 잠금이 풀린 뒤: 낡은 GalleryContent 쿠킹(`TypeSetMismatch`)을 다시 쿠킹했다. 이어 개정 7의 세 문제(표본 칸·창 테두리·`ProgressBar` 높이)를 찾아 고쳤다.
#### 최종값(UB3d, 2026-12-16 16:58–17:20)

- 조건: 모든 세션의 빌드·시험을 멈춘 구간이다(경과는 50.6절 UB3d). 데움 120·측정 600프레임, ms. 경우마다 다른 프로세스 부하(측정 프레임 평균)는 2–7%로 한도(10%) 안이다.

| 경우 | 게임 lane UI p50 / p95 / 최대 | 렌더 lane UI p95 | GPU p95 | 판정 |
|---|---|---|---|---|
| `Game`(그리기 Element 500) | 0.475 / 0.639 / 0.851 | 0.344 | 0.320 | 통과(목표 1 / 1 / 0.75) |
| `Editor`(그리기 Element 313) | 1.504 / 1.829 / 2.730 | 0.223 | 0.283 | 통과(목표 4 / 2 / 1.5) |
| `List100`·`List10000`·`List1000000` | 0.218 / 0.275, 0.218 / 0.271, 0.218 / 0.276 | 0.030·0.036·0.032 | 0.200 | 통과 |
| `Tree100`·`Tree10000`·`Tree1000000` | 0.218 / 0.267, 0.217 / 0.277, 0.218 / 0.277 | 0.033·0.035·0.035 | 0.200 | 통과 |
| `MeasuredList100`·`10000`·`1000000` | 0.215 / 0.266, 0.218 / 0.274, 0.221 / 0.270 | 0.029·0.031·0.032 | 0.200 | 통과 |

- 단계 세부:
  - `Game` p95: 모델 갱신 0.156, PaintCache 0.217, Batch 0.219. 렌더 lane `UiLaneBuild` p95 0.057.
  - `Editor` p95: 모델 갱신 0.324(개정 13 전 7.20 — UB3a 덧붙이기), Layout 0.171(7.09), PaintCache 0.592, Batch 0.677, Submit 0.124. `UiLaneBuild` p95 0.076.
  - `Editor` Output Log 목록: `Refresh` 0, 만든 행 0, `RefreshItems` 600(프레임 수), 유지한 행 38400. 할당 55200(프레임당 92).
  - VirtualList 횟수: 아홉 경우 모두 만든 줄 0, 다시 쓴 줄 600, `Refresh`·`RebuildTops`·`RebuildHierarchy` 0. 할당은 6000이고 `MeasuredList` 1만·100만만 6002다 — 잰 높이 표 성장(`heightCacheGrowths`) 2를 빼면 6000으로 세 크기가 같다(UB3b 결정).
  - 목록 크기 100에서 100만까지 시간이 같다(p95 차이 0.01 ms 안 — 비용이 보이는 행 수에 비례).
  - GPU: 모든 경우 장치 기록이 프레임당 1번, timestamp 무효 0이다.
- UE 5.8 기준값(17:19–17:20, 같은 기계·같은 멈춤 구간, 설치본 5.8.4 Development 에디터, client 1920×1080, 액터 1만·Details 하나·로그 줄 1만, Output Log 서랍 닫힘, 측정 600프레임, ms):

| 구간 | p50 | p95 | 최대 | Rocks 대응(`Editor` p95) |
|---|---|---|---|---|
| `Total Slate Tick Time`(게임 스레드) | 3.999 | 4.472 | 5.787 | 게임 lane UI 1.829 |
| 그 안 `Slate::Prepass` | 2.046 | 2.286 | 3.597 | Layout 0.171 |
| 그 안 `Draw Window And Children Time` | 1.695 | 2.043 | 2.833 | PaintCache·Batch 0.592·0.677 |
| `Slate::DrawWindow_RenderThread`(렌더 스레드) | 0.086 | 0.121 | 0.414 | `UiLaneBuild` 0.076 |
| `SlateDrawWindowsCommand`(렌더 스레드 전체) | 0.197 | 0.307 | 0.718 | 렌더 lane UI 0.223 |
| `SlateUI`(GPU) | 1.315 | 1.345 | 1.442 | GPU 0.283 |

- UE 값 읽기:
  - 멈춤 구간 값은 개정 7의 부하 속 값(Slate 전체 p95 10.453·최대 409.104)보다 고르다(최대가 p95의 1.3배). 부하 속 값은 비교에 쓰지 않는다.
  - 측정 구간 이벤트는 5347만 개다(`-statnamedevents`가 CPU 값을 조금 부풀린다).
  - GPU `SlateUI`는 창 여러 개(주 창과 숨은 알림·툴팁 창)의 합이다.
- `Editor` 목표(확정): 게임 lane 4 / 렌더 lane 2 / GPU 1.5 ms를 그대로 둔다.
  - UE 게임 스레드 Slate p95 4.47 ms가 목표 4 ms 바로 위다. Rocks는 Output Log를 연 채(UE는 서랍 닫힘)로 1.83 ms다. 목표는 UE보다 낮게 두어 UE 수준으로 물러나는 회귀를 잡는다.
  - 렌더 lane(UE 0.31·Rocks 0.22)과 GPU(UE 1.35·Rocks 0.28)도 여유가 있다.
- 할당 수(결정 — 권장안): `Editor` 할당은 판정에 넣지 않고 결과에 기록만 한다(프레임당 92). 새 줄의 셰이핑·글 복사라 프레임당 일정하고, 줄 수 비례 재할당은 sink 시험 `RingLogSinkReadSinceGrowsTheOutputGeometrically`가 막는다. VirtualList는 크기끼리 같은 수를 판정한다(위).

#### 잠정값(개정 7–12, 부하 속 — 비교에 쓰지 않음)

- 부하: 아래 Rocks·UE 시간 값은 모두 잠정이다. 측정 동안 다른 세션의 빌드가 CPU를 거의 다 썼다(50.2절 "기계 부하"). 판정은 위 UB3d 최종값으로 했다.
  - 부하와 관계없는 값(그리기 Element 수, `ListViewStats` 횟수, 할당 수, 크기에 따른 증가)은 그대로 쓴다. UB3 대상은 이 값으로 정했다.
- 측정값(2026-12-16, ms, 데움 120·측정 600프레임, 잠정 — 개정 13 전 값: host가 창 전체에 흰 사각형을 칠했다. 비교에 쓰지 않고 UB3d에서 다시 잰다):

| 경우 | 게임 lane UI p50 / p95 / 최대 | 렌더 lane UI p95 | GPU p95 | 판정 |
|---|---|---|---|---|
| `Game`(그리기 Element 500) | 0.511 / 0.762 / 1.053 | 0.350 | 0.302 | 통과(목표 1 / 1 / 0.75) |
| `Editor`(그리기 Element 313) | 13.930 / 16.199 / 17.379 | 0.713 | 0.430 | **게임 lane 초과**(목표 4 / 2 / 1.5) |
| `List100`·`List10000`·`List1000000` | 0.330 / 0.455, 0.328 / 0.445, 0.334 / 0.448 | 0.082·0.079·0.083 | 0.239 | 통과 |
| `Tree100`·`Tree10000`·`Tree1000000` | 0.327 / 0.418, 0.330 / 0.452, 0.324 / 0.436 | 0.079·0.080·0.086 | 0.239 | 통과 |
| `MeasuredList100`·`10000`·`1000000` | 0.336 / 0.454, 0.616 / 0.775, 28.518 / 36.288 | 0.081·0.099·0.122 | 0.239 | **횟수·시간 초과** |

- 단계 세부:
  - `Game` p95: 모델 갱신 0.180이다.
    - 고치기 전 첫 측정(그리기 Element 400)은 p95 1.040이었다. 그때 단계 p95는 PaintCache 0.415·Batch 0.249·모델 갱신 0.267이다.
    - 실행마다 p95가 ±0.3 ms쯤 흔들린다. 다른 프로그램이 도는 데스크톱에서 잰 값이다.
  - `Editor` p95: 단계별로 보면 아래와 같다.
    - 모델 갱신 7.20: `OutputLog::Refresh`가 새 줄 하나에도 sink 전체를 다시 읽고(`RebuildLines`) 모든 줄을 다시 거른다(`Refilter` — 줄마다 글 복사). 줄 수 비례다.
    - Layout 7.09: 그 뒤 목록 `Refresh`의 배치다.
    - PaintCache 0.99·Batch 0.89·Submit 0.43.
  - VirtualList 횟수:
    - `List`·`Tree` 세 크기 모두 만든 줄 0, 다시 쓴 줄 600, `Refresh`·`RebuildTops`·`RebuildHierarchy` 0, 할당 6000으로 같다.
    - `MeasuredList`는 `RebuildTops`가 1200·1800·1800번이다. 할당이 100에서 6000, 1만·100만에서 6002라 크기 사이에 다르다.
  - GPU: 모든 경우 장치 기록이 프레임당 1번, timestamp 무효 0이다.
- UB3 대상(50.2절 "넘을 때"):
  - `OutputLog` 새 줄 증분 반영. UE `FOutputLogTextLayoutMarshaller::SubmitPendingMessages`(`SOutputLog.cpp` 956행)는 새 메시지를 덧붙인다. 전체 다시 짓기(`MarkMessagesCacheAsDirty`)는 거름·지우기·설정 변경 때다(1023행 — 글 배치가 아직 없을 때도, 1733·1920·2100–2172행).
  - `MeasuredList` 줄 위치표 증분 갱신.
- UE 5.8 기준값(2026-12-16, 같은 기계, 설치본 5.8.4 Development 에디터, client 1920×1080, 액터 1만·Details 하나·로그 줄 1만, Output Log 서랍 닫힘, 측정 600프레임, ms, 잠정):

| 구간 | p50 | p95 | 최대 | Rocks 대응 |
|---|---|---|---|---|
| `Total Slate Tick Time`(게임 스레드) | 7.411 | 10.453 | 409.104 | 게임 lane UI |
| 그 안 `Slate::Prepass` | 3.592 | 4.429 | 20.943 | Layout |
| 그 안 `Draw Window And Children Time` | 3.249 | 4.057 | 153.942 | PaintCache·Batch |
| `Slate::DrawWindow_RenderThread`(렌더 스레드) | 0.151 | 0.182 | 39.768 | `UiLaneBuild` |
| `SlateDrawWindowsCommand`(렌더 스레드 전체) | 0.399 | 0.473 | 40.109 | 렌더 lane UI |
| `SlateUI`(GPU) | 1.365 | 3.981 | 5.337 | GPU |

- UE 값 읽기:
  - 최대는 한두 프레임의 튐이다(툴팁 갱신 300 ms·입력 처리 1건). p95 이하가 견줄 값이다.
  - `-statnamedevents`가 구간마다 이름 있는 이벤트를 더해 CPU 값을 조금 부풀린다. 측정 구간의 이벤트는 2123만 개다.
  - GPU `SlateUI`는 창 여러 개(주 창과 숨은 알림·툴팁 창 — 프레임당 `Slate::DrawWindow` 약 3.4번)의 합이다.
- `Editor` 목표 판단(잠정 — 위 최종값에서 확정했다): 목표를 그대로 둔다(게임 lane 4 / 렌더 lane 2 / GPU 1.5).
  - 게임 lane 4 ms는 UE p50 7.4 ms보다 낮다. UE가 같은 단계에서 한계를 보이면 Rocks는 개선한다(9장 "UE보다 낫게" — UE 5.8은 기준선이고 불편한 곳은 고친다). Rocks `Editor`는 Output Log가 열려 있어 UE보다 일이 많다. 그래도 넘는 원인이 줄 수 비례 다시 짓기(위 "단계 세부")라 고칠 수 있다.
  - 렌더 lane 2 ms·GPU 1.5 ms는 UE 값(렌더 0.47·GPU p95 3.98)과 견주어 렌더는 넉넉하고 GPU는 더 엄격하다. Rocks는 이미 둘 다 안이다(0.713·0.430).

### 50.6 UB3 설계(개정 8)

- 대상은 부하와 무관한 값으로 정했다(50.5절 — 줄 수 비례 다시 짓기, `RebuildTops` 횟수). 시간 판정은 UB3d다.

#### UB3a Output Log 새 줄 증분

- UE Output Log: 목록이 아니라 `SMultiLineEditableTextBox`와 marshaller다. `SubmitPendingMessages`가 새 메시지만 글 배치에 덧붙인다(`AppendPendingMessagesToTextLayout`, SOutputLog.cpp 997–1138행). 줄 상한이 없어 앞에서 버리는 일이 없다.
- UE 목록: 행은 `SListView`의 `FWidgetGenerator`가 항목별로 쥔다(SListView.h 985–1169행). `RequestListRefresh`는 남은 항목의 행을 그대로 두고(`GenerateWidgetForItem` 1654–1675행 — OnRefreshRow·SetIndexInList) 새 항목만 만든다. 모두 다시 만드는 것은 `RebuildList`다(2035–2040행). 범위 시작(`RangeSelectionStart`)·키보드 자리(`SelectorItem`)는 항목 자체로 쥔다.
- 지금 Rocks: `Refresh` 한 번에 sink 전체 복사(`RingLogSink::Read`), 모든 줄 다시 나누기(`RebuildLines`), 모든 줄 다시 거르기·글 복사(`Refilter`), 목록 `Refresh`(보이는 행을 모두 반납하고 다시 묶어 셰이핑)를 한다.
- `RingLogSink::ReadSince(uint64 afterSequence, uint64& clearEpoch, Array<RingLogEntry>& out)`:
  - 순서 번호가 afterSequence보다 큰 항목만 오래된 순으로 out 끝에 덧붙인다.
  - 결과는 `Result<RingLogReadSince{reset, oldestSequence, added}>`다. `oldestSequence`는 sink가 쥔 가장 오래된 순서 번호이고, 비었으면 다음에 쓸 번호(`nextSequence_`)다. `Clear` 횟수(clearEpoch — sink는 1에서 시작하고 읽는 쪽은 0에서 시작해 첫 읽기가 reset이다)가 다르면 `reset`이 참이고 모든 항목을 준다(읽는 쪽이 비우고 다시 짓는다).
  - 시작 자리는 고리 위 이분 탐색이다(용량 1만에 14단계 — 순서 번호가 이어진다는 가정에 기대지 않는다).
  - 할당 실패는 OutOfMemory이고 out·clearEpoch는 그대로다(덧붙인 것을 되돌린다).
  - 덧붙일 자리는 두 배 성장으로 잡는다(`TryEnsureCapacity`). 정확한 크기(`TryReserve`)는 한 줄마다 out 전체(용량 1만이면 항목 1만 개 — 글 둘씩)를 옮겨 덧붙이기가 다시 항목 수 비례가 된다(f15471100 리뷰 M1).
  - 기존 `Read`는 그대로 둔다(전체가 필요한 쪽).
- `OutputLog`:
  - 새 항목만 줄로 나눠 `lines_` 끝에 붙이고, 새 줄만 거르고 글을 만들어 `visible_`·`visibleText_` 끝에 붙인다. 새 분류는 지금처럼 이름순으로 더한다(새 분류는 켜진 채라 앞 줄의 거르기는 바뀌지 않는다).
  - sink가 버린 항목(가장 오래된 번호보다 작은 순서 번호)은 앞에서 뺀다. 자리 번호는 절대 번호와 앞 기준값으로 쥐고, 뺀 수가 남은 수 이상일 때만 배열을 당긴다(줄마다 상환 O(1)).
  - 줄 상한(메시지당) 경고는 아직 알리지 않은 항목에만 한 번 낸다(알린 마지막 순서 번호를 쥔다). 다시 짓기마다 경고하면 Strata처럼 이 sink가 도구 로그에 붙은 곳에서 경고가 같은 sink로 돌아와 tick마다 다시 짓고 다시 경고한다.
  - 덧붙이기에서는 범위 기준을 되살리지 않는다(목록이 키로 이어 간다). 전체 다시 채우기만 `SetRangeAnchorKey`로 되살린다 — 키 찾기는 `OutputLogRowSource::FindRootIndex` 이분 탐색이다(줄 키는 (순서 번호, 줄 번호)라 보이는 순서로 커진다).
  - 전체 `Refilter`는 거르기·검색·분류 켜고 끄기·`ClearLog`·스타일·글꼴 언어가 바뀔 때만이다(UE `MarkMessagesCacheAsDirty`). 읽기 실패·`reset`도 전체다.
  - 덧붙이기는 목록 `RefreshItems`를, 전체는 `Refresh`를 부른다.
- `ListView::RefreshItems()`(UE `RequestListRefresh`):
  - 항목 수·순서가 바뀐 것을 받아들이되, 붙은 행 가운데 같은 키가 아직 있는 행은 반납하지 않고 둔다. 새 자리의 항목은 새로 묶는다.
  - 같은 키인데 `TableItem`이 다르면(목록 번호·깊이·펼침 등) `TableRowSource::UpdateRow(row, previous, item)`를 부른다. 기본은 `BindRow`다. `OutputLogRowSource`는 목록 번호만 다를 때 아무것도 하지 않는다(행 글은 키로 정해진다).
  - 키 찾기는 붙은 행 수만큼이다(보이는 행 — 항목 수 비례가 아니다). 남긴 행이든 아니든 `items_`에는 새 `TableItem`을 둔다(뒤의 `SetRowSelected`·`ReleaseRow`가 맞는 항목을 받는다).
  - 선택 정리(없어진 키)는 `Refresh`와 같이 선택이 있으면 항목 수 비례다. UE도 갱신마다 `UpdateSelectionSet`(SListView.h 1467–1508행, STableViewBase.cpp 439행)으로 O(N)이다 — 스펙 주의로 둔다. `IsSelected`가 배열을 훑는 것(Ctrl+A 뒤 행마다 O(선택 수))은 UE(TSet)보다 나쁘다 — 선택 집합 해시는 UB3 밖 후속이다.
  - 상태는 키로 이어 간다(UE가 항목을 쥐는 것과 같은 결과). 요청 항목·키보드 자리·범위 기준은 번호와 함께 키를 쥐고, `RefreshItems` 뒤 첫 사용(배치·키 이동·누름) 전에 키로 새 번호를 찾는다(`ListView::LocateItem` — 기본은 `TableRowSource::FindRootIndex`, 원본이 이분 탐색으로 재정의할 수 있고 트리는 펼친 행 목록을 훑는다). 빠진 키의 상태는 지운다. 누르고 있는 행 기록(`presses_`)은 키라 남은 행의 것을 둔다(반납한 행의 것만 지운다 — 로그가 흐르는 동안 누르던 클릭이 취소되지 않는다).
  - 다시 채움 뒤 배치 전에 온 입력(입력 처리기 안의 `Refresh`·`RefreshItems` 뒤 같은 프레임 입력)은 붙은 행·`first_`가 옛 항목 목록 기준이다. 붙은 행의 번호는 늘 `RowIndex`로 낸다 — 다시 채움이 걸려 있으면 행의 키로 찾고(빠진 키면 그 누름·초점을 무시), 아니면 `first_` + 행 자리다(행 누름·터치 놓기·키보드 자리의 초점 행·기준 없는 키 이동 시작). `SelectRange`는 범위 밖 번호를 InvalidArgument와 Error 로그로 거절한다(계약 위반 — 조용히 줄이지 않는다).
  - 키로 다시 찾는 비용: `ReanchorIndices`는 상태 셋, `RowIndex`는 입력 한 번에 하나를 `LocateItem`으로 찾는다 — 기본 원본은 항목 수 비례(선형)이고, 큰 원본은 `FindRootIndex`를 재정의한다(Output Log는 이분 탐색).
  - 고정 높이 목록은 요청 항목이 없으면 보던 맨 위 행 가운데 남은 첫 항목이 같은 자리에 오게 스크롤 위치를 옮긴 줄 수 × 행 높이만큼 고친다(0과 끝에서 막는다). 옛 줄은 지난 배치의 한 줄 항목 수로 낸다(폭이 바뀐 프레임의 타일). 찾기는 옛 창 앞뒤로 붙은 행 수만큼 넓힌 범위에서 하고, 없으면 마지막 붙은 행 하나만 `LocateItem`으로 찾는다(붙은 행마다 선형 찾기를 하지 않는다). 앞 항목이 빠져도 보던 글이 밀리지 않는다. 잰 높이 목록은 지금의 앞 기준 항목(anchor 키)이 같은 일을 한다. UE는 스크롤 위치가 항목 번호라 앞 항목이 빠지면 글이 밀린다 — Rocks가 낫게 둔 차이다(UE 목록에는 앞 버림 장면이 없어 UE 기준값 덤프 대상이 아니다).
  - 가상 함수다. `TreeView`는 재정의해 펼친 행 목록을 다시 만들게 한다(UE `STreeView::RequestTreeRefresh`). 배치 중에 부르면 `Refresh`처럼 배치 뒤로 미루고, 둘 다 걸렸으면 `Refresh`가 이긴다.
  - `ListViewStats`에 `itemRefreshes`(RefreshItems 수)와 `rowsKept`(유지한 행 수)를 더한다.
  - `Refresh`(UE `RebuildList`)는 지금 뜻 그대로다. 원본의 같은 키 내용이 바뀌어 행을 다시 묶어야 하면 `Refresh`를 쓴다.
- 시험:
  - sink `ReadSince`: 새 항목만, 덮어써 버린 항목의 가장 오래된 번호, `Clear` 뒤 reset, 할당 실패 때 out 그대로.
  - `OutputLog`: 새 줄 한 개에 다시 묶은 행이 끝 행 하나(셰이핑 수), 거르기·검색 변경은 전체, sink가 버린 앞 줄이 보이는 줄에서 빠짐, 앞 당기기 뒤 자리·선택 유지.
  - `ListView::RefreshItems`: 같은 키 행 인스턴스 유지, 목록 번호만 바뀐 행은 `UpdateRow`, 없어진 키 행은 반납. 앞 항목이 빠진 뒤 범위 기준(Shift 누름 범위)·키보드 자리(아래 이동)가 같은 항목, 누르고 있던 행의 클릭 알림, 맨 위 항목 자리 유지, 빠진 기준 키는 지움.
- `Editor` 장면: 측정 중 Output Log 목록이 `Refresh` 0, 만든 행 0, `RefreshItems`가 프레임 수 이상인지 본다(덧붙이기 판정 — 스크롤 장면의 "다시 쓴 행이 프레임 수 이상"과 다르다). 프레임당 할당 수는 결과에 적고, 한도는 UB3d 실측 전이라 아직 판정하지 않는다(항목 수 비례 재할당은 sink 시험 `RingLogSinkReadSinceGrowsTheOutputGeometrically`가 막는다).

#### UB3b 잰 높이 목록 위치 누적 트리

- UE: `STableViewBase`는 스크롤 위치를 항목 단위로 쥐어 보이는 행만 잰다. Rocks는 화소 단위 스크롤 API(`SetScrollOffset`·`ScrollOffset`)를 두므로 위치표를 증분으로 고친다.
- 항목 번호 위 누적 트리(Fenwick) 둘: 잰 높이 합 M, 잰 항목 수 C. 항목 i의 위 y = M(i) + e × (i − C(i))다(e = 추정 높이 — 바뀌어도 트리는 그대로).
  - 새로 잰 높이·바뀐 높이는 O(log N) 갱신이다. 오프셋에서 시작 줄 찾기는 트리 내림(마디 합 = M + e × (마디 길이 − C)) O(log N)이다.
  - 다시 짓기(O(N), `RebuildTops`로 센다)는 `Refresh`·`RefreshItems`·`SetRowHeightMode`·`InvalidateRowHeights`·항목 수 변경 때만이다. 다시 짓기는 칸마다 그 항목 값을 둔 뒤 부모 칸(i + lowbit(i))으로 더해 올린다(O(N)).
  - 배치 안 반복(잰 높이가 추정과 달라 보이는 행이 바뀜, 최대 세 번)은 트리를 고칠 뿐 다시 짓지 않는다. 보이는 행의 위치는 첫 행 위 y(트리 질의 한 번)에서 행 높이를 차례로 더해 낸다.
  - 앞 기준 항목(anchor)은 번호와 키를 같이 쥐고, 그 번호의 키가 같으면 찾지 않는다(아니면 `LocateItem`).
- 시험: 무작위 높이에서 위치·시작 줄·끝이 단순 합과 같다, 스크롤만 하면 `RebuildTops` 0, 높이가 바뀐 행 뒤 위치. 높이와 오프셋은 정확히 표현되는 값(1/4 px 격자)으로 고른다 — 트리 부분합은 차례 합과 더하는 순서가 달라 double 마지막 bit가 다를 수 있고, 경계(`top <= offset`)에 걸리면 시작 줄이 하나 달라진다.
- `VirtualList`: `MeasuredList` 세 크기 모두 `RebuildTops` 0.
- 할당 수(결정 — 권장안): 50.5절의 100개 6000 대 1만·100만 6002는 잰 높이 표(`measured_`, 키별 HashMap)가 새 키를 잴 때 두 배로 자란 것이다. 장면은 끝에 닿으면 되돌아가므로 100개는 데움 동안 키 100개를 다 재어 측정 중에 표가 자라지 않고, 큰 목록은 측정 중에도 새 키를 잰다. 시험(`UiFramework_ListMeasuredScrollWorkIsIndependentOfItemCount` — 세 크기 모두 처음부터 같은 거리를 내림)에서는 세 크기 할당이 같다.
  - 표 자리를 항목 수만큼 미리 잡으면 100만 항목에 수십 MB(칸 200만 × 수십 B)를 늘 쥔다. 번호별 float 배열은 4 MB지만 번호가 바뀌는 `RefreshItems`마다 다시 맞춰야 한다(트리 둘은 이미 100만 항목에 12 MB). 표는 잰(본) 키 수에 비례하고 항목 수와 무관해 그대로 둔다. 상한은 없다 — 100만 목록을 끝까지 훑으면 키 100만 개다(UE는 잰 높이를 쥐지 않고 보이는 행만 잰다 — 스크롤 위치가 항목 단위라 필요 없다).
  - 배치 안 높이는 번호가 아니라 키로 찾는다(요청 항목은 요청 키, 붙은 행은 행의 키). 행 묶기 콜백이 배치 중에 원본을 줄여도(26.10절) 원본의 지금 항목 수 밖을 읽지 않는다.
  - `ListViewStats::heightCacheGrowths`(표 용량이 바뀐 삽입 수 — 할당 하나)를 센다. 크기별 할당 비교는 `allocations − heightCacheGrowths`로 한다. 결과 JSON·로그에 성장 수를 적는다.

#### UB3c 실행기 CPU 부하 확인

- PlatformBase `Platform/Clock.h`에 `platform::QueryCpuTimes(CpuTimes&)`를 둔다(명령어 확장 감지용 `Cpu.h`가 아니라 시간 쪽 헤더 — UE 대응은 `FPlatformTime::GetCPUTime`, WindowsPlatformTime.cpp 112행): 기계 전체 바쁜 시간·전체 시간과 이 프로세스 CPU 시간(100 ns 단위 누적). 결과는 `CpuTimesQuery`(Ok·Unsupported·Failed)다 — PlatformBase에는 `Result`가 없다. Windows는 `GetSystemTimes`·`GetProcessTimes`다 — `GetSystemTimes`의 kernel 값에 idle이 들어 있어 바쁜 시간 = kernel − idle + user다(kernel < idle이면 Failed). 활성 프로세서 그룹이 여럿(논리 코어 64개 초과)이면 Unsupported다 — 기계 전체 값이 모든 그룹을 합하는지 확인하지 못했다(판정 기계는 논리 코어 20개, 그룹 하나). 다른 플랫폼은 Unsupported이고 실행기는 경고를 실행에 한 번 남기고 진행한다(잠금 확인과 같다 — UT3 판정은 Win64). Failed는 Error다.
- 다른 프로세스 부하 = (Δ전체 바쁨 − Δ이 프로세스) ÷ Δ전체다(`UiBudgetAnalysis/BudgetCpuLoad.h`의 `BudgetOtherCpuLoad` — Δ전체가 0이면 0, 0–1로 자름). 경우 평균은 잠깐 몰린 빌드를 가리므로 프레임 경계에서(sleep 없이) 250 ms가 지났으면 읽어 그 구간 부하의 최대도 낸다. 프레임 수가 아니라 시간으로 나눈 것은 프레임 빈도가 장면마다 달라 짧은 구간이 OS 갱신 단위(15.6 ms)에 흔들리기 때문이다. 간격을 채우지 못한 끝 구간은 평균에만 들어가고, 채운 구간이 없으면 최대는 평균이다.
- 평균이나 구간 최대가 `BudgetOtherCpuLoadLimit`(0.10)를 넘으면 그 경우를 거절한다(Busy와 Error, 종료 코드 1). 측정 프레임의 값은 결과 JSON 경우마다 `otherCpuLoad`·`otherCpuLoadPeak`·`otherCpuLoadIntervals`(채운 구간 수 — 0이면 최대는 평균)·`otherCpuLoadWindowMs`(창 길이)로(읽지 못한 플랫폼은 null) 적고 로그에도 남긴다.
- DWM(창 합성)과 백신 검사(trace 파일 쓰기 검사 등)도 "다른 프로세스"로 센다 — 결과 해석 때 그렇게 읽는다.
- 측정 전 확인은 1초 sleep 대신 데움 프레임 동안 같은 값을 잰다(sleep으로 기다리지 않고 프레임을 더 돈다). 장면 데움 120프레임이 1초보다 짧으면 1초가 될 때까지 장면 갱신 없는 빈 프레임(`windows.Step`·통지·표본만)을 더 돈다 — vsync가 꺼져 `Game`·`VirtualList`의 120프레임은 0.1–0.3 s라 250 ms 구간을 못 채운다. 빈 프레임은 장면 상태와 장면 프레임 번호를 바꾸지 않아 측정 첫 프레임의 장면 상태가 시간과 무관하다(크기끼리 같은 횟수 단언이 기대는 결정성). 부하를 읽지 못하는 플랫폼·기계는 늘리지 않는다(확인 창이 필요 없다). 빈 프레임 수는 결과 JSON 경우마다 `warmupIdleFrames`로 적는다. 넘으면 측정 전에 거절한다.
- 표본 규칙(구간 경계·짧은 끝 구간·채운 구간 없음·한도 판정)은 UiBudgetAnalysis `BudgetCpuLoadWatch.h`의 누적기 `BudgetCpuLoadWatch`(`Start`·`Due`·`Sample`·`Finish` — 시간과 CPU 시간을 인자로 받는다)와 `BudgetCpuLoadExceedsLimit`에 두고 주입 값으로 시험한다(시간에 기대지 않음 — `UiBudgetAnalysis_CpuLoad*`). 실행기는 OS 값을 읽어 넘기고 거절(Busy·Error)만 한다.
- UE 기준값 실행 스크립트도 같은 값을 PowerShell로 재서 기록한다(scratchpad 도구 — 저장소 밖). UE 쪽은 측정 전 확인이 없다: 창이 1920×1080이 된 때부터 측정 끝 표시까지(데움 120프레임과 측정 600프레임 전체)를 한 창으로 같은 250 ms 구간 최대와 평균을 내고 한도를 넘으면 그 기준값을 버리고 다시 잰다. UE 에디터 프로세스(UnrealEditor 전부)의 시간을 "이 프로세스"로 뺀다.
  - 구간 최대(개정 14 — 결정): UE 쪽은 구간 최대를 프로세스별 CPU 시간 증가의 합(UnrealEditor와 측정 도구 자신을 뺀 모든 프로세스)으로 본다. 평균은 위 식 그대로다. UB3d에서 기계 전체 식의 250 ms 최대가 다섯 번 모두 0.19–0.27이었는데, 다섯 번째 실행의 같은 구간들을 프로세스별로 보면 다른 프로세스 합의 최대가 0.099였다. 차이는 어느 프로세스에도 속하지 않는 커널 시간(인터럽트·DPC)이다. UE가 30초 동안 GPU를 돌리고 수백 MB trace를 쓰며 내는 것이라 다른 세션의 일이 아니다. Rocks 실행기는 그대로다(측정 프레임이 1초 안팎이라 같은 튐에 걸리지 않았다).

#### UB3d 최종 측정

- 모든 세션에 빌드·시험 멈춤을 공지한다(약 30분). 부하가 낮게 머무는 것을 본 뒤 Rocks `Game`·`Editor`·`VirtualList`와 UE 기준값을 이어서 잰다. 끝나면 재개를 공지한다.
- 경과(2026-12-16):
  - 멈춤 공지 뒤에도 다른 프로세스 부하가 10–15%였다. 측정 중 프로세스별 CPU 증가를 재어 원인을 찾았다: 끝나지 않은 `python -`(표준 입력을 기다리며 코어 하나를 씀 — 기계 전체의 5%) 두 개와 멈춤 중 시작된 빌드 하나다. 각 세션에 알려 멈췄다.
  - Rocks 세 장면은 16:58–16:59에 통과했다(실행기 부하 확인이 그 전 시도들을 거절했다).
  - UE 기준값은 다섯 번 쟀다. 첫째는 측정 중 Docker를 꺼 부하가 0.62까지 튀어 버렸다. 둘째·셋째는 평균이 한도 안이고 구간 최대만 넘었다. 넷째는 새로 걸린 `python -` 때문에 평균도 넘었다. 다섯째(평균 0.062, 프로세스별 구간 최대 0.099)를 기준값으로 쓴다(UB3c "구간 최대" 결정).
  - 재개 공지는 17:21이다(약 50분 멈춤).
- 50.5절을 확정 값으로 바꾸고, `Editor` 목표 판단을 확정한다. 넘는 장면이 남으면 원인을 단계별로 재서 다시 설계한다(멈춤은 다시 공지).
