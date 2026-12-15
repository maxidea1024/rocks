## 50. UT3 판정과 예산 측정(UB)

- 상태: 개정 6(2026-12-16).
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
  - UB1 코드·시험이 들어갔다. 측정은 50.5절(화면 잠김으로 대기).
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
| 예산 측정(21.5절) | **빈자리** | UI 프레임 비용을 재는 장치가 `--frame-stats`뿐이다(60프레임 평균 로그 — 진단용). 백분위·고정 장면·GPU 시간·목표 대조가 없다(50.2절 UB) |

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

빈자리(예산 측정)를 UB로 채우고 UV9 명령 시험을 더하면 9장 UT3를 완료로 적는다.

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
- 앞 120프레임은 데움으로 버린다(글리프·아이콘 atlas·표면 첫 생성). 다음 600프레임을 잰다. `--budget-frames=`로 바꿀 수 있다.

**실행 조건.** 아래 조건을 시작 때 확인하고, 하나라도 어기면 측정하지 않고 Error로 끝난다(종료 코드 1). 조용히 다른 조건으로 재지 않는다.
- 빌드 구성: Development다. 컴파일 정의로 확인하고, Debug·Release면 거절한다. Debug 숫자는 판정에 쓰지 않는다.
- 장치: 하드웨어 adapter다. `DeviceInfo`가 소프트웨어 장치(WARP·lavapipe)면 거절한다.
- 장치 timestamp: `GpuTrace` queue의 timing이 거짓이면(timestamp·calibration 미지원) 거절한다(UB2부터).
- 창:
  - 프로세스 DPI 인식을 켠다(`EnableHighDpiAwareness` — 지금 `Main.cpp` 474–476행은 offscreen 모드가 아닐 때만 켠다. `--budget`은 offscreen이 아니므로 켜진다).
  - 창을 둔 모니터의 배율이 1이어야 한다.
  - 작업 영역이 1920×1080 이상이어야 한다.
  - 창 client 크기가 1920×1080 논리 화소로 잡혔는지를 첫 측정 프레임에서 다시 본다.
- 표시: 창 표면은 vsync 없음이다(`UiWindowSurfaceDesc::vsync = false` — 기본값). `UiWindowSet`이 창 표면을 이 기본값으로 만든다(창 집합에는 따로 넣는 자리가 없어 기본값에 기댄다). present가 화면 갱신을 기다리지 않는다.
- 세션: 화면 잠금(LogonUI) 중이면 거절한다. 잠금 중에는 창 present가 막혀 시간이 늘어난다. Windows `WTSQuerySessionInformationW(WTSSessionInfoEx)`의 `SessionFlags`가 잠금이면 거절하고, 경우마다 측정이 끝난 뒤에도 다시 본다(측정 중에 잠겼다 풀린 경우를 잡는다 — 경우 사이 간격보다 짧은 잠금은 잡지 못한다). 확인은 PlatformWindow `QueryDesktopSessionLocked`다.
  - Windows 10 이상의 플래그 뜻이다(Windows 7은 LOCK·UNLOCK이 반대다 — 엔진은 Windows 10 이상만 지원한다).
  - 다른 플랫폼은 Unsupported다. 실행기는 경고를 남기고 진행한다(UT3 판정은 Win64 — 50.4절).
  - 화면 보호기가 아니라 세션 연결 끊김(원격 연결 종료)도 잠금으로 보인다.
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
  - 장치(backend·adapter)·빌드 구성·lane 방식·데움·측정 프레임 수·창 크기·배율
  - 드라이버 버전은 `DeviceInfo`에 없어 JSON에 쓰지 않는다. 50.5절 기록에 손으로 적는다.
  - 보이는 Element 수(아래 정의)
  - 게임 lane 단계별·합계 p50·p95·최대, `SlotWait`
  - 렌더 lane UI CPU·짓기·실행 잔여의 p50·p95·최대
  - `ModelUpdate`의 p50·p95·최대
  - GPU 바쁜 시간 p50·p95·최대, 프레임 간격 p50·p95(참고), pass별 GPU p95, K, timestamp 무효 수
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
  - 보이는 Element 500개다. 격자 칸 100개를 `UniformGrid`에 둔다. 칸마다 다섯 개다: 이름 `TextLabel`·값 `TextLabel`·`ProgressBar`·아이콘 `Image`·`Button`(배경만 — 글 없는 아이콘 단추).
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
  - 창이 1920×1080 client가 된 뒤 데움 120프레임, 측정 600프레임을 trace 영역 `UiBudget`(`Trace.RegionBegin`·`RegionEnd`)으로 표시한다. 에디터 실행 인자는 `-trace=cpu,gpu,frame -statnamedevents`다(배경 절전·vsync 끔).
  - UnrealInsights `TimingInsights.ExportTimingEvents -region=UiBudget`로 구간을 CSV로 내보내 프레임마다 합한 뒤 p50·p95·최대를 낸다.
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
| UB3 | 목표를 넘은 항목의 원인 측정·고침(필요할 때만 — 넘지 않으면 비운다) | 모든 장면이 목표 안 |

- 순서는 UB1 → UB2 → UB3이다. 단계마다 리뷰어 하나가 확인한다.
- 끝나면 50.1절 표의 두 행(UV9 명령 부분·예산 측정)을 "통과"로 고친다. 9장 UT3는 완료로 적는다.

### 50.4 UT3 밖으로 남기는 것

- **Mac·Metal 측정.** 플랫폼 단계(Mac 빌드 환경)에서 같은 장면을 돌린다. UT3 판정은 Win64 하드웨어 기준이다. 이 기계에서는 D3D11 NVIDIA GeForce GTX 1060 3GB이고, 드라이버는 50.5절 기록에 적는다(드라이버 560.94).
- **Widget 층 다시 재기.** UT5(위 "Element 층 부분집합").

### 50.5 측정 기록

- 기계: Windows 11, 모니터 3440×1440(배율 1, 작업 영역 3440×1392), D3D11 NVIDIA GeForce GTX 1060 3GB, 드라이버 560.94. UiDemo Development, lane Thread.
- 실행: `UiDemo --budget=Game`·`--budget=Editor`·`--budget=VirtualList`(작업 디렉터리 = 저장소 루트). 결과 `Saved/UiDemo/Budget/<장면>.json`·`.rtrace`.
- UB1 CPU 측정: **대기**. 2026-12-16 06:08 첫 실행에서 실행 조건 확인이 "세션 잠김"으로 거절했다(세션 1 연결 끊김, LogonUI 실행 중). 잠금이 풀리면 세 장면과 UE 기준값을 재서 이 절에 적는다.
