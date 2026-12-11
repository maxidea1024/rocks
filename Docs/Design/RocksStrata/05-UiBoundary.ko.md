## 5. UI 부품 경계와 이동

### 5.1 판정 규칙

UI 부품(Element·스타일·자원)이 갈 모듈은 질문 두 개로 정한다(STD4).

| 순서 | 질문 | 예 | 아니오 |
|---|---|---|---|
| 1 | 출시 게임 화면이 쓰는가 | Runtime(`UiCore`·`UiFramework`)에 둔다 | 2번으로 |
| 2 | Object 모델(리플렉션 필드, Transaction, 에셋, World)에 닿는가 | Editor 모듈(`EditorFramework`·`Inspector` 등) | Developer `ToolElements` |

1번의 "출시 게임 화면이 쓴다"는 다음 중 하나일 때다.

- Widget 층(`UiWidget`) 래퍼가 있거나 [전체 계획](../EngineImplementationPlan.ko.md) 21.2절의 인게임 UI 목록에 있다(기본 컨트롤, 패널, 가상화 목록·타일·트리, 스크롤, 분할 막대, 리치 텍스트 등).
- 그런 Element의 기반이다(`Application`, 입력 라우팅, 초점, 끌어 놓기, 툴팁, 지점 메뉴, 텍스트 편집).
- Runtime에 남는 코드가 그것을 쓴다(아래 "남는 쪽이 써서 남긴다" 표).

이 기준을 통과하지 못하는데 게임에서도 쓰고 싶은 부품이 나오면, Widget 래퍼와 게임 쪽 사용 예를 함께 넣으면서 Runtime으로 올린다. 그 전에는 Developer에 둔다.

### 5.2 UE와 다르게 두는 이유

UE는 독(`Runtime/Slate`)과 색 선택기(`Runtime/AppFramework`)를 런타임 모듈에 둔다. Rocks는 Developer로 내린다(STD3·STD5).

- Developer 모듈은 Program·Editor·Release가 아닌 Game에 들어간다. 그래서 Rocks Lens 같은 도구 프로그램, UI 갤러리, 개발 빌드의 게임 안 디버그 화면이 그대로 쓸 수 있다. [UI 툴킷](../UiToolkit/02-LayersAndModules.ko.md) 2장이 독을 런타임에 둔 근거("에디터 없는 도구도 독을 쓴다")는 Developer로도 충족된다.
- Release 게임에 도구 부품이 들어가지 않는다는 것을 링크의 죽은 코드 제거가 아니라 빌드 규칙(type 의존 검사, Release 배제 정책)이 보장한다.
- 게임 개발자가 보는 `UiFramework` 공개 헤더가 게임에 쓰는 부품만 남아 작아진다.
- 잃는 것: 출시 게임이 독·고급 색 선택기를 쓰려면 5.1절 절차로 올려야 한다. 그런 요구가 실제로 생기면 그때 올린다.

### 5.3 분류표

"확정"은 이 문서가 정한 것이고, "감사"는 ST2a(분류 감사)에서 의존 관계를 확인한 뒤 확정한다. 감사 항목의 기본값도 함께 적는다. 교차 검증(14.1절)에서 이동 대상 헤더를 include하는 곳 221건을 훑었고, 남는 쪽이 쓰는 것은 아래 "남는 쪽이 써서 남긴다" 표의 항목뿐이었다. `Application`은 `DockManager`·`MenuBar`를 모르고, `UiWidget`에 색 선택·독 래퍼는 없다.

**ToolElements로 옮긴다(확정).**

| 부품 | 지금 위치 | 옮길 위치 | 비고 |
|---|---|---|---|
| 독: `DockManager`·`DockArea`·`DockLayout`·`DockTabHeader`·`DockDragPreview`, 배치 저장·복원 | `UiFramework/Docking` | `ToolElements/Docking` | [UI 툴킷](../UiToolkit/06-EditorFramework.ko.md) 6장 "독 배치 — UiFramework 소속"을 고친다 |
| 색 선택: `ColorPicker`·`ColorWheel`·`ColorSpectrum`·`ColorSquare`·`ColorSlider`·`ColorPaletteCombo`·`ColorThemeStore`·`ColorThemeBar`·`EyeDropperButton` | `UiFramework/Colors` | `ToolElements/Colors` | `ColorBlock`과 그것이 쓰는 지원 형식은 남는다(아래 표) |
| 차트: `FlameChart`·`XYChart`·`Histogram`·`Sparkline`, 축·눈금·줄이기 | `UiFramework/Charts` | `ToolElements/Charts` | 선·삼각형 primitive는 `UiCore`·`UiRender`에 남는다 |
| 메뉴 막대: `MenuBar`·`MenuBarButton` | `UiFramework/Menus` | `ToolElements/Menus` | 툴바·메뉴 빌더(UI 툴킷 UW4d1)는 처음부터 여기에 만든다 |
| 도구 버튼·알림: `ActionButton`·`NoticeBox` | `UiFramework/Controls` | `ToolElements/Controls` | UE도 `Developer/ToolWidgets`다. 둘 다 `UiFramework` private 헤더 `Text/PlainLabel.h`를 쓴다 — 그 헤더를 공개로 올리거나 같은 일을 하는 공개 부품으로 바꾼 뒤 옮긴다 |
| 제자리 이름 편집 `InlineEditableText`, 경로 표시 `Breadcrumb`, 시간 스크러버 `Timeline` | `UiFramework/Controls` | `ToolElements/Controls` | Outliner·Asset Browser·타임라인 용도 |
| 도구 스타일 집합의 등록: `EditorStyleName`·`AddEditorStyles`(UE 에디터 룩 값을 채우는 함수) | `UiCore`(`StyleRegistry`가 기본 등록) | `ToolElements/Styles` | 값을 채우는 함수와 등록 시점만 옮긴다. `ToolElements` 모듈 Startup이 등록한다. UiDemo가 이 집합을 앱 스타일로 쓰므로(`DockWindows.cpp:274`) Editor 모듈이 아니라 Developer에 둔다 |

**남는 쪽이 써서 남긴다(확정).**

| 부품 | 위치 | 쓰는 곳 |
|---|---|---|
| 스타일 **형식**: `DockTabStyle`·`MenuBarStyle`·`ColorPickerStyle`·`HeaderRowStyle`·`WindowStyle`·`ActionButtonStyle`, `CoreStyles`의 독 탭 값 | `UiCore/Styles` | `StyleSet`이 형식마다 `SetValue`·`FindValue`와 저장 배열을 가진 닫힌 구조다(`StyleSet.h:78-150`). 형식을 다른 모듈로 옮기려면 `StyleSet`에 형식 확장 장치가 먼저 있어야 한다(8장 SP-UI11). 그 전에는 형식을 `UiCore`에 둔다 |
| `ScreenColorService` | `UiCore` | `UiHostServices`·`Application`이 서비스 칸으로 쥔다 |
| `ColorWheelImage` | `UiCore` | `UiRender`의 생성 이미지 |
| `Checkerboard`·`ColorPickerMath` | `UiCore`·`UiFramework` | `ColorBlock`(남는다) |

**Editor 모듈로 옮긴다(확정).**

| 부품 | 지금 위치 | 옮길 위치 |
|---|---|---|
| Outliner 견본 | `Programs/UiDemo/Private/Gallery/Outliner` | 실제 World에 연결해 `LevelEditor`(ST9a). 견본 자체는 그때 지운다(ST9a5에서 지움) |
| Content Browser 견본 | `Programs/UiDemo/Private/Gallery/ContentBrowser` | 실제 색인에 연결해 `AssetBrowser`(ST8). 견본 자체는 그때 지운다(ST8a6에서 지움) |
| 독 창·주 메뉴 구성 | `Programs/UiDemo/Private/DockWindows.cpp` 등 | 셸 부분은 `EditorFramework/Shell`의 바탕으로 삼는다(ST3). 갤러리용 독 견본은 UiDemo에 남는다 |
| Strata 전용 스타일 추가분(패널 틀, Inspector 행 등 Editor 모듈 부품의 값) | 없음 | `EditorFramework/Style`. 도구 스타일 집합 위에 덧붙인다 |

**Runtime에 남는다(확정).** 기본 컨트롤(버튼·체크·콤보·슬라이더·`SpinBox`·진행·편집 텍스트·이미지·하이퍼링크), 배치(격자·stack·overlay·분할 막대·크기 상자·wrap·anchor canvas), 스크롤, 목록·트리·타일·carousel, 텍스트·리치 텍스트·마크다운, 효과(blur·offscreen), 툴팁·`MenuAnchor`·지점 메뉴(`MenuPanel`·`MenuRow`·`MenuBuilder`·`MenuContext`), 끌어 놓기, 색 견본 `ColorBlock`, `UiWidget`·`UiScreens`·`UiRender`·`UiWorld` 전체.

**UW4c 부품(2026-12-02 확정).** UI 세션이 이 문서의 코드 기준 커밋 뒤에 더한 에디터 기본 부품(UI 툴킷 31장)은 게임 UI도 쓰는 범용 부품이라 Runtime에 남긴다: `SegmentedControl`·`ExpandableArea`·`ExpanderArrow`·`Hyperlink`·`SectionHeader`·`Separator`·`InlineErrorText`·`ErrorHint`·`TextComboBox`·`SuggestionTextBox`·`RolloutBox`, 그리고 `EditableComboBox`(UE에서도 런타임 Slate 부품이다). UI 세션(rocks-51)과 합의했다. 같은 묶음의 `ActionButton`·`NoticeBox`만 옮긴다.

**감사 항목(ST2a에서 확정).**

| 부품 | 기본값 | 확인할 것 |
|---|---|---|
| 명령(`CommandSet`·`CommandList`·`CommandInfo`·`KeyChord`) | Runtime에 남긴다. 사용자 재지정 저장과 단축키 편집 화면만 `ToolElements`·`EditorFramework` | `Application`의 키 처리(`SetCommands`·`AddWindowCommands`)와 지점 메뉴의 단축키 표시가 명령 모델에 기대는지 |
| 숫자·벡터 입력(`NumericEntryBox`·`VectorInputBox`), 단위 변환, 수식 계산 | Runtime에 남긴다(`UiWidget` 래퍼가 있다) | 그 래퍼가 게임 요구에서 나온 것인지. 아니면 래퍼를 지우고 `ToolElements`로 |
| 열 머리(`HeaderRow`·열 정렬·폭 끌기) | Runtime에 남긴다 | 목록·트리의 여러 열 행이 열 머리 없이 설 수 있는지. 설 수 있으면 `ToolElements`로 |
| 검색 상자 `SearchBox` | Runtime에 남긴다(게임 인벤토리·설정 검색) | Widget 래퍼 계획 |
| 창 제목줄(`WindowTitleBar`·`WindowChrome`·`WindowControlButton`·`AppIcon`) | Runtime에 남긴다(게임 창도 자체 제목줄을 쓸 수 있다) | — |
| 오류 표시 `ErrorHint`·`InlineErrorText`, `SectionHeader`, `TextEntryPopup`, `SegmentedControl`, `ExpandableArea` | Runtime에 남긴다 | 확정(2026-12-02, 아래 UW4c 부품 문단) |
| 키 선택 `InputKeySelector` | Runtime에 남긴다(게임 키 재지정, `UiWidget` 래퍼 있음) | — |

### 5.4 이동 방법

- **동작이 바뀌지 않는 이동 커밋** 하나로 한다(2026-12-02 — UI 세션이 코드 편집을 멈춘 동안 끝내려고 범주별이 아니라 한 커밋으로 했다). 내용 수정과 섞지 않는다.
- 도구 스타일 집합의 등록 이전(`EditorStyleName`·`AddEditorStyles` → ToolElements)은 보류한다(2026-12-02 WH1에서 확인). 지금 그 집합은 메뉴 레이블 여백 값 두 개뿐인데, UiCore 기본 등록부(`StyleRegistry` 기본 생성 — 코어·에디터·게임 Widget 세 집합)와 UiCore·UiFramework 시험 여럿이 이 이름에 기댄다. 도구 부품 스타일 값이 실제로 늘어날 때(UW4d1 툴바 이후) 등록 함수를 ToolElements로 옮기고 등록부에 모듈이 집합을 더하는 길을 연다(13장 SO8과 함께).
- namespace는 `rocks::ui`를 유지한다. 바뀌는 것은 모듈 소속과 include 경로다(`<UiFramework/Docking/DockManager.h>` → `<ToolElements/Docking/DockManager.h>`). 모듈 API 매크로는 `ROCKS_TOOLELEMENTS_API`가 된다.
- 시험도 함께 옮긴다(`UiFramework/Tests`의 해당 시험 → `ToolElements/Tests`). 파일 통째로 옮기는 것: Breadcrumb·ChartData·Color(ColorBlock 제외)·EyeDropperButton·FlameChart·InlineEditableText·MenuBar·XYChart 시험. 파일 안에서 갈라 옮기는 것: `EditorBasicsTests.cpp`의 `ActionButton`·`NoticeBox` 시험(→ `ToolButtonsTests.cpp`), `FrameTests.cpp`의 독 시험 둘(→ `DockManagerTests.cpp`). 옮긴 시험은 UiFramework 시험 도우미(`RichTextTestSupport.h`·`RegionMapCheck.h`)를 `<UiFramework/Tests/...>` 철자로 include한다(시험 include 소유 규칙이 허용하는 "보이는 모듈의 Tests 영역"). 시험 이름 접두는 `ToolElements_`로 바꾼다. `EngineTests`는 Program이라 Developer 모듈 시험을 넣을 수 있다. 시험 include 루트가 지금 `Engine/Source/Runtime`뿐이라(`FoundationTests.Build.cs:330-331`) Developer 루트를 더한다. 차트 시험은 private 헤더를 include한다(`XYChartTests.cpp:9-10`, `FlameChartTests.cpp:7`).
- 경로가 박힌 정책을 함께 고친다: `PolicyChecks.UiElementCasts.cs:8-17`(Element 형 변환 검사 루트), `PolicyChecks.UiRenderBoundary.cs:9-31`(UI 공개 헤더의 그래픽 이름 검사 루트), `PolicyChecks.ApiMacros.cs:70-72`(Charts private 헤더 경로 — 시험이 부르는 `ChartOverlay`·`ChartLegendItem`·`FlameHighlight`는 매크로가 `ROCKS_TOOLELEMENTS_API`로 바뀐다).
- `ActionButton`·`NoticeBox`가 쓰는 `UiFramework` private 헤더 `Text/PlainLabel.h`는 공개 헤더 `UiFramework/Text/PlainLabel.h`로 올리고 함수에 `ROCKS_UIFRAMEWORK_API`를 붙인다. 평문 글자를 레이블에 셰이핑하는 작은 도우미라 다른 모듈의 부품도 쓸 만하다(복사본을 두지 않는다).
- UiDemo는 `ToolElements` 의존을 더한다. 갤러리 탭 구성은 바뀌지 않는다.
- 리플렉션 타입이 섞여 있으면 안정 ID는 그대로 두고 모듈 소속만 바꾼다(ID 등록 파일의 모듈 칸 갱신).
- 옮긴 뒤 `UiFramework`·`UiCore`가 `ToolElements`를 참조하는 곳이 남으면 type 의존 검사가 규칙 로드에서 거부한다. 따로 정책을 더할 필요는 없다.
- 이동은 UI 세션이 같은 파일을 고치는 중이므로 그 세션의 단계 경계에서 한다(8장 SP-UI0).

### 5.5 갤러리

- `Programs/UiDemo`는 Runtime과 `ToolElements` 부품의 진열장으로 남는다(Program이라 둘 다 링크한다). 도구 스타일 집합이 `ToolElements`에 있으므로 지금 룩 그대로다.
- Editor 모듈의 부품(Inspector 행, 패널 틀, 에셋 선택기)은 Strata 안의 개발용 패널 "부품 갤러리"에 보인다(STD12). UE도 에디터 안 Debug 메뉴에서 Starship 갤러리를 연다. 갤러리 프로그램을 `CompileWithEditor`로 바꾸지 않는 이유는, 그러면 갤러리 빌드가 에디터 매크로 조합이 되어 게임 조합의 부품 확인이라는 목적과 어긋나기 때문이다.
- [UI 툴킷](../UiToolkit/15-EditorPartsGap.ko.md) 15장의 빈칸 목록은 UI 세션이 계속 갱신한다. 이 문서는 빈칸이 어느 모듈에 채워질지만 정한다: Object에 닿지 않는 부품은 `ToolElements`, 닿는 부품은 Editor 모듈.
