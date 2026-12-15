## 50. UT3 판정과 예산 측정(UB)

- 상태: 개정 1(2026-12-16 — 49장 UO1–UO3로 UT2가 끝난 뒤 9장 UT3 완료 조건(에디터 규모 Element 수에서 레이아웃·그리기 예산 측정, UV9 독·명령 부분)과 범위(UiFramework 표준 Element, ToolElements 독·색 선택·메뉴 막대·툴바)를 지금 코드·시험과 맞춰 본 판정과 빈자리(예산 측정)의 설계). 설계만 있다.
- 근거: 9장 UT3 행, 8장 UV9, [엔진 구현 계획](../EngineImplementationPlan.ko.md) 21.5절(500개 visible widget·초당 100번 model update에서 UI CPU p95 ≤1 ms·GPU p95 ≤0.75 ms, virtual list 비용은 전체 item 수가 아니라 visible 수에 비례), 19.5절 `--frame-stats`(`FrameStats` 단계). UE 기준은 5.8(`C:\github\UnrealEngine`, 읽기만)이다.
- 9장 UT3 행의 옛 표기 "UR3"은 10장 위험 표의 UR3(이중 작성 비용)이 아니라 위 21.5절 예산을 가리켰다. 9장 행을 "21.5절 — 50장 UB"로 고쳤다.

### 50.1 판정(2026-12-16)

"통과"는 근거 시험이 지금 EngineTests·EditorTests·UiDemo self-test에서 통과한다는 뜻이다(2026-12-16 UO3c 뒤 실행 — UiFramework_ 679, ToolElements 256).

| 항목 | 판정 | 근거 |
|---|---|---|
| 텍스트 편집 | 통과 | `EditableText`·`EditableTextBox`·`SearchBox`·`SuggestionTextBox`·`InlineEditableText`. 시험 `EditableTextTests`(36)·`EditableTextCaretTests`·`SearchBoxTests`·ToolElements `InlineEditableTextTests`, IME는 49.3절 UO2b |
| 목록·트리 가상화 | 통과(비용 비례는 50.2절) | `ListView`·`TreeView`·`TileView`·`HeaderRow`. 시험 `ListViewTests`(23 — `UiFramework_ListRecyclesVisibleRowsAndReleasesFocus`·`UiFramework_ListNavigationRealizesOnlyRequestedRowsAndKeepsSelectionByKey`)·`TreeViewKeyTests`·`EditorBasicsTests` 트리 항목·`HeaderRowTests`. 보이는 줄만 만드는지는 시험하지만, 비용이 item 수와 무관한지는 재지 않았다 |
| 스크롤 | 통과 | `ScrollView`·`ScrollBar`. 시험 `ScrollBarPolicyTests`·`ScrollViewInputTests`·`TouchPanTests` |
| 콤보 | 통과 | `ComboBox`·`ComboButton`·`EditableComboBox`·`TextComboBox`·ToolElements `SearchableComboBox`. 시험 `ComboFilterTests`·`ComboStyleTests`·`SearchableComboBoxTests` |
| 숫자 입력 | 통과 | `SpinBox`·`NumericEntryBox`·`VectorInputBox`·`RotatorInputBox`·단위(`Numeric/`). 시험 `SpinBoxTests`(13)·`NumericEntryBoxTests`·`NumericFormatTests`·`NumericUnitTests`·`VectorInputBoxTests`·`RotatorInputBoxTests`·ToolElements `TransformInputTests` |
| 메뉴 | 통과 | `MenuBuilder`·`MenuPanel`·`MenuAnchor`. 시험 `MenuTests`·`MenuOutsidePressTests`·`PopupWorkAreaTests`(14) |
| tooltip | 통과 | `ToolTip`·`TextToolTip`. 시험 `ToolTipTests`(14) |
| 알림 | 통과 | `NotificationList`·`NotificationItem`. 시험 `NotificationTests`(9) |
| viewport Element | 통과 | `Effects/Viewport.h`·`ViewportSource`. 시험 UiCore `RenderContractTests`, UiRender viewport 합성(9.1절 UW6), Strata 뷰포트(Strata ST9 — 렌더 RS14) |
| 명령 | 통과 | `Application/Commands.h`·`Menus/CommandDelegates.h`. 시험 `CommandsTests`(7 — `UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers`, `UiFramework_BindingManagerSetsSlotsFindsChordsAndRoundTripsJson5`, `UiFramework_CommandsCommandKeyRunsControlShortcutOnMac`)·`KeyChordTextTests` |
| 독 배치와 저장 | 통과 | ToolElements `DockManager`. 시험 `DockManagerTests`(11 — `ToolElements_DockTransferAndRestorePreserveOpenTabs`·`ToolElements_DockRestoreSkipsUnknownTabs`·`ToolElements_DockRestoreKeepsLayoutWhenNoTabRemains`, 형식·배치 버전 거절)·`DockClosedPlaceTests` |
| 색 선택 | 통과 | ToolElements `ColorPicker`·`ColorWheel`·`ColorSpectrum`·`ColorThemeBar`·`EyeDropperButton`. 시험 `ColorPickerTests`·`ColorAreaTests`·`ColorSliderTests`·`ColorThemeBarTests`·`ColorThemeStoreTests`·`ColorPaletteComboTests`·`EyeDropperButtonTests` |
| 메뉴 막대·툴바 | 통과 | ToolElements `MenuBar`·`ToolBar`. 시험 `MenuBarTests`(22)·`ToolBarTests`(15)·UiFramework `ToolBarFoundationTests` |
| UV9 독 부분(배치 저장·복원·버전 올림) | 통과 | 위 독 시험(`layoutVersion`이 다르면 저장본을 버리고 기본 배치 — `DockManager::RestoreLayout`), Strata 배치 파일(`EditorFramework/Layouts/LayoutFile.h`) |
| UV9 명령 부분(단축키 처리 순서·미처리 키의 전역 명령) | 통과 | `UiFramework_CommandsBubbleBeforeGlobalAndIsolatePlayerModifiers`(focus 경로 bubble 뒤 전역 명령), `ToolElements_CommandBindingTable*`(12) |
| 예산 측정(21.5절) | **빈자리** | UI 프레임 비용을 재는 장치가 `--frame-stats`(60프레임 평균 로그 — 진단용)뿐이다. 백분위·고정 장면·GPU 시간·목표 대조가 없다(50.2절 UB) |

빈자리(예산 측정)를 UB로 채우면 9장 UT3를 완료로 적는다.

### 50.2 예산 측정(UB)

UE는 Slate 통계(`STAT_SlateTickWidgets` "Tick Widgets" — `SWidget.h` 56행, `STAT_SlateDrawWindowTime` "Draw Window And Children Time" — `SlateApplication.cpp` 596·1474행, 이름 있는 구간 `Slate::DrawWindows` 1210행)와 GPU 통계 `SlateUI`(`SlateRHIRenderer.cpp` 75행)로 UI 비용을 본다. Rocks는 같은 경계를 `FrameStats` 단계와 렌더 lane timestamp로 잰다.

- **실행.** `UiDemo --budget=<장면>`이 장면 하나를 주 창의 내용으로 두고 정한 프레임 수를 돈 뒤 결과를 남기고 끝난다(창을 띄우는 실제 경로 — `UiWindowSet` 프레임의 입력·배치·기록·paint cache·영역 지도·batch·제출, 표시(present) 대기는 UI 비용에서 뺀다). 장치는 하드웨어 adapter다(소프트웨어 장치의 GPU 시간은 예산 판정에 쓰지 않는다 — 소프트웨어 장치면 Error로 거절). 빌드는 Development다(Debug 숫자는 판정에 쓰지 않는다). 화면이 잠겨 있으면 표시가 막혀 시간이 늘어나므로 잠금 상태(LogonUI)에서는 실행하지 않는다.
  - 프레임: 앞 120프레임은 데움(글리프·아이콘 atlas·표면 첫 생성)으로 버리고, 다음 600프레임을 잰다(`--budget-frames=`로 바꿀 수 있다). 장면 갱신은 프레임 번호로 정한다(60 Hz 기준 — 실제 시계를 기다리지 않는다).
  - 창 크기는 1920×1080 논리 화소, DPI 배율 1이다.
- **CPU 측정.** `FrameStats`에 표본 모드를 더한다: 프레임마다 단계별 시간(입력·배치·기록·paint cache·영역 지도·batch·제출 CPU)과 합계를 표본 배열에 쌓고, 측정이 끝나면 단계마다 p50·p95·최대를 낸다(백분위는 정렬한 표본의 nearest-rank). 표본 배열은 측정 시작 때 프레임 수만큼 잡는다(측정 중 할당 없음). 시계는 기존 `FrameStats` 시계다.
- **GPU 측정.** UI 그리기(창 목록 하나 — 표면 pass 포함)를 렌더 lane GPU 구간(RenderBase `GpuTrace` — timestamp ring, 13.2절)으로 감싸 프레임마다 GPU 시간을 받는다. 결과는 늦게(완료 뒤) 오므로 프레임 번호로 맞춰 표본에 넣고, 측정이 끝나면 남은 결과가 다 올 때까지 fence로 기다린다(시간 대기 없음). timestamp를 지원하지 않는 장치면 GPU 항목을 "미측정"으로 남기고 판정을 실패로 한다.
- **결과.** `Saved/UiDemo/Budget/<장면>.json`(도구가 쓰는 파일 — JSON)에 장치(backend·adapter)·빌드 구성·프레임 수·보이는 Element 수(그려진 Element 수 — paint cache 항목 수)·단계별 p50·p95·최대·GPU p50·p95·최대·목표·판정을 쓰고, 요약을 Info로, 목표를 넘은 항목을 Error로 남긴다. 목표를 넘으면 종료 코드 1이다.
- **장면.** 코드로 짓는다(`Programs/UiDemo/Private/Budget/`). 글꼴은 도구 글꼴, 테마는 기본 어두운 테마다.
  - `Game`(21.5절 고정 장면): 보이는 위젯 500개 — 격자 칸(이름 `TextLabel`·값 `TextLabel`·`ProgressBar`·아이콘 `Image`·`Button` 섞음)을 `UniformGrid`에 둔다. 모델 갱신 초당 100번: 프레임마다 칸 몇 개(60 Hz에서 프레임당 평균 100/60 — 누적 분수로 정확히 초당 100)의 값 글과 진행률을 바꾼다.
  - `Editor`(에디터 규모): Strata 배치를 본뜬 독 셋 — 왼쪽 `TreeView`(item 10만, 펼친 상태로 보이는 줄 ~40), 가운데 `PropertyGrid`(줄 300, 보이는 줄 ~45 — 숫자·색·체크·콤보 값), 오른쪽 `OutputLog`(줄 1만 — 프레임마다 한 줄 더함), 위 `MenuBar`·`ToolBar`(버튼 30), 아래 상태 막대. 갱신: 프레임마다 로그 한 줄, PropertyGrid 값 몇 개.
  - `VirtualList`(비용 비례): `ListView`와 `TreeView` 각각 item 100·1만·100만으로 같은 보이는 줄 수에서 프레임마다 한 줄씩 스크롤한다. 판정은 item 100 대비 100만의 CPU p95 비가 목표 이하이고, 만든 줄 수(realized rows)가 item 수와 무관한 것이다.
- **목표(초기 — 측정 후 확정, 개정으로 바꾼다).**
  - `Game`: UI CPU p95(입력~batch·제출 CPU 합) ≤ 1 ms, GPU p95 ≤ 0.75 ms(21.5절).
  - `Editor`: UI CPU p95 ≤ 4 ms, GPU p95 ≤ 1.5 ms(1080p 한 창 — 60 Hz 프레임 16.6 ms의 1/4 이하를 에디터 UI에 준다. UE에는 정한 수치 목표가 없어 Rocks가 정한다 — 20.12절 차이 목록에 적는다).
  - `VirtualList`: item 100만 / item 100의 CPU p95 비 ≤ 1.25, 만든 줄 수 같음.
- **넘을 때.** 목표를 넘으면 단계별 숫자로 원인을 찾고(기억 규칙 — 구간별 측정) 고친 뒤 다시 잰다. 원인과 고침은 이 장 개정으로 적는다. 목표 자체를 바꾸려면 측정 근거(같은 장면을 UE 5.8 에디터에서 `stat slate`로 잰 값 등)를 적는다.

### 50.3 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UB1 | `FrameStats` 표본 모드(단계별 p50·p95·최대), `UiDemo --budget=`·`--budget-frames=`(하드웨어 장치 확인, 데움·측정, 결과 JSON·로그·종료 코드), 장면 `Game`·`Editor`·`VirtualList`, CPU 목표 대조 | `FrameStats` 백분위 CPU 시험(주입 표본 — 시간에 기대지 않음), 세 장면 CPU 측정을 이 장에 적음 |
| UB2 | UI 그리기 GPU 구간(GpuTrace), 프레임 번호로 맞춘 GPU 표본, 끝의 fence 대기, GPU 목표 대조 | GPU 표본 맞춤 시험(가짜 timestamp source), 세 장면 GPU 측정을 이 장에 적음 |
| UB3 | 목표를 넘은 항목의 원인 측정·고침(필요할 때만 — 넘지 않으면 비운다) | 모든 장면이 목표 안 |

순서는 UB1 → UB2 → UB3이다. 단계마다 리뷰어 하나가 확인한다. 끝나면 9장 UT3를 완료로 적는다.

### 50.4 UT3 밖으로 남기는 것

- **Mac·Metal 측정.** 플랫폼 단계(Mac 빌드 환경)에서 같은 장면을 돌린다. UT3 판정은 Win64 D3D11 하드웨어 기준이다.
- **창 전체 cache(global invalidation).** UE처럼 기본 꺼짐(3장 UD11)이다. 켜기 판단은 이 측정에서 `Editor` 장면이 목표를 넘고 원인이 배치·기록 단계일 때 한다(UB3).
