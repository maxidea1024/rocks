## 50. UT3 판정과 예산 측정(UB)

- 상태: 개정 2(2026-12-16).
  - 개정 1: 49장 UO1–UO3로 UT2가 끝난 뒤, 9장 UT3의 완료 조건과 범위를 지금 코드·시험과 맞춰 본 판정이다. 완료 조건은 에디터 규모 Element 수에서 레이아웃·그리기 예산 측정과 UV9 독·명령 부분이다. 범위는 UiFramework 표준 Element와 ToolElements 독·색 선택·메뉴 막대·툴바다. 빈자리(예산 측정)의 설계도 담았다.
  - 개정 2(26c3fffaf 리뷰 반영):
    - GPU 측정 경로: UI 렌더러가 RenderGraph에 `GpuTrace`를 넘기고 trace 파일을 TraceAnalysis로 읽는다.
    - CPU 측정 경계: 게임 lane과 렌더 lane을 따로 판정한다. slot 대기는 뺀다. vsync는 끈다.
    - 판정 표 근거를 고쳤다. UV9 명령 부분을 "부분"으로 내리고 시험 보강을 UB1에 넣었다.
    - Element 층 부분집합이라고 적었다. 실행 조건을 강제한다.
    - VirtualList는 결정적 횟수를 주 판정으로 삼는다.
  - 설계만 있다.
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
| 명령 | 통과 | `Application/Commands.h`·`Menus/CommandDelegates.h`. 시험 `CommandsTests`(7 — `UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers`·`UiFramework_BindingManagerSetsSlotsFindsChordsAndRoundTripsJson5`·`UiFramework_CommandsCommandKeyRunsControlShortcutOnMac`)·`KeyChordTextTests`. 바인딩 편집 UI는 ToolElements `ToolElements_CommandBindingTable*`(6) |
| 독 배치와 저장 | 통과 | ToolElements `DockManager`. 시험 `DockManagerTests`(11 — `ToolElements_DockTransferAndRestorePreserveOpenTabs`·`ToolElements_DockRestoreSkipsUnknownTabs`·`ToolElements_DockRestoreKeepsLayoutWhenNoTabRemains`, 형식·배치 버전 거절)·`DockClosedPlaceTests` |
| 색 선택 | 통과 | ToolElements `ColorPicker`·`ColorWheel`·`ColorSpectrum`·`ColorThemeBar`·`EyeDropperButton`. 시험 `ColorPickerTests`·`ColorAreaTests`·`ColorSliderTests`·`ColorThemeBarTests`·`ColorThemeStoreTests`·`ColorPaletteComboTests`·`EyeDropperButtonTests` |
| 메뉴 막대·툴바 | 통과 | ToolElements `MenuBar`·`ToolBar`. 시험 `MenuBarTests`(22)·`ToolBarTests`(15)·UiFramework `ToolBarFoundationTests` |
| UV9 독 부분(배치 저장·복원·버전 올림) | 통과 | 위 독 시험. `layoutVersion`이 다르면 저장본을 버리고 기본 배치로 간다(`DockManager::RestoreLayout`). Strata 배치 파일은 시험 `LayoutFile_VersionChangedIsOverwritten`(EditorFramework `LayoutFileTests.cpp` 134행) |
| UV9 명령 부분(단축키 처리 순서·미처리 키의 전역 명령) | **부분**(UB1에서 시험 보강) | `UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers`는 "focus 경로의 명령 목록이 전역보다 먼저"와 "경로가 처리하지 않은 키는 전역"을 본다. "초점 Element가 키를 처리하면 같은 키의 전역 명령이 돌지 않는다"는 시험이 없다(아래) |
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
  - 글이 있는 `EditableText`에 초점을 두고 Delete를 보낸다. 글자가 지워지고 전역 명령은 돌지 않는다.
  - 같은 Delete를 키를 처리하지 않는 `Button`에 초점을 두고 보내면 전역 명령이 돈다.
- 이 시험이 통과하면 행을 "통과"로 적는다.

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
- 표시: 창 표면은 vsync 없음이다(`UiWindowSurfaceDesc::vsync = false` — 기본값). `--budget`이 이 값을 명시로 넣는다. present가 화면 갱신을 기다리지 않는다.
- 세션: 화면 잠금(LogonUI) 중이면 거절한다. 잠금 중에는 창 present가 막혀 시간이 늘어난다. Windows `WTSQuerySessionInformationW(WTSSessionInfoEx)`의 `SessionFlags`가 잠금이면 거절하고, 측정이 끝난 뒤에도 다시 본다. 확인 코드는 UiDemo의 Windows 전용 파일에 둔다.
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
- 게임 lane UI CPU는 Input·Layout·Record·PaintCache·Regions·Batch·Submit의 합이다. `SlotWait`은 넣지 않는다.
  - `SlotWait`은 따로 p50·p95·최대를 보고한다.
  - p95가 크면 렌더 lane이나 GPU가 병목이라는 신호다. 예산 판정에는 쓰지 않는다.

**렌더 lane.**
- `UiLaneRenderer::Render` 전체를 trace CPU 구간 `UiLaneRender`로 감싼다(UE `Slate::DrawWindow_RenderThread` 대응).
- 이 구간에 드는 것:
  - 셰이더 교체 확인
  - 대상마다 그래프 짓기·실행(명령 기록)
  - 장치 제출·present(`RenderGraph` 실행 안의 `Device::EndFrame`)
- vsync가 꺼져 있으므로 present는 화면 갱신을 기다리지 않는다. 장치 queue가 차서 막히는 시간은 이 값에 남는다. 그래프 pass별 CPU 구간(RenderGraph가 이미 남긴다)으로 원인을 나눈다.
- 프레임마다 `UiLaneRender` 구간 길이를 표본으로 삼는다.

**trace 세션.**
- `--budget`은 UiDemo 안에서 `TraceSession`을 연다. 방식은 Sandbox `EngineHost.cpp`와 같은 설정이고, writer는 Thread 모드다. 아래 채널을 켠다.
  - CPU 구간 채널
  - GPU 채널 "gpu"(UB2 — `RegisterGpuTraceTypes`)
- 출력은 `Saved/UiDemo/Budget/<장면>.rtrace`다(`AttachFileOutput`). 측정이 끝나면 세션을 멈춘다.
- 파일을 TraceAnalysis `TraceModel::Build`로 읽는다. CPU 구간·GPU 구간·GPU 프레임을 꺼낸다.
- UiDemo는 TraceAnalysis(Core Developer 모듈)에 의존을 더한다(Sandbox·Commandlet과 같다).
- 파일은 결과와 함께 남긴다. 숫자가 이상하면 같은 파일을 trace 도구로 본다.

**판정.** 게임 lane UI CPU p95와 렌더 lane `UiLaneRender` p95를 각각 목표와 비교한다. 둘 다 목표 안이어야 통과다. UE도 게임 스레드와 렌더 스레드 통계를 따로 본다.

#### GPU 측정

- RenderGraph는 이미 GPU 계측을 갖는다.
  - `RenderGraphDesc::trace`(`GpuTrace*`)를 주면 그래프가 `GpuTrace::BeginFrame`·`EndFrame`을 부른다(`GraphExecute.cpp` 262·1150행).
  - pass마다 `GpuScope`를 연다(1269·1306행).
- UI 렌더러는 지금 `MakeRenderGraphDesc(context, *pool_)`로 trace 없이 그래프를 짓는다.
- UB2가 하는 일:
  - `UiLaneRenderer`에 `SetGpuTrace(render::GpuTrace*)`를 둔다. 장부는 host가 갖고, lane보다 오래 산다. 이 렌더러가 짓는 그래프에 그 장부를 넘긴다.
  - `StandaloneUiLaneProcessor`가 그 설정을 내준다.
  - `--budget`이 장부를 만들어 lane 시작 전에 넣는다.
  - RenderBase는 바꾸지 않는다. 장부·`GpuScope`·`Consume`은 렌더 세션의 기존 공개 API다.
- 완료 통지:
  - `GpuTrace::Consume`은 lane 통지(`RenderNoticeKind::GpuTimestamp`)를 받아 끝난 구간을 trace에 쓴다.
  - UiDemo에서 UI lane 통지를 가져가는 쪽은 하나뿐이어야 한다(`GalleryMaterials::Tick` 주석). `--budget`은 갤러리를 띄우지 않으므로 budget 실행기가 유일한 소비자다.
  - 실행기는 프레임마다 `Notices().TakeAll` 뒤 `Consume`을 부른다.
  - 측정이 끝나면 `PostMarker`·`WaitMarker`로 lane을 비운다. 다음에 남은 통지를 `Consume`하고 trace를 멈춘다. 시간으로 기다리지 않는다.
- 값:
  - 프레임 GPU 시간은 `TraceModelGpuFrame`(queue의 프레임 시작·끝 timestamp)의 `endTick − beginTick`이다.
  - 한 프레임에 그래프가 여럿이면(창·대상마다 하나) 같은 프레임 번호의 길이를 더한다.
  - pass별 GPU 구간(`TraceModelGpuScope` — `UiSceneBatch`·`UiSurface`·`UiTarget`·`UiWindowPresent` 등)은 원인 찾기용으로 결과에 함께 쓴다.
  - 측정 프레임 범위(데움 뒤 600프레임)의 프레임 번호만 쓴다.
  - 측정 범위의 프레임 가운데 GPU 프레임이 없는 프레임이 있으면 Error다. 값을 추정하지 않는다.
- UB2 시험(EngineTests — 시간에 기대지 않음):
  - 가짜 장치(RenderBase 시험의 `RecordingDevice`처럼 timestamp를 정해 돌려주는 장치)로 UI 렌더러가 그래프를 실행한다.
  - 통지를 `Consume`한 trace를 `TraceModel`로 읽으면 UI pass 이름의 GPU 구간과 프레임이 나온다.
  - 장부를 넣지 않으면 GPU 구간이 없다.
  - 측정 집계 함수(프레임 번호로 맞춤·여러 그래프 합·빠진 프레임 Error)는 주입한 `TraceModelGpuFrame` 배열로 시험한다.

#### 결과

- `Saved/UiDemo/Budget/<장면>.json`(도구가 쓰는 파일 — JSON)에 아래를 쓴다.
  - 장치(backend·adapter·드라이버 버전)·빌드 구성·lane 방식·프레임 수·창 크기·배율
  - 보이는 Element 수(아래 정의)
  - 게임 lane 단계별·합계 p50·p95·최대, `SlotWait`
  - 렌더 lane `UiLaneRender` p50·p95·최대
  - GPU p50·p95·최대와 pass별 GPU p95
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
  - 측정 첫 프레임에 창의 Element 나무를 훑는다.
  - 셈에 넣는 Element: 그리기 목록에 자기 그리기를 하나 이상 낸 잎 Element다. 예: `TextLabel`·`ProgressBar`·`Image`·`Button`의 배경. 창 안에 보이는 것만 센다.
  - 셈에서 빼는 Element: 자식을 배치하기만 하고 자기 그리기가 없는 패널(`UniformGrid`·`Frame` 등).
  - 단추 안 글처럼 자식이 따로 그리면 각각 센다.
  - 셈은 기록 단계의 Element 그리기 수로 한다. `ElementPaintCache` 항목 수가 아니다(cache root만 항목을 가진다).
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
  - `ListView`와 `TreeView` 각각 item 100·1만·100만이다. 같은 보이는 줄 수에서 프레임마다 한 줄씩 스크롤한다.
  - 판정의 중심은 결정적 횟수다. 시간은 보조다.
  - 횟수는 측정 범위에서 센다. `ListView`·`TreeView`가 진단 횟수(`ListViewStats`)를 내준다(UB1에서 더한다).
    - 만든 줄 수(새 줄 Element 생성)
    - 다시 쓴 줄 수(재사용)
    - `Refresh` 호출 수
    - `RebuildTops` 호출 수
    - `TreeView::RebuildHierarchy` 호출 수
    - 장면 allocator를 감싼 세는 allocator의 할당 횟수
  - 횟수 판정(시험과 같은 성질 — 기계마다 같다):
    - 세 크기에서 만든 줄 수·다시 쓴 줄 수·할당 횟수가 같다.
    - 스크롤 중 `Refresh`·`RebuildTops`·`RebuildHierarchy`가 0번이다. 셋은 item 수에 비례하는(O(N)) 작업이다.
  - 시간 판정(보조):
    - item 100만의 게임 lane UI CPU p95 ≤ item 100의 p95 × 1.25 + 0.05 ms다.
    - 0.05 ms는 짧은 시간에서 비가 흔들리는 것을 막는 절대 여유다.

#### 목표

목표는 초기값이다. 측정 후 확정하고, 바꿀 때는 개정한다.
- `Game`: 21.5절 수치다.
  - 게임 lane UI CPU p95 ≤ 1 ms
  - 렌더 lane `UiLaneRender` p95 ≤ 1 ms
  - GPU p95 ≤ 0.75 ms
- `Editor`:
  - 게임 lane UI CPU p95 ≤ 4 ms
  - 렌더 lane p95 ≤ 2 ms
  - GPU p95 ≤ 1.5 ms
  - 근거: 1080p 한 창이다. 60 Hz 프레임 16.6 ms의 1/4 이하를 에디터 UI에 준다. UE에는 정한 수치 목표가 없어 Rocks가 정한다. 20.12절 차이 목록에 적는다.
- `VirtualList`: 위 횟수 판정과 시간 판정.

#### UE 기준값

- UB1 측정 때 UE 5.8 에디터에서 비교 기준을 한 번 잰다.
  - 같은 크기 창(1920×1080, 배율 1, Development 에디터)에서 기본 레벨 편집기 배치를 둔다.
  - Outliner에 액터 1만, Details 패널을 펼치고, Output Log에 줄 1만을 둔다.
  - `stat slate`의 `STAT_SlateTickTime`·`STAT_SlateDrawWindowTime`, `Slate::DrawWindow_RenderThread`, GPU `SlateUI`를 적는다.
- UE 에디터는 이미 설치·빌드되어 있다. 값은 목표가 아니라 `Editor` 목표의 타당성 근거로 이 장에 적는다.

#### 넘을 때

- 목표를 넘으면 단계별 숫자로 원인을 찾는다(기억 규칙 — 구간별 측정). 고친 뒤 다시 잰다.
- 원인과 고침은 이 장 개정으로 적는다.
- 목표 자체를 바꾸려면 측정 근거(위 UE 기준값 등)를 적는다.
- 후보(UB3에서 숫자로 판단 — 넘지 않으면 하지 않는다):
  - 창 전체 cache(global invalidation — 3장 UD11, UE처럼 기본 꺼짐). `Editor` 장면이 목표를 넘고 원인이 배치·기록 단계일 때 켜기를 판단한다.
  - UI 정점·index의 바뀐 범위 갱신(18.4절 — 지금은 대상마다 매 프레임 전체를 올린다). 렌더 lane `UiLaneRender`나 GPU가 넘고 원인이 업로드일 때 판단한다.

### 50.3 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UB1 | `FrameStats` 표본 모드(단계별 p50·p95·최대)와 `SlotWait` 단계, `LaneUiRenderer` 대기 시간, `UiLaneRender` CPU 구간. `UiDemo --budget=`·`--budget-frames=`: 실행 조건 확인, trace 세션·파일, 데움·측정, 결과 JSON·로그·종료 코드. 장면 `Game`·`Editor`·`VirtualList`, 보이는 Element 수, `ListViewStats`·세는 allocator. CPU 목표 대조. 시험 `UiFramework_CommandsHandledKeyBlocksGlobal`. UE 5.8 기준값 측정 | `FrameStats` 백분위 시험(주입 표본 — 시간에 기대지 않음). `ListViewStats` 시험(스크롤이 `Refresh`·`RebuildTops`·`RebuildHierarchy`를 부르지 않음). 명령 시험 통과. 세 장면 CPU 측정과 UE 기준값을 이 장에 적음 |
| UB2 | `UiLaneRenderer::SetGpuTrace`(그래프에 장부를 넘김)·`StandaloneUiLaneProcessor` 연결, budget 실행기의 통지 `Consume`·끝의 marker 대기, trace의 GPU 프레임·pass 집계, timestamp 미지원 거절, GPU 목표 대조 | UI 렌더러 GPU 구간 시험(가짜 timestamp 장치 → `TraceModel`에 UI pass GPU 구간), 집계 시험(주입 GPU 프레임 — 맞춤·합·빠진 프레임 Error). 세 장면 GPU 측정을 이 장에 적음 |
| UB3 | 목표를 넘은 항목의 원인 측정·고침(필요할 때만 — 넘지 않으면 비운다) | 모든 장면이 목표 안 |

- 순서는 UB1 → UB2 → UB3이다. 단계마다 리뷰어 하나가 확인한다.
- 끝나면 50.1절 표의 두 행(UV9 명령 부분·예산 측정)을 "통과"로 고친다. 9장 UT3는 완료로 적는다.

### 50.4 UT3 밖으로 남기는 것

- **Mac·Metal 측정.** 플랫폼 단계(Mac 빌드 환경)에서 같은 장면을 돌린다. UT3 판정은 Win64 하드웨어 기준이다. 이 기계에서는 D3D11 NVIDIA GeForce GTX 1060 3GB이고, 드라이버는 결과 JSON에 적는다.
- **Widget 층 다시 재기.** UT5(위 "Element 층 부분집합").
