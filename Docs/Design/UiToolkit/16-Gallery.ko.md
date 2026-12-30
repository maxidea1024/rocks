## 16. UI 갤러리 구성

UiDemo가 보여 주는 UI 갤러리의 페이지 구성이다(9.1절 UW4의 상세). 목적은 셋이다.

- **골라 쓰기**: 에디터를 지을 때 쓸 수 있는 부품과 스타일을 한눈에 보고 고르게 한다(사용자 요청 2026-11-25). 그래서 견본마다 Rocks 이름(부품 이름과 클래스·스타일 함수)을 적는다. 갤러리는 UE 에디터에서 쓰는 컨트롤을 Rocks 체계로 지어 보이는 곳이지 UE 클래스와 1:1 대응을 보이는 곳이 아니므로, 화면에 UE 클래스 이름(`SButton` 등)을 적지 않는다(사용자 지적 2026-11-26). UE 대응은 이 장의 표와 14·15장에만 둔다.
- **UE 대조**: UE 5.8 `SStarshipGallery`(AppFramework/Private/Framework/Testing/SStarshipGallery.cpp)와 탭·행 순서를 맞춰, 나란히 놓고 룩과 동작을 비교한다.
- **쓸 만한 부품 갖추기**(사용자 지시 2026-11-26 — "에디터나 인게임에서 필요한 것들은 최대한 다 보여줘야 한다. 구현에서 끝나는 게 아니라 잘 사용할 만한 것들을 구축해야 한다"): 완료 기준은 기능 유무가 아니라 에디터·게임 개발자가 바로 골라 쓸 수 있는 완성도(UE 에디터 수준의 룩, 모든 상태, 동작, 스타일 선택지, 쓰는 법)다. 에디터와 인게임에 필요할 부품은 요청을 기다리지 않고 15장 빈칸 목록에 올려 단계로 만든다.
- **빈칸 찾기**: 에디터 부품 중 없는 것을 드러낸다. 없는 부품은 갤러리에 흉내 내지 않고 15장 빈칸 목록에 두며, 만들면 이 장의 행이 생긴다.

### 16.1 원칙

- 견본은 실제 부품이다. 갤러리 전용 그리기 코드로 모양만 비슷하게 만들지 않는다. 에디터가 같은 클래스·스타일을 그대로 쓸 수 있어야 한다.
- 모든 위젯 행에 활성 체크 상자를 둔다(UE `NextSlot`). 끄면 그 행을 `SetEnabled(false)`로 바꿔 UE 비활성 효과(알파 0.45, 비활성 전용 brush)를 보인다.
- 행 묶음(체크·이름·위젯)은 가로로 둘까지만 둔다. 셋째 묶음은 창 오른쪽 밖이라 세로 스크롤로 닿지 않는다. 행이 30개를 넘으면 묶음마다 행 수를 늘린다(`GalleryGrid::MaxBands`, 배치는 `Finish`). 견본이 넓은 페이지(배치 — 도킹 520)는 묶음 하나다(`GalleryGrid` 묶음 수 인자 — 둘이면 둘째 묶음이 창 밖으로 잘렸다).
- 이름 열은 위에 부품 이름(사람이 읽는 Rocks 이름 — "Horizontal Stack", "Spin Box"), 아래에 쓰는 법(클래스·스타일 함수·설정, 작은 글꼴, 흰색 25%)을 둔다. 예: "Primary Button" / `Button + PrimaryButtonStyle()`, "Fit Box" / `FitBox (Fit, Cover, Fill)`.
- 상태가 있는 부품은 상태를 나란히 보인다(체크 상자 해제·체크·미정, 진행 막대 값·marquee).
- 동작은 실제로 된다. 누르면 눌리고, 고르면 바뀌고, 끌면 움직인다. 값이 있는 부품(슬라이더·숫자 입력·체크 상자·원형 슬라이더·타임라인·키 선택·콤보)은 바뀐 값을 옆 레이블에 보인다(UE 갤러리의 콤보 레이블처럼).
- **구현된 것은 모두 보인다**(사용자 요청 2026-11-25 — "구현해 놓고 몰라서 안 쓰는 것은 낭비"). 기준은 16.9절 전수 목록이고, 목록의 모든 행이 갤러리 행이거나 "못 보이는 이유와 푸는 단계"를 가진다. Widget 층(UMG 대응) 부품은 같은 Element를 감싼 것이면 Rocks 이름 칸에 "Widget: XWidget"을 함께 적고, Widget 층에만 있는 것은 Widget 호스트(16.10절)로 보인다.

### 16.2 탭

탭 묶음 하나에 아래 순서로 둔다. 처음 앞에 오는 탭은 UE처럼 "Widgets"다.

| 탭 | UE 대응 | 내용 | 단계 |
|---|---|---|---|
| Colors | "Colors" | 테마 slot 견본(BASE·FOREGROUND·ACCENT는 UE 그대로, Rocks가 STATUS(Warning·Error·Success·Notifications)·OUTLINES(Panel·InputOutline·DropdownOutline)·USER(User1–16) 묶음을 더해 61 slot 전부), BRUSHES 묶음(둥근 상자 단일·네 반경, 알약, 외곽선 두께, 단색, 9분할 Box·Border — 절차 생성 텍스처), 테마 전환(다크 기본 ↔ 시험 JSON) | UW4a |
| Text | "Text"(확장) | 16.3절 | UW4a |
| Widgets | "Starship Widgets" | 16.4절 | UW4a–UW4d |
| Web Images | (없음 — Rocks 추가) | 원격 이미지 견본(16.12절): 주소 384개 격자, Load All·Stop·Clear Cache, 화면 안 칸 먼저 | 사용자 브랜치(UWM) |
| Lists | "List Widgets" | 16.5절·39.2절(목록·타일·트리, Add·Remove, 설정 칸, 열 머리 목록) | GL1b |
| Layout | (없음 — Rocks 추가) | 16.6절 | UW4a·UW4c |
| Behavior | (없음 — Rocks 추가) | Element 공통 기능과 앱 기능(16.9.2): 렌더 변환·불투명도·자르기·가시성 5종·전경색 상속·커서 11종·초점 이동 규칙·접근성 트리·타이머·속성 바인딩 | UW4a(초점 표시가 필요한 행은 UW4b) |
| Effects | (없음 — Rocks 추가) | 표면·캐시·흐림: CachePanel(캐시 통계 레이블), OffscreenLayer(phase·tint), BackgroundBlur(강도·반경·저품질 대체), PostBufferUpdate(채널), Viewport(절차 생성 장면 텍스처) | UW4a |
| Icons | "Icons" | 등록한 SVG 아이콘 전부를 16·20·32 px로 키 문자열과 함께 보이고 tint(Foreground·Primary·Warning)를 바꿔 본다(17.4절). UE 탭은 엔진 아이콘 폴더 PNG 목록이지만 Rocks는 자체 제작 SVG 세트를 보인다 | UW4s |
| ~~Outliner~~ | (UE 에디터 "Outliner" 탭 — 갤러리에는 없음) | **지움**(Rocks Strata ST9a5 — 실제 패널은 Strata Outliner). 옛 견본 UE `SSceneOutliner` 액터 보기(26.11절): 검색·설정·열 머리(눈·Item Label·Type)·트리·바닥 줄, 제자리 이름 편집, 문맥 메뉴, F2·Delete | UW4w10 |
| ~~Content Browser~~ | (UE 에디터 "Content Browser" — 갤러리에는 없음) | **지움**(Rocks Strata ST8a6 — 실제 패널은 Strata Asset Browser). 옛 견본 UE `SContentBrowser`(26.12절): 도구 막대(Add·Import·Save All·뒤로·앞으로·경로·Settings), 폴더 트리 | 자산 보기(타일·목록 + 열 머리, Filters·검색, 바닥 줄), 이름 편집·문맥 메뉴, 안쪽 도킹의 Details 패널(16.14절), OS 파일 끌어 놓기(36장) | UW4w11, UWM |
| Output Log | (UE 에디터 "Output Log" — 갤러리에는 없음) | Output Log 탭(16.13절 — 엔진 `OutputLog` 부품, 37장) | OL1 완료 |
| Drag & Drop | (없음 — Rocks 추가) | 드래그·드롭 틀(9.1절 UW4g)의 견본: 목록 행 → drop 칸(형식이 맞으면 받음·안 맞으면 거부 표시), 같은 목록 안 순서 바꾸기(끼워 넣을 자리 표시), 커서 옆 장식(아이콘 + "Move"/"Copy" 문구, Ctrl로 복사 전환), 문턱(5 px) 전 놓기 = 클릭, Escape 취소, 놓을 곳 밖·창 밖 놓기는 아무것도 바꾸지 않음(받지 않음), 목록 키보드 대안 Alt+위·아래, 받은 결과 레이블(29.6절) | UW4g |
| Charts | (없음 — Rocks 추가, UE Trace Insights 대응) | 차트 부품(30장 UW4h)의 견본: 선·영역(10만 점 LOD), 막대·히스토그램, 산점, 계단, sparkline, flame chart(구간 5만 개), 휠 확대·끌기 이동·범례 숨김·hover 판독·구간 고름 | UW4h |
| Editor Parts | (없음 — Rocks 추가) | 16.7절 | UW4d1–UW4d3, 그 뒤 |
| Game UI | (없음 — Rocks 추가) | Widget 층 전용 부품과 UiScreens(16.10절): 화면 스택·대기열·전환·탭 목록, 입력 장치별 보이기, safe zone, 캐러셀 점 막대, 동적 항목 상자(원형 배치), UserWidget 애니메이션, MVVM 바인딩. 에디터 우선이라 맨 뒤에 두되 무엇이 있는지 알 수 있게 한다. 월드 위젯은 3D 장면이 필요해 갤러리에서 빼고 WorldWidgetSelfTest를 가리킨다 | GL1c·GL1d(39.3절) |

Icons 탭은 SVG 경로(17장, UW4s)가 생기며 넣는다. 탭 역할은 UE 갤러리처럼 Panel이다.

### 16.3 Text

UE 에디터 글꼴 지정(14장 2절)을 모두 견본으로 보인다. 한 행은 [스타일 이름(UE 키)][typeface·크기][견본 문장]이다.

- **핵심 글꼴**: Normal 10, NormalItalic 10, NormalBold 10, NormalBoldItalic 10, Small 8, SmallBold 8, Large 14, LargeBold 14.
- **제목**: HeadingMedium 33, HeadingSmall 21, HeadingExtraSmall 15(BoldCondensed).
- **용도별**: ToolTip.Font 9, HintText(Italic 8, 흐린 전경색), MonospacedText 10·Log 9(Mono), Menu.Heading(Bold 7, 자간 250, White25), Menu.Keybinding 8, PrimaryButtonText(Bold 10), NotificationList Bold·Light 12, PropertyWindow Small·SmallBold 8, DetailsView.Category SmallBold 8, DetailsView.Name 11(흰색).
- **typeface 목록**: UE 기본 합성 글꼴의 typeface(Regular·Medium·Light·VeryLight·Bold·Black·Italic·BoldItalic·BlackItalic·BoldCondensed·BoldCondensedItalic·Mono)를 14 크기로 한 줄씩.
- **문자 체계**: 라틴, 한글(나눔고딕 보조 typeface), 아랍 문자(오른쪽에서 왼쪽, Noto Naskh), 섞인 방향(BiDi), 이모지(마지막 fallback).
- **문단 기능**: 줄바꿈 폭·정책(Word·WordOrCluster), 정렬(왼쪽·가운데·오른쪽), 말줄임, 밑줄·취소선·구간별 장식 색(`LabelDecoration`), 그림자, 자간, 문단 여백·줄 높이 배율(`ParagraphMetrics`), 최소 폭(`SetMinDesiredWidth`).
- **Rich text**(Widget 층 `RichTextBlockWidget` — Widget 호스트로 지금 보인다): `<tag>…</>` 구간 tint·밑줄·취소선, escape, `<img id/>` 인라인 이미지(절차 생성 텍스처).
- **원래 UE 텍스트 탭**의 세 열(Normal·Small / Bold 두 크기 / 보조 typeface "SUB-TYPEFACES - MATH"·이모지, 591–605행)은 위쪽에 그대로 두고, Rocks 데모 글꼴의 한글·아랍 문자 열을 넷째 열로 더한다.
- **편집·강조**: rich text(굵게·기울임·색 구간 — Widget 층 `RichTextBlockWidget`, Element 층 공개 단계에서), 편집 텍스트의 선택 영역·caret·힌트 텍스트, 검색어 강조(NormalText HighlightShape = AccentGreen, 1257행), Mono 로그 견본(Log.Normal Mono 9, 901–906행, 수준별 색).
- 견본 문장(한글·아랍 문자·이모지 포함)은 소스 문자열이 아니라 데모 문자열 파일에서 읽는다(소스 문자열 영어 정책 — UW5).

글꼴 형식: `Typeface` 열거를 UE 합성 글꼴 typeface 전부(Regular·Medium·Light·VeryLight·Bold·Black·Italic·BoldItalic·BlackItalic·BoldCondensed·BoldCondensedItalic·Mono)로 늘린다(UW4a). `FontStyle`에 자간(1/1000 em, UE LetterSpacing)을 더한다.

글꼴 자료: 시험 글꼴 패키지 TestFontRoboto(Roboto 3.016 릴리스에서 byte 그대로 꺼냄)에 UE typeface에 맞는 파일을 둔다(Regular·Medium·Light·Bold·Black·Italic·BoldItalic·BlackItalic, RobotoCondensed-Bold·BoldItalic). VeryLight는 UE처럼 Light 파일이다. Mono는 UE가 DroidSansMono를 쓰므로 같은 글꼴을 같은 방식(출처·해시·라이선스 기록)으로 들여오고, 구하지 못하면 대체 글꼴과 그 이유를 이 절에 적는다. 엔진 기본 글꼴 에셋(글꼴 설계 FT3)이 생기면 그것으로 바꾼다.

### 16.4 Widgets

UE 갤러리 행 순서(824–1480행)를 따르고, UE 갤러리에 없는 Rocks 부품은 뒤에 둔다. 상태 열은 이 장을 쓸 때의 것이다.

| 행(UE 문구) | UE 부품 | Rocks | 상태 |
|---|---|---|---|
| Primary Button | `SButton` "PrimaryButton" | `Button` + `PrimaryButtonStyle()` | 있음 |
| Default/Secondary Button | "Button" | `Button` + `DefaultButtonStyle()` | 있음 |
| Simple Button | "SimpleButton" | `Button` + `SimpleButtonStyle()` | 있음 |
| Toggle Button | `SCheckBox` "ToggleButtonCheckbox"·"ToggleButtonCheckboxAlt"·"TransparentCheckBox" | `CheckBox` + `DefaultToggleButtonCheckBoxStyle()`·`...AltStyle()`·`DefaultTransparentCheckBoxStyle()` | 있음(UW4b2b) |
| Segmented Control | `SSegmentedControl` | `SegmentedControl`(하나·여럿) | 있음(UW4c3) |
| Check Box | `SCheckBox` "Checkbox" | `CheckBox` + `DefaultCheckBoxStyle()` | 있음 |
| Radio Button | "RadioButton" | `CheckBox` + `DefaultRadioButtonStyle()`(묶음은 호출자) | 있음(UW4b2b) |
| SimpleComboBox / ComboBox | `SComboBox`·`STextComboBox` | `ComboBox`, Widget: `ComboBoxStringWidget`·`ComboBoxKeyWidget` | UW4b 스타일 |
| Section Header | `SHeader` | `SectionHeader` | 있음(UW4c1) |
| Hyperlink | `SHyperlink` | `Hyperlink` | 있음(UW4c1) |
| Breadcrumb | `SBreadcrumbTrail` | `Breadcrumb` | 있음(UW4w) |
| SCircularThrobber / SThrobber | `SCircularThrobber`·`SThrobber` | `ActivityIndicator`(원형 `circular = true`·선형) | UW4b 스타일 |
| Color Block | `SColorBlock` | `ColorBlock` | 있음(UW4p) |
| SProgressBar / marquee | `SProgressBar` | `ProgressBar` | UW4b 스타일 |
| Separator | `SSeparator` | `Separator` | 있음(UW4c1) |
| SSlider / no indentation | `SSlider` | `Slider` | UW4b 스타일 |
| SSpacer | `SSpacer` | `SizeBox` | 있음 |
| SSpinBox | `SSpinBox` | `SpinBox` | UW4b 스타일 |
| Numeric Entry Box | `SNumericEntryBox` | `NumericEntryBox` | 있음(UW4n) |
| SEditableText / Box, MultiLine / Box | `SEditableText(Box)` | UiFramework `EditableText`·`EditableTextBox`(여러 줄 포함 — Widget: `EditableTextWidget`·`EditableTextBoxWidget`·`MultiLineEditableText(Box)Widget`) | Widgets 탭 "Text Input" 행(UW4f2d — 22.9절): 힌트·값 레이블·읽기 전용·비밀번호·오류 팝업·여러 줄·스크롤 막대 |
| Inline Editable Text | `SInlineEditableTextBlock` | `InlineEditableText` | 있음(UW4w) |
| Search Box | `SSearchBox` | `SearchBox` | 있음(UW4w) |
| Menu Bar / Toolbar / Toolbar 2 | `FMenuBarBuilder`·`FToolBarBuilder` | 없음 — Editor Parts 탭 16.7절 | UW4d1 |
| (Rocks) Combo Button / Simple Combo Button | `SComboButton`·`SSimpleComboButton` | `MenuAnchor`(UE 콤보 버튼 스타일은 없음) | UW4b 스타일 |
| (Rocks) Action Buttons | `SPrimaryButton`·`SPositiveActionButton`("+ Add")·`SNegativeActionButton`·`SSimpleButton` | `ActionButton`(종류 여섯) | 있음(UW4c2) |
| (Rocks) Icon + Label Button | UE 갤러리 `LeftRightLabel` 아이콘 변형 | 없음(SVG 의존) | SVG 단계 |
| (Rocks) Text Combo / Editable Combo, Suggestion Text Box | `STextComboBox`·`SEditableComboBox`·`SSuggestionTextBox` | `TextComboBox`·`EditableComboBox`·`SuggestionTextBox` | 있음(UW4c5) |
| (Rocks) Error Text / Error Hint / Notice Box | `SErrorText`·`SErrorHint`·`SWarningOrErrorBox` | `InlineErrorText`·`ErrorHint`·`NoticeBox` | 있음(UW4c1) |
| (Rocks) Focus Rectangle | "FocusRectangle"·InputFocus 4/1 | 없음(초점 표시 없음 — `FocusOutlineRadius`·`ControlOutlineThickness` 상수만 있다) | UW4b |
| (Rocks) No Border Button | "NoBorder" | `Button` + `NoBorderButtonStyle()` | 있음 |
| (Rocks) Button Click Methods | `EButtonClickMethod`·`EButtonPressMethod` | `Button` 클릭·터치·누름 방식(누른 횟수 레이블) | 있음 |
| (Rocks) Slider vertical / step | `SSlider` Orientation·StepSize | `Slider::SetVertical`·`SetStep`·`SetSnapToStep` | 있음 |
| (Rocks) Progress directions / mask fill | `SProgressBar` BarFillType | `ProgressBar` 방향 7종·채움 Scale·Mask | 있음 |
| (Rocks) Input Key Selector | `SInputKeySelector` | `InputKeySelector`(크기는 내용 + "Button" 여백 + `margin`) | 있음(UW4b2c) |
| (Rocks) Radial Slider | `SRadialSlider`(Runtime/AdvancedWidgets) | `RadialSlider` | UW4b 스타일 |
| (Rocks) Timeline | `STimeSlider`(Editor/Sequencer — 직접 대응은 아님) | `Timeline` | UW4b 스타일 |
| (Rocks) Scroll Bar | `SScrollBar` | `ScrollBar` | UW4b 스타일 |
| (Rocks) Image | `SImage` | `Image` | 있음 |
| (Rocks) Tool Tip | `SToolTip`·`SDocumentationToolTip` | `ToolTip` + `DefaultToolTipStyle()`(글자·제목·단축키·설명 모두 같은 테마색 둥근 상자 — 9.1 UW4t 정정), 키보드 초점으로도 열림·Ctrl+F1 다시 열기 | UW4t |

UW4a는 "있음"과 "UW4b 스타일" 행을 모두 넣는다(아직 UE 룩이 아닌 행도 보여서 남은 일을 드러낸다). UW4b–UW4d 행은 부품이 생기는 단계에 더한다. 체크 상자 행은 UE처럼 레이블 없는 상자 넷(해제·해제·체크·미정, 여백 8 — 1037–1041행)이고, 레이블 붙은 변형은 Rocks 행을 따로 둔다. UE 1439행 "Window Flash Button"은 창 깜빡임(작업 표시줄 주의) 견본이라 창 계약(UW7)에서 다룬다.

### 16.5 Lists

UE "List Widgets"(1499–1620행)처럼 목록·타일·트리를 나란히 둔다.

선행(UW4a2 — 26.3절 UW4w2에서 끝남 2026-12-01: 아래 API는 모두 붙은 트리의 Application을 찾는다): 그전에는 `ListView`·`TreeView`·`TileView`가 생성자에서 `Application&`를 받아 들고 있었다(초점 이동, Shift·Ctrl 상태). 갤러리 탭처럼 창보다 먼저 만들어지거나 다른 창으로 옮겨지는 내용에서는 쓸 수 없고, 에디터에서도 같은 문제다(분리 창으로 옮긴 Outliner가 원래 창의 Application을 본다). UE는 어디서든 `FSlateApplication::Get()`으로 찾는다. Rocks는 전역 등록부를 두지 않으므로(4.1절), `Application::SetRoot`가 루트에 자기를 연결하고 요소가 부모를 따라 루트의 Application을 찾게 한다(`Element::FindApplication()`, 트리에 붙지 않았으면 없음). 같은 문제가 있는 API를 모두 이 방식으로 바꾼다: `ListView`·`TreeView`·`TileView` 생성자, `MenuAnchor::OpenFocused(Application&)`, `ListViewBaseWidget::SetSource(app, …)`, UiScreens `ScreenContainer` 생성자, `CarouselWidget::BeginAutoScrolling(app, …)`, `UserWidget::StartAnimation(…, app)`. Lists 탭과 Game UI 탭은 이 수정과 함께 넣는다(UW4a2). 찾는 기반은 UW4f2e가 먼저 둔다 — UiCore Element는 Application 형식을 모르므로 UiFramework 정적 함수 `Application::Find(const Element&)`이고, `UiHostServices` 소유자 표지로 찾는다(22.7a절).

- 행 상태: 보통·올림·선택·비활성 창의 선택·부모 선택(Colors 탭 SELECT·SELECT HOVER·SELECT INACTIVE·SELECT PARENT slot), 선택 방식(없음·하나·하나 토글·여럿), 키보드 이동.
- 트리: 펼침 화살표와 들여쓰기 선(UE `SExpanderArrow` — UW4c), 모두 펼치기·접기.
- 행 끌어 놓기 표시, 행 문맥 메뉴(UW4d1).
- 열 머리(UE `SHeaderRow`·`SMultiColumnTableRow` — 정렬 화살표, 열 크기 조정·숨기기): 없음, UW4c 행으로 예약.
- 그 밖에 보일 것: 행 재사용(`TableRowSource::BindRow`·`ReleaseRow`·`SetRowSelected`), 이동하면 선택(`SetSelectOnNavigation`), ScrollIntoView 정렬 4종(`ScrollIntoViewAlignment`), ScrollToEnd, 휠 배수.

### 16.6 Layout

배치 부품을 실제 배치로 보인다. 각 견본은 테두리를 그린 칸 안에 색 상자들을 놓아 배치 규칙이 눈에 보이게 한다.

- 가로·세로 상자(`HorizontalStack`·`VerticalStack` — Auto·Fill 비율, 정렬), 격자(`Grid` — 칸 합치기·채움 비율), 균등 격자(`UniformGrid`), 줄바꿈(`WrapStack` — 창 크기에 따라 줄이 바뀐다), 겹치기(`Overlay`), 크기 상자(`SizeBox` — 최소·최대·비율), 비율 맞춤(`FitBox`·`ScaleLayer`), 스크롤(`ScrollView` 가로·세로, 막대 표시 정책 넷 — Auto·Always·HideWhenNotInUse·OnHover, 23.6절), 전환(`Switcher` — 단추로 바꾼다), 캐러셀(`Carousel`).
- 도킹(`DockManager`): 탭 묶음 셋을 좌우·상하로 나눈 영역. 분할선 끌기, 탭 끌어 다른 묶음·가장자리에 놓기, 창 밖에 놓아 분리 창을 연다(옛 궤도 화면 self-test가 보던 동작을 여기서 잇는다).
- 그 밖의 있는 부품: 앵커 배치(`AnchorCanvas` — UE `SConstraintCanvas`, 점·늘이기 앵커·autoSize), 한 축 배치(`StackPanel` — FlowDirection 오른쪽에서 왼쪽, FillContent·shrinkWeight·min·max), 테두리 상자(`Frame` — UE `SBorder`), 슬롯 래퍼(`SlotPresenter` — 정렬 4×4), 캐러셀 lazy 페이지(`CarouselPage`), 제목 표시줄 영역(`WindowTitleBarArea`), 도킹 역할(Major·Panel·Global·Document)과 배치 저장·복원 JSON 견본. 표면·효과 부품은 Effects 탭에 둔다.
- 펼침 영역은 Widget 층 `ExpandableAreaWidget`이 이미 있으므로 Widget 호스트로 지금 보이고, UW4c에서 Element로 옮긴다. 분할기(`SSplitter`)는 UW4c에서 더한다.

### 16.7 Editor Parts

에디터 화면을 이루는 조합 부품이다. UW4d1–UW4d3에서 ToolElements 부품으로 만들고 이 탭에 둔다. Object 모델에 닿는 Editor 모듈 부품(Inspector 등)은 이 갤러리가 아니라 Strata 부품 갤러리 패널([Rocks Strata](../RocksStrata/10-Decisions.ko.md) STD12)에 둔다. UW4d1은 메뉴·툴바 빌더와 메뉴 스택, UW4d2는 회전·변환 입력, 기본값 되돌리기 버튼, 명령 단축키 표(34장 — 숫자·벡터 입력과 컬러 피커는 UW4n·UW4p에 이미 있다), UW4d3은 디테일 패널의 이름·값 격자다(35장 — 겉모습만 ToolElements, 리플렉션·Transaction 연결은 Strata ST6 Inspector).

- **디테일 패널**(UE `SDetailsView`·`IDetailCustomization`): 검색 상자, 범주 머리(펼침), 이름·값 두 열과 그 사이 분할선, 행 종류(bool 체크 상자, 정수·실수 숫자 입력, 벡터·회전(축 색 띠 X 빨강·Y 초록·Z 파랑), 색(색 막대 + 컬러 피커 열기), 열거(콤보), 문자열(편집 상자), 객체 참조(이름 + 고르기 단추), 배열 머리(개수, 더하기·비우기)), 값을 기본값으로 되돌리기 화살표, 여러 객체 값이 다를 때 표시(Undetermined).
- **컬러 피커**(UE `SColorPicker`): 색 바퀴·색 스펙트럼, 명도·알파 막대, RGB·HSV 숫자 입력, sRGB 16진 입력, 이전·새 색 견본, 확인·취소. 스포이트는 화면 캡처가 필요해 빈칸으로 둔다.
- **메뉴·툴바**: 메뉴 막대(펼침 메뉴, 하위 메뉴, 단축키 표시, 체크 항목, 구분선, 머리글), 툴바(아이콘·레이블 단추, 토글, 콤보 단추, 구분선), 오른쪽 클릭 문맥 메뉴.
- **명령·단축키(UW4d2 — 34.5–34.7절)**: `CommandBindingTable`(범주·bundle 머리, 주·보조 chord `ChordEditBox`, 충돌 팝업·Override, 검색 토큰, 기본값 되돌리기, Reset All, JSON5 즉시 저장) — UE 단축키 편집기(`SChordEditBox`) 대응. 실행 횟수는 갤러리 행이 표 아래 상태 글자로 보인다.
- Content Browser 조각과 열 있는 Outliner 트리는 견본 탭(Outliner·Content Browser — 26.11·26.12절)으로 옮겼다(UW4w).
- **예약 행(부품이 생기면 이 자리)**: 알림 toast(진행·성공·실패, 버튼·하이퍼링크 — ProgressReporting 설계), 모달 대화상자(`SCustomDialog`·`SMessageDialog`), 객체·클래스 고르기(`SObjectPropertyEntryBox` — 썸네일·드롭다운 picker), 창 틀(제목 표시줄, 상태 표시줄·drawer `SStatusBar`·`SWidgetDrawer`, 탭 sidebar `STabDrawer`, Major 탭 스타일 `Docking.MajorTab` 1902–1923행·탭 문맥 메뉴), viewport 위 도구 모음, 커브 편집기·NodeGraph `GraphView`(NG5–NG7)·시간 막대(각 설계 문서를 가리킨다).

### 16.8 확인

- self-test 실패 번호(종료 코드)다. 실행 방식마다 따로이고, 번호는 다시 쓰지 않는다(은퇴한 번호는 비워 둔다).

| 실행 | 번호 | 뜻 |
|---|---|---|
| 시작(모든 실행) | 1–11, 17 | 창·렌더러·글꼴·아이콘·배치 등 시작 실패(`Main.cpp`). 17 TextServiceFailed는 실행 중 언어 서비스를 시작하지 못함(Localization 8.3절) |
| `--self-test`(갤러리) | 40 LayoutFailed, 41 WidgetsNotForeground, 42 RowNotDisabled, 43 DisabledBrushMissing, 44 RowNotRestored, 45 HoverForegroundMissing, 46 TabSwitchFailed, 47 DockingMissing, 48 TabDragFailed, 49 FocusOutlineMissing, 50 FocusOutlineNotCleared, 51 ToolTipMissing, 52 TabHeaderMissing, 53 TabClickIgnored, 54 TextInputMissing, 55 ErrorPopupMissing, 56 TextScrollBarMissing, 57 TextBoxNotFocused, 58 TextBoxFocusMissing, 59 TextTypingFailed, 60 TextCommitFailed, 61 CheckSamplesMissing, 62 ToggleBackgroundMissing, 63 RadioGroupBroken, 64 NumericSamplesMissing, 65 SpinDragFailed, 66 SpinExpressionFailed, 67 ComboRowHoverMissing | 갤러리 탭·행·편집·숫자 입력(`GallerySelfTest.cpp`) |
| `--self-test`(견본 탭 — 26.14절 — Browser* 코드는 Rocks Strata ST8a6, Outliner* 코드는 ST9a5에서 견본과 함께 은퇴) | 190 OutlinerHierarchyFailed, 191 OutlinerFilterFailed, 192 OutlinerVisibilityFailed, 193 OutlinerMenuFailed, 194 BrowserTabFailed, 195 BrowserSelectionFailed, 196 BrowserFilterFailed, 197 BrowserNavigationFailed, 198 BrowserCreateFailed, 199 BrowserImportFailed, 200 BrowserSearchFailed, 201 BrowserViewFailed, 202 BrowserContextActionFailed, 204 OutlinerRenameFailed, 207 BrowserSplitterFailed, 208 BrowserTileRenameFailed, 210 BrowserHeaderFailed, 212 BrowserContextPositionFailed, 215 BrowserFolderRowFailed. 은퇴(UW4w11 — 새 구조에 없는 기능): 203 컬렉션, 205 타일 크기, 206 체크 상태, 209 트리 이름 편집, 211 목록 이름 편집(208로 합침), 213 폼 간격, 214 도구 막대 정렬 | Outliner·Content Browser |
| `--self-test`(리치 텍스트 — 27.13절) | 220 RichTextBaselineFailed, 221 RichTextElementFailed, 222 RichTextIconFailed(UW4r3), 223 RichTextLinkHoverFailed, 224 RichTextLinkCallbackFailed, 225 RichTextLinkServiceFailed(가짜 서비스), 226 RichTextLinkFocusFailed(UW4r4), 227 RichTextSelectionDragFailed, 228 RichTextSelectionCopyFailed(가짜 클립보드), 229 RichTextSelectionEscapeFailed(UW4r5), 230 MarkdownBlocksFailed, 231 MarkdownTableFailed, 232 MarkdownAnchorFailed, 233 MarkdownCodeBackgroundFailed, 234 MarkdownTaskFailed, 235 MarkdownScrollHeightFailed(UW4m2 — 28.8절) | Text 탭 RICH TEXT·MARKDOWN 묶음 |
| `--self-test`(끌어 놓기 — 29.6절) | 236 DragDetectFailed(문턱 전 놓기 = 클릭), 237 DragHighlightFailed(받음 테두리·장식 확인 아이콘), 238 DragDropResultFailed(이동·Ctrl 복사), 239 DragRejectFailed(거부 → NotHandled), 240 DragCancelFailed(Escape·장식 떼기), 241 ThemeBarDragFailed(테마 막대 옮기기·취소 되돌리기)(UW4g2) | Drag & Drop 탭 |
| `--self-test`(차트 — 30.5절) | 242 ChartLineFailed, 243 ChartZoomFailed, 244 ChartPanFailed, 245 ChartLegendFailed, 246 FlameHoverFailed, 247 FlameMergeFailed(UW4h5) | Charts 탭 |
| `--self-test`(에디터 기본 부품 — 31.8절) | 250 SegmentedFailed, 251 HyperlinkFailed, 252 ErrorTextFailed, 253 ActionButtonFailed, 254 ExpandableFailed, 255 ExpanderFailed(ST9a5에서 Outliner 견본과 함께 은퇴 — 화살표 누름·Shift 재귀는 EngineTests `EditorBasicsTests`), 256 SuggestionFailed, 257 EditableComboFailed(UW4c6 — 255를 넘는 번호는 종료 코드가 255로 잘리고 "Self-test failed with code" 로그에 남는다) | Widgets 탭 |
| `--self-test`(툴바 — 32.5절) | 258 ToolBarCommandFailed, 259 ToolBarToggleFailed, 260 ToolBarComboFailed, 261 ToolBarOverflowFailed, 262 ToolBarKeyboardFailed(UW4d1e) | Editor Parts 탭 |
| `--self-test`(회전·변환 입력·명령 표 — 34.8절) | 263 RotatorInputFailed, 264 TransformInputFailed, 265 ColorPropertyFailed, 266 BindingTableFailed, 267 BindingConflictFailed(UW4d2d) | Editor Parts 탭 |
| `--self-test`(이름·값 격자 — 35.7절) | 268 PropertyGridLayoutFailed, 269 PropertyGridSearchFailed, 270 PropertyGridResetFailed, 271 PropertyGridAdvancedFailed, 272 PropertyGridArrayFailed(UW4d3d) | Editor Parts 탭 |
| `--self-test`(사용자 브랜치 병합분 — UWM — 273–278은 ST8a6, 283 OutlinerHoverFailed는 ST9a5에서 은퇴) | 273 BrowserViewSelectionFailed(보기 전환이 선택 유지), 274 BrowserRowBackgroundFailed(목록 행 교대·hover 바탕), 275 BrowserColumnResizeFailed(열 머리 끌기), 276 BrowserScrollFailed(타일·목록 스크롤 막대), 277 BrowserDetailsFailed(Details 행 종류·배열 펼침·추가), 278 BrowserDetailsDockFailed(Details 탭 닫기·다시 열기), 279 ProjectSettingsFailed(16.11절), 280 SpectrumEdgeFailed(색 스펙트럼 가장자리 끌기), 281 OutputLogFailed(16.13절), 282 TabCloseFailed(탭 닫기 버튼 — 다음 프레임 닫힘, 6.1절), 283 OutlinerHoverFailed(Outliner 행 hover 바탕), 284 OsFileDropFailed(OS 파일 놓기 — ST8a6부터 끌기 견본 파일 칸만, 옛 이름 BrowserOsDropFailed), 285 DropCandidateFailed(끌기 후보 강조 — 36장), 286 WindowFlashFailed(Window Flash·Request Attention — 39.1절), 287 ListsFailed(39.2절), 288 GameUiFailed(39.3.3절), 289 GameUiMoreFailed(39.7절) | Content Browser·Outliner·Output Log·Colors 탭, 프로젝트 설정 창 |
| `--self-test`(도구 글꼴 — 33.14절) | 294 ToolFontFallbackFailed(CJK 한자·가나·박스 그리기·한글·라틴 글자마다 고른 face — `ToolFontSelfTest.cpp`) | 시작 직후 |
| `--self-test`(웹 이미지 상태 — 16.12절) | 295 WebImagesStateFailed(가짜 loader로 Start·Stop·Reset·캐시 삭제 중 버튼 — `WebImagesStateSelfTest.cpp`) | Web Images 탭 페이지(창 밖) |
| `--accessibility-check` | 18 AccessibilityCheckFailed | 숨긴 갤러리 창을 다른 스레드의 OS 접근성 클라이언트로 읽고 조작한다. 막힌 단계는 로그에 남는다(`AccessibilitySelfTest.cpp` — 53.14.7절) |
| `--web-image-test=<URL>` | 12 RemoteImagePixelsFailed | 내려받은 이미지를 그린 픽셀 확인(`RemoteImageSelfTest.cpp` — ToolTests `Native.RemoteImage.pixels`가 회색 JPEG을 내준다) |
| `--web-images-gallery-test=<URL>` | 13 | Web Images 탭 일괄 로드·멈춤·캐시 삭제·다시 로드(`WebImagesGalleryTest.cpp` — ToolTests `Native.RemoteImage.gallery` 시험 서버가 단계별 요청 수를 검사) |
| `--web-images-gallery-test=<URL> --web-images-priority-test` | 14 | 화면 안 칸이 화면 밖 느린 요청보다 먼저 오는지(ToolTests `Native.RemoteImage.gallery-priority`) |
| 시작(모든 실행) | 15 | 견본 목록 `Content/WebImages.json5`를 읽지 못함(원인은 Error 로그 — 16.12절) |
| 뷰포트 self-test | 121–128 | `ViewportSelfTest.cpp` |
| 월드 위젯 self-test | 141–152, 156, 159–161 | `WorldWidgetSelfTest.cpp` |
| 셰이더 다시 읽기 self-test | 170 | `ShaderReloadSelfTest.cpp` |
| 창 표시 self-test | 180–184 | `WindowPresentSelfTest.cpp` |

- 견본 탭 self-test는 구조(자식 순서·개수)가 아니라 부품 접근자(`GalleryWindow::Outliner()`·`ContentBrowser()` — 각각 ST9a5·ST8a6에서 견본과 함께 지움)로 확인한다(26.14절 D22).

- `--self-test`: 탭 전환(탭 머리를 실제 좌표로 누름), 행 비활성(활성 체크 상자를 누르면 행이 비활성 brush·전경색으로 그려짐), 올림 상태 전경색(단순 버튼 레이블), 도킹 분할선 끌기·탭 이동을 단언한다.
- `--snapshot`: 탭마다 `Saved/UiDemo/Gallery-<탭>.ppm`을 쓴다. 프로젝트 설정 창(독립 창 — 16.11절)도 `Gallery-Project Settings.ppm`으로 쓴다.
- 웹 이미지 시험(`--web-image-test`·`--web-images-gallery-test`)은 Rocks.ToolTests가 로컬 시험 서버를 띄워 자동으로 돌린다. 시한은 그 바깥 실행에만 둔다.
- 사람 확인: UE 5.8 갤러리(SlateViewer 프로그램이 기본으로 연다 — Programs/SlateViewer/Private/SlateViewerApp.cpp 75–78행 `RestoreStarshipSuite`, 또는 Unreal Insights 메뉴 "Starship Test Suite" — InsightsMenuBuilder.cpp 161–171행)와 나란히 보고 다른 점을 이 장이나 15장에 적는다.

### 16.9 전수 목록

갤러리가 빠짐없이 덮어야 하는 구현 부품과 기능의 목록이다(리뷰어 전수 조사 2026-11-25 — UiCore·UiFramework·UiWidget·UiScreens·UiWorld·UiRender·TextLayout 공개 헤더 전부). 행을 고르는 기준이고, 부품이 생기거나 없어지면 이 목록을 먼저 고친다.

#### 16.9.1 부품

- **UiCore**: Brush(모드 None·Image·Box·Border·RoundedBox, 네 반경, 알약, 외곽선, mirror, uv), StyleBrush, ThemeColors(61 slot, JSON 세 단계 Load), ColorRef(Specified·Theme·Foreground·SubduedForeground·Style), ButtonStyle·CheckBoxStyle·DockTabStyle·TextStyle·FontStyle(자간)·Typeface 12종, StyleSet·AddCoreStyles(UE 키 8개), 선언형 Make·Build·Bind·Bindable·ElementAttribute, KeyChord, NavigationRule, HitGrid(회전된 요소 hit), CacheRoot·PaintCacheStats, WidgetSurface·WidgetSurfaceScene.
- **UiFramework 컨트롤**: Button(클릭·터치·누름 방식, 상태 이벤트, tint·전경·내용 여백), CheckBox, ComboBox, MenuAnchor(배치 13종·창 안 맞춤·Esc·바깥 누름), ActivityIndicator(원형·선형, 조각 수·반경·주기·축·brush), ProgressBar(방향 7종, Scale·Mask, marquee, BindValue), Slider(세로·step·snap·잠금·컨트롤러 잠금·손잡이 들여쓰기), SpinBox(범위·소수 자릿수·드래그 끄기·확정 사유), InputKeySelector(보조 키·게임패드·Esc 취소), RadialSlider(각·오프셋·손잡이·바늘), Timeline(눈금·마커), ScrollBar, Image, tooltip(대화형·지연·등장 시간).
- **텍스트**: TextLabel(줄바꿈 정책·정렬·말줄임·장식·그림자·자간·ParagraphMetrics·최소 폭·HitText·CaretPosition), 문자 체계(라틴·한글·아랍 RTL·BiDi·이모지·수학), 글꼴 렌더링 선택(방향·shaping 방식·hinting — 데모가 노출할 때).
- **목록**: ListView(선택 방식 넷, 행 높이, 휠, 포인터 스크롤, 이동 선택, ScrollIntoView, ScrollToEnd, 터치 팬), TreeView(펼침·모두), TileView(타일 너비), TableRowSource.
- **배치**: HorizontalStack·VerticalStack·StackPanel, Grid(span·layer·nudge·채움 비율), UniformGrid, WrapStack(줄바꿈 선택 사항), Overlay, SizeBox(최소·최대·고정·종횡비), Frame, SlotPresenter, AnchorCanvas, FitBox(맞춤 7 × 방향 3), ScaleLayer, ScrollView(휠 정책·막대 표시 정책·Reserve·Overlay 배치·scroll padding·터치·오른쪽 드래그), Switcher, Carousel·CarouselPage, DockManager(역할·분할·탭 끌기·분리 창·spawner·배치 JSON), WindowTitleBarArea.
- **표면·효과**: CachePanel, OffscreenLayer, BackgroundBlur, PostBufferUpdate, Viewport.
- **앱·입력·명령**: CommandSet·BindingManager·CommandList·SetCommands, 타이머(StartTimer·StartFrameTimer), 초점(SetFocus·MoveFocus·Navigate·게임패드), tooltip 상태, AccessibleTree, 커서(SetCursorOverride), SetTheme, InputAdapter·TouchPan.
- **Widget 층 전용**: RichTextBlockWidget(+RichTextStyle·Decorator·ImageDecorator), EditableText·EditableTextBox·MultiLineEditableText(Box)Widget, ExpandableAreaWidget, ComboBoxString·KeyWidget, CarouselWidget(자동 넘김)·CarouselNavBarWidget, SafeZoneWidget, DynamicEntryBoxWidget(+RadialBoxSettings — 원형 배치는 private `EntryPatternPanel`), ListViewWidget::UseObjectItems·WidgetPool, UserWidget·UserWidgetAnimation·WidgetAnimation(채널·재생 방식), WidgetTransform, Widget 공통(SetToolTipText·SetAccessibleText·SetNavigationRule·SetCursor), MVVM 바인딩(WidgetFieldBindings·WidgetModelSource·WidgetPropertyBinding·WidgetEventBinding).
- **Widget 층 감싼 것(이름 대응)**: Button·CheckBox·ComboBox·MenuAnchor·Image·ProgressBar·Slider·SpinBox·RadialSlider·ScrollBar·InputKeySelector·Throbber·CircularThrobber·TextLabel·Border(Frame)·SizeBox·Spacer·NamedSlot·NativeWidgetHost·Overlay·CanvasPanel(AnchorCanvas)·GridPanel·UniformGridPanel·HorizontalBox·VerticalBox·StackPanel·StackBox·WrapBox·ScaleBox(FitBox)·WidgetSwitcher·ScrollBox·InvalidationBox(CachePanel)·OffscreenLayer·BackgroundBlur·PostBufferUpdate·Viewport·WindowTitleBarArea·ListView·TileView·TreeView Widget.
- **UiScreens**: Screen(입력 모드), ScreenStack·Queue·Switcher(초점 복구·플레이어별 초점)와 Widget 판, ScreenTabListWidget, HardwareVisibilityWidget, ScreenInputRouter·ScreenDeviceState.
- **UiWorld·UiRender**: 월드 위젯(갤러리 밖 — WorldWidgetSelfTest), 렌더 기반(Effects가 간접으로 보인다).

#### 16.9.2 공통 기능(Behavior 탭)

비활성(행 체크 상자 — Widgets), 렌더 변환(회전·배율·기울기·pivot과 변환 뒤 hit — 각도 슬라이더로 돌린 버튼을 계속 누를 수 있음), 불투명도, 자르기, 가시성 5종(자리 차지·hit 차이), 전경색 상속(올린 버튼·흐린 전경), 커서 11종, 초점 이동 규칙(Wrap·Stop·Explicit — 초점 표시 UW4b 뒤), 접근성 트리 표, 타이머 카운터, 속성 바인딩(Bind로 슬라이더 → 색·진행 값), volatile·캐시(Effects), 테마 전환(Colors), 명령(Editor Parts), 오른쪽에서 왼쪽 흐름(Layout·Text), 배율(Layout), 터치 팬·게임패드(설명과 사람 확인 목록).

### 16.9a 빠진 행(UW4b 리뷰 2026-11-26)

16.4·16.6절 표에 "있음"인데 아직 갤러리에 없는 행이다. UW4b 2차(콤보·숫자 입력·tooltip·토글·라디오)를 넣을 때 함께 넣는다.
- Widgets: 선형 throbber(UE SThrobber — 조각 이미지는 UW4s 뒤), Combo Button(`MenuAnchor`), No Border Button, Button Click Methods(누름·뗌·정확한 클릭), 세로·단계 슬라이더, 진행 방향 7종·Mask 채움, 값 레이블(슬라이더·원형 슬라이더·타임라인·체크 상자 — 16.1절), 타임라인 눈금·마커 설정.
- Effects: PostBufferUpdate 행, CachePanel 캐시 통계 레이블, OffscreenLayer phase.
- Layout: SizeBox(최소·최대·비율), Frame(SBorder), SlotPresenter, StackPanel 오른쪽에서 왼쪽, 도킹 역할(Panel·Document)과 배치 JSON 견본.

### 16.10 막힌 것과 푸는 방법

| 대상 | 막힌 이유 | 방법 | 단계 |
|---|---|---|---|
| 목록 셋, MenuAnchor 열기, 화면 컨테이너, 캐러셀 자동 넘김, UserWidget 애니메이션, 타이머·접근성 트리·테마 견본 | `Application`을 생성자·인자로 받는다 | `Element::FindApplication()`(16.5절) | UW4a2 |
| Widget 층 전용 부품 | Element 공개판이 없고, Widget 층은 ObjectRegistry·WidgetTree·`WidgetTextShaper`가 필요하다 | 갤러리 Widget 호스트: GalleryContext에 ObjectRegistry·WidgetTree를 두고, DemoText로 `WidgetTextShaper`를 구현해 `TakeElement` 결과를 행에 넣는다 | UW4a2 |
| 이미지·9분할 Box·Border·ProgressBar Mask·throbber 조각 brush·rich text 이미지·Viewport 장면 | 등록된 텍스처가 없다 | 시작할 때 절차 생성 텍스처(체크무늬·9분할 테두리)를 BrushTexture 표에 넣어 GalleryContext로 넘긴다 | UW4a |
| 초점 이동·Focus Rectangle | Behavior 탭 Focus Outline 행(UW4f1) | 편집 텍스트 억제 견본은 UW4f2 | UW4f2 |
| CachePanel 효과 | 캐시 통계를 읽을 길이 없다 | 호스트가 `CacheRoot::LastUpdate()`를 레이블로 넘기는 콜백 | UW4a |
| 터치 팬·게임패드 컨트롤러 잠금 | 기기가 필요하다 | 행에 설명, 사람 확인 목록 | — |

### 16.11 프로젝트 설정 창

UE Project Settings 창(`SSettingsEditor`·`SSettingsEditorCategoryTree`·`SSettingsSectionHeader`)과 같은 모양의 독립 창 견본이다(사용자 브랜치 병합 2026-12-04, 33.13절 — 독 연결 없는 독립 창). 설정은 UiDemo 안의 견본이고 엔진 설정·프로젝트 파일을 읽거나 바꾸지 않는다. 창 안에 "Showcase settings - changes are not saved to a project."를 적는다.

- **열기**: View > Project Settings...가 크기 조절되는 비모달 창을 연다(`DemoProjectSettingsWindow`). 열려 있으면 새로 만들지 않고 그 창을 앞으로 가져온다. 닫은 뒤 다시 열면 같은 보기(`ProjectSettingsView`)를 새 창에 담아 편집한 값이 남는다. 이 창은 OS 파일 끌기를 받지 않는다(`IsSettingsWindow`로 거른다).
- **탐색**: 왼쪽에 All Settings와 Project·Game·Engine·Platforms·Plugins 범주, 범주 아래 설정 항목. 범주 제목은 고를 수 없고 항목을 고른다. 처음 고른 항목은 Project의 Maps & Modes다. 고른 항목은 SelectInactive 바탕이다. 다른 항목을 고르면 검색어를 지운다.
- **오른쪽**(UE `SSettingsEditor` — 디테일 뷰 위에 자기 검색 상자, `bCustomFilterAreaLocation`): 검색 상자, "범주 - 항목" 제목·설명·Import/Export(자리만, 꺼 둠), 견본 안내, 그 아래 이름·값 격자(35장 `PropertyGrid` — 위 줄 숨김 `showFilterArea = false`, 검색 상자 글자를 `SetSearchText`로 넘긴다). 원본은 `ProjectSettingsSource`(FieldSpec 표 → 격자 항목, 값은 원본이 쥔다 — 섹션을 바꾸거나 창을 닫았다 열어도 남는다).
- **격자 구성**: 섹션 하나를 고르면 루트 = 그 섹션의 묶음(범주 — UE 설정 객체의 Category), Selected Game Director는 Default Modes 아래 묶음(Group)이다. All Settings는 UE의 여러 최상위 객체(`bAllowMultipleTopLevelObjects`) 대신 루트 = 섹션("Project - Maps & Modes" 범주), 그 아래 묶음(Group)이다(여러 최상위 객체 머리는 ST6a로 미룸 — 35.7). 섹션을 바꾸면 검색을 지우고 Refresh한다.
- **검색**: 격자 검색 그대로(낱말 AND, 속성·묶음 이름 — 섹션 하나를 볼 때 묶음은 범주라 보기 설정 "Show Child On Category Match"를 켜 둔다, 맞은 조상 펼침·끝나면 복원, 맞은 글자 강조). 검색 상자는 늦춘 알림이다(UE `DelayChangeNotificationsWhileTyping`). 결과가 없으면 격자 빈 결과 문구(UE "All results have been filtered...").
- **값 종류**: 글자·체크 상자·선택(콤보 — Default Maps는 레벨 썸네일 + 콤보)·숫자(실수·부호 있는 정수·양의 정수 — 범위 제한)·배열(격자 배열 머리·원소 — 더하기·비우기·원소 메뉴, Editor Template Map Overrides 원소는 글자). 되돌리기는 격자 오른쪽 열(기본과 다를 때). Use Splitscreen을 끄면 분할 배치 행이 비활성(UE `EditCondition`이 다른 속성 — 체크 상자 없이 행만 꺼진다). 배열에 더하면 머리가 펼쳐진다(35.11.34). 행 메뉴 Copy·Paste는 값 글자다(참·거짓 "True"·"False", 선택지 이름, 숫자 — 맞지 않는 글자는 경고하고 바꾸지 않는다).
- **이름**: 견본 값은 Rocks 이름을 쓴다(16.14절 표 — Game Director·Game HUD·Pawn, 프리팹 접두사 PF_).
- **확인**: self-test 279 ProjectSettingsFailed — 열기, 항목 고르기, 값 편집 뒤 다른 항목에 갔다 와도 원본 값·새 행 값이 같음, 정수 종류·범위, All Settings 검색·빈 결과 문구, 창 닫기·다시 열기 뒤 값 유지. 사람 확인: 다른 크기·DPI에서 구분선과 내용.

### 16.12 Web Images 탭

원격 이미지(Docs/Design/Networking/RemoteImage.ko.md — HttpCache·RemoteImage·UiRemoteImage) 견본이다.

- **목록**: `Programs/UiDemo/Content/WebImages.json5`(`WebImageCatalog` — `{ version: 1, images: [ { title, url, credit } ] }`, 주소 384개는 모두 다르다 — 같은 주소는 캐시에서 한 이미지가 된다). 파일이 없거나 형식이 틀리면 Error 로그와 시작 실패 15다(조용히 빈 탭으로 넘기지 않는다).
- **격자**: `TileView` + 세로 스크롤 막대(`WebImageGrid` — 보이는 칸만 배치). 칸은 둥근 카드(그림 상자·제목·상태 글 Queued·Loading·Refreshing·Ready·오류 이름)이고 툴팁은 제목과 출처다. 카드 바탕·상태 색은 테마 자리 색이라 테마를 바꾸면 따라간다.
- **동작**: Load All은 모든 칸을 대기로 두고 화면 안 칸부터 동시에 `WebImagesMaxActive`(4)개씩 내려받는다. 화면 밖 느린 요청이 슬롯을 막으면 내려놓고 다시 대기시킨다. Stop은 진행 중 요청을 내려놓는다(받은 이미지는 남는다). Clear Cache는 디스크 캐시를 지우고 모든 칸을 비운다(지우는 동안 버튼을 끈다). 다시 읽는 동안에는 새 요청이 끝날 때까지 이전 이미지를 보인다. Widgets 탭의 Web Image 행(주소 입력·Load·Clear)도 같은 presenter를 쓴다.
- **이미지 경계**: 탭은 presenter를 직접 부르지 않고 `WebImageLoader`(SetUrl·State·Error — 뷰 하나의 요청과 상태)를 거친다. 갤러리는 `PresenterWebImageLoader`(공유 `RemoteImagePresenter`를 감쌈 — 상태는 뷰 그대로)를 넘기고, self-test는 가짜를 넘겨 네트워크 없이 상태를 직접 넘긴다. 페이지보다 loader가 오래 산다.
- **확인**: ToolTests `Native.RemoteImage.gallery`·`gallery-priority`·`pixels`(16.8절 — 실제 서버, 화면 안 우선·내려놓기 포함). 기본 `--self-test` 295 WebImagesStateFailed(`WebImagesStateSelfTest.cpp`)는 가짜 loader와 견본 6칸으로 상태 기계를 결정적으로 본다(창에 붙이지 않은 페이지라 보이는 칸이 없어 목록 순서로 고른다 — 화면 안 우선·내려놓기는 ToolTests 몫).
  1. 처음: 대기 6·멈춤, Load All·Clear Cache 켜짐, Stop 꺼짐.
  2. Start → Pump: 앞 4칸 요청(동시 상한 `WebImagesMaxActive`), 대기 2·진행 4, Load All 꺼짐·Stop 켜짐. 다시 Start는 아무것도 안 한다.
  3. 0번 Ready·1번 Failed(NotFound) → Pump: 완료 1·실패 1(칸 상태 글·오류 이름), 남은 2칸 요청.
  4. Stop: 진행 중 요청을 모두 놓고(SetUrl 빈 주소) 완료 1·실패 1·대기 4, 멈춤. 멈춘 뒤 Pump는 거짓.
  5. 다시 Start: 받은 칸도 대기로 다시 요청한다. 즉시 끝나는 요청(캐시 적중 — SetUrl 안에서 Ready)은 진행 슬롯을 쓰지 않고 바로 완료, 거절(SetUrl Busy)은 그 칸 실패 Busy — 둘 다 한 Pump의 제출 수(상한 `WebImagesMaxActive`)에는 든다. 나머지를 끝내면 대기·진행 0·멈춤, 완료+실패 = 6.
  6. 캐시 삭제 중(SetCacheStatus 참): 세 버튼이 꺼지고 Start는 무시. Reset: 모든 칸의 요청·이미지를 놓고 대기 6. 삭제 끝(거짓·빈 글): Load All 다시 켜짐.

### 16.13 Output Log 탭

엔진 `OutputLog` 부품(ToolElements — 37장 OL1)을 담은 탭이다.

- 부품: 위 검색 "Search Log"·"Filters" 메뉴, Mono 9 줄 목록(경고·오류 색), 아래 콘솔 입력이다. 로그는 Core `RingLogSink`(최근 `GalleryOutputLogCapacity` 1000줄)이고 UiDemo가 도구 로그 시스템에 단다.
- 명령(UiDemo `OutputLogView`): `help`, `clear`, `log <내용>`(Info로 남김)이다. 그 밖은 ConfigContext가 있으면 엔진 콘솔 명령(CVar)으로 보낸다. 명령 메아리·답은 분류 "Console" 줄로 sink에 바로 쓴다. 제안은 명령 이름 셋, 이력은 실행한 명령이다.
- 확인: self-test 281 OutputLogFailed.
  - sink 줄이 목록에 나타난다.
  - Messages None이 정보 줄을 숨긴다.
  - 명령 입력이 답 줄을 더한다.
  - 시계는 `ManualClock`으로 넘긴다.

### 16.14 견본 자산 형식 이름(UE 대응)

Rocks 화면(에디터 패널·견본)은 Rocks 이름만 보인다(16장 머리 — 화면에 UE 이름을 적지 않는다). 이름의 근거는 각 설계 문서이고, 아직 Rocks 설계가 없는 것은 여기서 정한다. 이 표를 처음 쓴 Content Browser 견본(`browser_types`)은 Rocks Strata ST8a6에서 지웠고, 지금은 Strata Asset Browser 형식 표(`AssetBrowserType`)와 Details·프로젝트 설정 견본의 이름 기준이다.

| UE | Rocks | 근거 |
|---|---|---|
| Blueprint | Prefab(접두사 PF_) | Prefab 설계 |
| AnimSequence | AnimationClip | 애니메이션 설계 |
| SoundCue | SoundEvent | AudioSystem 설계 |
| SoundAttenuation | AttenuationSettings | AudioSystem 설계 |
| ParticleSystem·Niagara System | Effect | 컴포넌트 카탈로그 EffectComponent |
| Widget Blueprint(UserInterface) | WidgetAsset | UI 설계 |
| BlendSpace | AnimationBlend | 이 표에서 정함. 설계는 [애니메이션 블렌드](../AnimationBlend/README.ko.md) |
| AnimMontage | AnimationComposition | [애니메이션 컴포지션](../AnimationComposition/02-Terms.ko.md) 2.1절 |
| GameMode(GameModeBase) | GameDirector | 이 표에서 정함 |
| HUD | GameHud | UiDemo `GameHud` 견본 |

- GameInstance·PlayerController·Pawn·WorldStatic·Material·StaticMesh 등 UE와 같은 이름은 Rocks 설계가 같은 이름을 쓴다.
- Details 견본(`BrowserDetails`)은 고른 자산 형식에 맞는 속성 줄을 이름·값 격자(35장 `PropertyGrid`, 원본 `BrowserDetailsSource`)로 보인다(PGM). 머리(아이콘·이름·여러 개 선택 글자)와 동작 단추(Reimport·Find Source)는 격자 밖이다. 범주: Asset(Type·Path 읽기 전용), 형식별 넷(General·둘째·셋째·넷째 — 셋째 안에 묶음 두 단계). 값 종류는 글자·체크 상자·숫자·선택·참조(형식 아이콘 + 콤보)·색(ColorPickerButton)·배열(격자 배열 머리·원소 "Index [n]" — 더하기·비우기·원소 메뉴). 값은 편집할 수 있지만 견본 안에서만 바뀌고(같은 선택이면 보기 전환에도 남는다) 저장하지 않는다. 고른 것이 없으면 Asset 범주만 Type·Path "-"다. 속성·원소 키에는 자산 id가 들고(다른 자산의 같은 자리 속성과 펼침을 나누지 않는다), 범주·안 묶음 키는 이름으로 정한다(UE처럼 범주 이름으로 펼침을 기억). 행 메뉴 Copy·Paste는 값 글자다(색·배열 머리는 없다). 되돌리기는 격자 오른쪽 열, 검색·보기 설정은 격자 위 줄이다. self-test 277은 배열 펼침·더하기, 숫자·체크 편집 유지, 검색, 묶음 펼침, 색 선택기 열기를 격자 API(`Grid()`·`PropertyKey`)로 본다.
