## 31. 에디터 기본 부품(UW4c — 9.1절)

- 상태: 설계 개정 10(2027-01-02 — `ExpandableArea` 본문 채움 `fillBody`(31.6절), `ActionButton::SetIcon`(31.4절). 개정 9 2026-12-29 — 개정 9: `NoticeBoxStyle`에 뒤 여백 `trailingInset`(31.10절). 개정 8: `NoticeBoxStyle`에 아이콘 크기와 앞 여백, `NoticeBox::BindMessage`(31.10절). 개정 7: 좁은 콤보의 글자는 말줄임(31.7절). 개정 6: 확인 버튼으로 끝낸 이름 바꾸기의 초점(31.7절). 개정 5: `ExpandableArea` 본문 brush의 기본은 칠하지 않음(31.6절). 개정 4: 좁은 콤보의 글자 자르기(31.7절). 개정 3: `TextComboBox` 선택지별 툴팁(`toolTipFor` — Localization LZ5a3b3 요청, UE `SEnumComboBox`)과 `ComboBox` 펼침 행 꾸미기(`decorateRow`). 개정 1 초안, 개정 2 교차 검증 반영: self-test 종료 코드 8비트 문제, EditableComboBox를 UE 구조로, SuggestionTextBox 키 규칙·키 가로채기·재진입, ActionButton 여백·콤보 조건·스타일 기반, ErrorHint는 Hidden, ExpandableArea 높이 한도·통지 규칙, ExpanderArrow와 TableItem·Shift 토글, SegmentedControl 스타일·빈 고름·알림 개선, 기반 보강(접근성 역할·easing·펼침 배율·아이콘·글자 셰이퍼 주입), `ErrorText` 이름 충돌 → `InlineErrorText`, 갤러리 행 이름, 줄 번호·값 정정, 시험 보강). 이 장이 UW4c의 기준이다.
- 목표: 에디터 화면이 쓰는 남은 기본 부품을 UiFramework Element로 만든다. 갤러리 흉내가 아니라 디테일 패널(UW4d3)·메뉴·툴바(UW4d1)·도구 창이 그대로 쓸 부품이다. UE 5.8 Slate·ToolWidgets와 같은 구조·스타일 값에 Rocks 이름을 쓴다(UE 이름은 대응표에만).
- 바탕: 26장(UW4w)이 분할기·열 머리·검색 상자·경로 표시·제자리 이름 편집을 먼저 채웠고, 25장(UW4p)이 색 견본(`ColorBlock`)을, 24장(UW4n)이 `NumericEntryBox`를 채웠다. 16.4절 표의 그 행은 상태만 고친다(31.8). 남은 것은 아래 대응표의 부품이다.
- 공통 규칙: 글자를 그리는 부품은 모두 생성자에서 `SharedPtr<TextShaper>`를 받는다(SearchBox와 같다 — UiFramework에는 글꼴 서비스가 없다). 수정키는 `Application::IsShiftDown·IsControlDown`(누른 사용자 — `Button::ActivatingUser`)로 보고, 키보드 활성(Space·Enter)도 그때 눌린 수정키를 같은 규칙으로 쓴다. 콜백은 상태를 먼저 바꾼 뒤 부르고, 콜백 안에서 위젯이 지워지거나 다시 설정돼도 안전하다(SharedPtr로 자신을 붙잡고 부른다).

### 31.1 대응표

| UE | Rocks | 단계 | 출처 |
|---|---|---|---|
| `SSeparator` | `Separator` | c1 | `SSeparator.cpp` 22–26행(길이 16, 두께 3), `StarshipCoreStyle.cpp` 725행("Separator" = Recessed 단색) |
| `SHeader` | `SectionHeader` | c1 | `SHeader.cpp`(선·내용·선, 여백 5, HAlign Left 기본), 730–731행("Header.Pre/Post" — Common/Separator 9분할 그림, 흰색 50%, 두께 3) |
| `SHyperlink` | `Hyperlink` | c1 | `SHyperlink.h`(SButton + 글자, Hand 커서, OnNavigate), 527–538행(평소 점선 밑줄·올림 실선 밑줄·눌림 없음, 여백 0) |
| `SErrorText` | `InlineErrorText` | c1 | `SErrorText.cpp`(ErrorReporting.Box 바탕 색 인자 — 기본 (0.35, 0, 0), 흰 글자, 여백 (3, 0), 빈 글자면 Collapsed, 처음 오류 때 0.15초 세로 펼침), 262–266행 |
| `SErrorHint` | `ErrorHint` | c1 | `SErrorHint.cpp`(Icons.Error + 툴팁 = 오류 글자, 여백 (3, 0) 가운데, 빈 글자면 Hidden(자리 유지) 55–60행, 0.15초 펼침) |
| `SWarningOrErrorBox` | `NoticeBox` | c1 | `SWarningOrErrorBox.cpp`(둥근 4 외곽선 1 — Warning/Error 색, 여백 16, 아이콘 24 WarningWithColor·ErrorWithColor, 아이콘 뒤 16, 글자 Colors.White 자동 줄바꿈, 오른쪽 내용 칸), `StarshipStyle.cpp` 527–528행 |
| `SPrimaryButton`·`SPositiveActionButton`·`SNegativeActionButton`·`SSimpleButton`·`SActionButton` | `ActionButton` + `ActionButtonKind` | c2 | `ToolWidgetsStyle.cpp` 16–21행(ModifyContentPadding)·45–147행(종류별 스타일), `ToolWidgetsStylePrivate.h` 21–25행(기본 여백 (2, 3)), `ToolWidgetsUtilitiesPrivate.cpp` 31–85행(내용), `SActionButton.cpp` 100·171–188행, `SSimpleButton.cpp` 34행, `StarshipCoreStyle.cpp` 1457–1458행 |
| `SSegmentedControl<T>` | `SegmentedControl` | c3 | `SSegmentedControl.h` 233–566행, `StarshipCoreStyle.cpp` 1751–1776행 |
| `SExpanderArrow` | `ExpanderArrow` | c4 | `SExpanderArrow.cpp`(들여쓰기 = 깊이 × IndentAmount(기본 10), TreeArrow 16 × SubduedForeground, 누름 Down에서, Shift+누름 재귀 토글, 선 2 px 알파 0.15), `STableRow.h` 960–974행, 2248–2251행 |
| `SExpandableArea` | `ExpandableArea`(Element) | c4 | `SExpandableArea.cpp`(머리 NoBorder 버튼·화살표·제목 간격 (0, 0, 3, 0)·SmallBold, 머리 여백 (4, 2), 본문 여백 1, 테두리 Panel 둥근 4, 펼침 0.1초 CubicOut·접힘 CubicIn, MaxHeight는 위젯 전체 189–211행, SetExpanded도 통지 110행), 581–586행, `SlateTypes.cpp` 420행 |
| `STextComboBox` | `TextComboBox` | c5 | `STextComboBox.h`(문자열 선택지 콤보, 처음 고름, 고름 바뀜, 표시 글자 콜백) |
| `SEditableComboBox` | `EditableComboBox` | c5 | `SEditableComboBox.h` 105–347행, `StarshipCoreStyle.cpp` 1650–1653행 |
| `SSuggestionTextBox` | `SuggestionTextBox` | c5 | `SSuggestionTextBox.cpp` 199–419행, 목록 최대 높이 250, 팝업 여백 2 |

### 31.2 기반(c1 앞 — c0)

- 접근성: `AccessibleRole`에 Link·RadioButton·RadioGroup·ComboBox·TreeItem을 더하고, `AccessibleNode`에 펼침 상태(`Optional<bool> expanded`)와 체크 상태(`Optional<CheckState> checked`)를 더한다. 기존 체크 상자·콤보가 새 상태를 채운다.
- easing: UE `ECurveEaseFunction`의 CubicIn·CubicOut(필요한 것만)을 공용 함수로 둔다 — Core 수학에 같은 것이 있으면 그것을, 없으면 UiCore `Easing.h`.
- 펼침 배율 상자 `RolloutBox`(UiFramework Layout — UE `ContentScale`·`DesiredSizeScale`): 자식 하나의 원하는 크기에 세로 배율(0..1)을 곱하고 넘치는 부분을 자른다. 배율 애니메이션(길이·easing·방향)은 `UiTimer` 프레임 타이머로 진행하고 Application 시계(주입 시계)를 쓴다 — `InlineErrorText`·`ErrorHint`·`ExpandableArea`가 함께 쓴다(중복 금지). 루트(부모 없음)면 타이머 없이 끝값으로 바로 간다(30장 당김과 같은 규칙, 원인 로그 없음 — 정상 경로).
- 아이콘(자체 SVG, CoreIcons): Warning·Error·Info(16·24, 색 있는 판 — UE *WithColor 대응), Plus·Cross·Ellipsis·Check(12 — 콤보 버튼용). c1이 쓰므로 c0에서 더한다. UE 그림을 베끼지 않는다.
- 스타일(UiCore CoreStyles·StyleSet): `ButtonTextStyle`·`SmallButtonTextStyle`(UE SmallButtonText — Normal 10 + 말줄임, 작은 글꼴이 아니다), `SimpleButtonLabelAndIconStyle`((4, 1) — 기존 `SimpleButtonStyle()`은 아이콘 전용 (2, 1)), `PrimaryButtonIconStyle`(아이콘 있을 때 여백 (4, 1.5)·눌림 (4, 2.5, 4, 0.5)), `HyperlinkStyle`, `SegmentedControlStyle`, `ExpandableAreaStyle`, `NoticeBoxStyle`.
- 키 가로채기: `EditableText`·`EditableTextBox`에 `SetOnKeyPreview(Delegate<KeyReply(const KeyEvent&)>)`(UE OnKeyDownHandler) — 편집기가 키를 보기 전에 부르고 Handled면 편집기는 그 키를 무시한다. `SuggestionTextBox`가 ↑·↓·Tab·Enter·Escape를 먼저 받는다.
- 오류 표시 주입: 공통 인터페이스 `ErrorReporter`(SetError·HasError — UE IErrorReportingWidget; AsWidget은 두지 않는다 — 화면 요소는 만든 쪽이 들고 있다), `EditableTextBox::SetErrorReporter(SharedPtr<ErrorReporter>)`는 내장 오류 팝업 대신 그것에 알린다(UE SEditableTextBox ErrorReporting 인자). 없으면 지금의 내장 팝업이다.
- self-test 종료 코드: POSIX 종료 코드는 8비트라 256 이상은 잘린다(256 → 0 성공). UiDemo `Main`은 self-test 실패 번호를 Error 로그("Self-test failed with code {Code} ({Name})")로 남기고, 종료 코드는 번호가 255 이하면 그대로, 넘으면 255로 한다(번호는 로그가 진실). 이 장의 번호는 250–257이다.

### 31.3 UW4c1 표시 부품

- `Separator`: `Orientation`(Horizontal = 세로 목록 안의 가로선), 두께(기본 3), 색 `ColorRef`(기본 Recessed). 원하는 크기 (16, 두께)/(두께, 16). 맞힘 없음.
- `SectionHeader`: 내용 Element 하나와 정렬(Left 기본 — 왼쪽 선 자동 폭(0)·오른쪽 선 채움, Right 반대, Center·Fill 양쪽 채움). 선은 `Separator`(두께 3, 흰색 알파 0.5). UE "Header.Pre/Post"는 끝이 흐려지는 9분할 그림이지만 Rocks는 단색이다(차이 기록 — 그림 brush가 생기면 바꾼다). 내용 좌우 여백 5.
- `Hyperlink`: `Button` 파생. 글자 레이블 하나, `HyperlinkStyle{textStyle, underline(평소 점선·올림 실선·눌림 없음), padding 0}`, 커서 Hand. 누르면 `OnNavigate`; 콜백이 없고 `url`이 있으면 UiCore `LinkService`로 연다(27장 — 서비스가 없거나 거부하면 원인 경고 로그). 접근성 역할 Link. 밑줄은 27장 `LabelUnderline`(점선·실선).
- `InlineErrorText`(UE SErrorText — 이름은 `EditableTextBox::ErrorText()` 메서드와 겹치지 않게): `SetError(text)`·`HasError()`·`Error()`, `ErrorReporter` 구현. 빈 글자면 Collapsed(호출자가 정한 보이기는 기억했다가 오류가 생기면 되살린다 — UE CustomVisibility). 빈 → 있음일 때만 `RolloutBox` 0.15초 펼침. 바탕 색 `ColorRef` 인자(기본 ErrorBackground (0.35, 0, 0) — 경고 판은 호출자가 WarningBackground (0.828, 0.364, 0.003)를 준다), 글자 흰색, 여백 (3, 0), 자동 줄바꿈 선택.
- `ErrorHint`: 오류 아이콘(Error 16)과 툴팁(오류 글자), 여백 (3, 0) 가운데. 빈 글자면 **Hidden**(자리 유지 — UE 55–60행), 빈 → 있음일 때 0.15초 펼침. `ErrorReporter` 구현.
- `NoticeBox`: `NoticeKind`(Warning·Error, Rocks 추가 Info — UE InfoWithColor는 Foreground지만 Rocks는 Primary 외곽선으로 구분), 메시지(`Text` — 붙은 창의 언어로 보인다, 자동 줄바꿈 기본), 아이콘 24(색 있는 판), 여백 16, 아이콘 뒤 16, 글자 흰색(UE Colors.White), 오른쪽 내용 칸 하나(가로 Right·세로 Center 기본). 테두리 둥근 4 투명 바탕 외곽선 1 종류 색.

### 31.4 UW4c2 ActionButton

- `ActionButtonKind`: Default, Primary, Positive, NegativeWarning, NegativeError, Simple(UE EActionButtonType). 종류별: Default = Button 스타일·글자 SmallButtonText, Primary = PrimaryButton(아이콘이 있으면 `PrimaryButtonIconStyle`)·글자 PrimaryButtonText, Positive = Button + Plus 아이콘 AccentGreen, NegativeWarning = Warning 아이콘·아이콘 색 Warning, NegativeError = Error 아이콘·아이콘 색 Error, Simple = 글자가 있으면 SimpleButtonLabelAndIcon (4, 1)·없으면 SimpleButton (2, 1), 왼쪽 정렬, 아이콘 전경색(콤보일 때는 SimpleComboButton 스타일 — UE SActionButton 18행).
- 내용 여백: 기본 (2, 3)(3 = (22 − 16) / 2 — UE 버튼 높이 22, 아이콘 16)에서 위·아래를 버튼 스타일 NormalPadding.Top으로 **바꾼다**(UE ModifyContentPadding — 빼지 않는다). 상수는 출처 행과 함께.
- 내용: 아이콘 + 간격 3 + 글자. 아이콘이 없으면 0×16 빈칸으로 높이를 지키고, 빈 글자는 Collapsed(UE MakeButtonContent).
- `SetIcon(icon)`은 만든 뒤 아이콘만 바꾼다(잠금 단추의 열림·잠김). 아이콘 없이 만든 버튼이면 InvalidArgument다.
- 콤보가 되는 조건은 `onClicked`가 **없을 때**다(UE SActionButton 100행) — 그때 메뉴 팩토리로 `MenuAnchor` 콤보 버튼. 아래 화살표는 기본 없음(`hasDownArrow` 인자 — UE SetHasDownArrow(false)). 둘 다 없으면 InvalidArgument(원인 로그).
- 스타일 표는 UiCore `ActionButtonStyle`(종류·버튼 스타일·아이콘·아이콘 색·글자 스타일·여백·가로 정렬).

### 31.5 UW4c3 SegmentedControl

- 선택지 `SegmentOption{value(uint64), text, icon(선택), toolTip, visible, horizontalAlignment}`. `horizontalAlignment`는 칸 안 내용 가로 정렬이다(기본 Center — UE `SSegmentedControl::FSlot` HAlign_Center, SSegmentedControl.h 37·307행; UW4e 갤러리 대조에서 더함). 체크 상자 여백(스타일)은 Button 파생 형식 여백 칸에 들어 `Construct`의 내용 여백이 덮지 않는다(UW4e — 앞서 여백이 지워져 좁은 칸의 글자가 옆 칸으로 넘쳤다). 내용은 아이콘 + 간격 8(둘 다 있을 때) + 글자(SmallButtonText). `UniformGrid` 칸마다 체크 상자 하나 — 체크 상자 여백 (8, 3), 상태 색 없음(평소)·Hover(올림)·Header(눌림)·Dropdown(고름 — 고른 칸의 올림·눌림도 Hover·Header, UE 1751–1776행), 첫·가운데·끝 스타일 셋(UE Starship은 같다). 바탕 Input 둥근 InputFocusRadius, 칸 여백 UniformPadding 1(오른쪽 0 — 바탕 오른쪽 여백으로), 줄당 칸 수(0 = 한 줄). 칸 체크 상자는 초점을 받지 않는다(초점은 컨트롤 하나).
- 고름: 하나(기본) 또는 여럿(`multiSelect` — Shift·Ctrl+누름이 더하기·빼기, 그냥 누름은 그것 하나만). `allowEmpty`는 여럿 고름에서 수정키로 마지막 하나를 뺄 때만 의미가 있다(UE CommitValue 499–535행 — 수정키 없이 누르면 다시 고른다).
- 콜백: `OnValueChanged(value)`(고름이 바뀐 그냥 누름), `OnValuesChanged(values)`(고름 집합이 바뀔 때마다), `OnValueChecked(value, state)` — Rocks는 실제로 바뀐 값만 정확한 상태로 알린다(UE는 여럿 고름에서 고른 칸을 그냥 누르면 선택이 남는데도 Unchecked를 보낸다 — 557행, 개선).
- 키보드(Rocks 개선 — UE는 체크 상자마다 초점): 컨트롤이 초점을 받고 ←·→가 하나 고름을 옮긴다(여럿 고름이면 초점 칸만 옮기고 Space가 토글, Shift·Ctrl+Space는 수정키 규칙). 접근성 역할 RadioGroup(하나)·Group(여럿), 칸은 RadioButton·CheckBox와 체크 상태.
- 칸 글자 바꾸기(LZ18b3): `SetSegmentText(index, text)`는 칸을 다시 만들지 않고 글자만 바꾼다. 고름·초점은 그대로다. 범위 밖 번호, 빈 글자, 글자 없이 만든 칸은 `InvalidArgument`다.

### 31.6 UW4c4 ExpanderArrow·ExpandableArea

- `TableItem` 확장: `{key, depth}`에 `hasChildren`·`expanded`·`lastChild`·`wires`(깊이별 bit — 64단계까지, 넘는 깊이는 선 없음)를 더한다. 필드만 늘어 기존 `TableRowSource::BindRow` 구현은 그대로다. `TreeView`가 펼친 목록을 만들 때 계산한다.
- `ExpanderArrow`: `Bind(const TableItem&, WeakPtr<TreeView>)`로 행이 재사용될 때마다 다시 잇는다(트리는 약한 참조 + key — 행이 트리보다 오래 살아도 안전, 트리가 없으면 누름 무시). 들여쓰기 = max(0, 깊이 − 기본 깊이) × `indentAmount`(기본 10), 화살표 TreeArrow 16(Foreground, 포인터가 화살표 칸 위에 있을 때만 ForegroundHover — 들여쓰기 자리에서는 밝아지지 않음)에 SubduedForeground를 곱한다, 자식이 없으면 Hidden(자리 유지), 누름은 Down에서, 초점 받지 않음. Shift+누름은 `TreeView::SetExpandedRecursive(key, !expanded)` 토글(UE STableRow 960–974행). 선(`drawWires`): 깊이마다 세로선(x = 깊이 × 들여쓰기 − 3), 마지막 자식은 반 높이, 펼친 항목은 아래 반, 가로선은 자식이 있으면 끝을 10 줄인다(UE 140행), 두께 2, Foreground 알파 0.15.
- Outliner 견본(26장)의 손수 만든 펼침 버튼(들여쓰기 14·버튼 14)을 `ExpanderArrow`(10·16 — UE 값)로 바꾸고 캡처·`ExpanderButton()` self-test를 맞춘다.
- `ExpandableArea` Element: 머리(NoBorder 버튼 — 화살표 + 간격 3 + 제목 SmallBold, 또는 머리 내용 Element, 머리 여백 (4, 2)), 본문 Element(여백 1), 테두리 Panel 둥근 4(본문 brush를 따로 주면 머리만 테두리 — UE bBodyDiffers. 주지 않으면 본문 틀은 아무것도 칠하지 않아 전체 테두리가 보인다 — UE BodyBorderImage의 기본은 null이다), 처음 펼침(UE InitiallyCollapsed false가 기본), 펼침 애니메이션 0.1초(펼침 CubicOut·접힘 CubicIn, `animate` 끄면 바로 — `RolloutBox`), 최대 높이는 위젯 전체(머리 포함) 원하는 높이를 자른다(UE 189–211행), 최소 폭. `SetExpanded(expanded, notify = true)` — UE처럼 프로그램 변경도 `OnExpansionChanged`를 부르고, `notify = false`로 끌 수 있다. 머리는 Enter·Space로 토글. 접근성: 머리 역할 Button + 펼침 상태.
- 본문 채움 `Args::fillBody`(기본 끔 — UE `SContentBrowserSourceTree`처럼 영역을 분할 막대의 칸에 넣을 때): 본문이 원하는 높이 대신 머리 아래 남은 높이를 모두 쓴다. `RolloutBox::SetFillAllotted`가 그 배치다.
- UiWidget `ExpandableAreaWidget`은 이 Element를 감싼다(옛 자체 구현은 같은 단계에서 지운다). UMG처럼 위젯의 `SetExpanded`는 통지하지 않으므로 `notify = false`로 부르고, 사용자 누름 통지만 위젯 이벤트로 넘긴다(이중 통지 없음). 위젯은 지금처럼 접힘이 기본이라 생성 때 접힘을 넘긴다. 머리 여백은 (4, 4, 4, 4)에서 UE (4, 2)로 바뀐다.

### 31.7 UW4c5 콤보 가족

- `TextComboBox`: `ComboBox` 위 문자열 선택지(소유 복사) — `SetOptions(Span<const StringView>)`, `Select(index)`, `SelectedText()`, `OnSelectionChanged(index, text, cause)`, 표시 글자 콜백 선택(UE OnGetTextLabelForItem).
  - 선택지별 툴팁(개정 3): `Args::toolTipFor`(`LabelFactory` — `Delegate<Text(usize)>`). UE `SEnumComboBox`(EditorWidgets `SEnumCombo.cpp`)는 펼침 항목마다 enum ToolTip 메타를 툴팁으로 달고(206행 `AddMenuEntry`의 툴팁 인자), 머리에는 고른 값의 툴팁을 단다(113·161행 `GetCurrentValueTooltip`). 같게 한다.
    - 펼침 목록: 행마다 `SetTextToolTip`(공용 글자 툴팁)으로 그 Text를 단다. 내용(글자)은 HitTestInvisible이라 툴팁은 행(`ComboRow`)에 건다 — `ComboBox::Args::decorateRow`(아래)로.
    - 머리: 고른 선택지의 Text를 안쪽 `ComboBox`(`Combo()`)에 단다 — UE도 안쪽 `SComboButton`에 `ToolTipText`를 단다. 툴팁 주인은 가장 깊은 것이 이기므로 호출자가 `TextComboBox`에 단 툴팁을 덮지 않는다. `Initialize` 끝(처음 고름 — `ComboBox::Construct`는 고름 사건을 보내지 않는다), 고름 사건(사용자·`Select`·`SetOptions`가 푼 경우), `SetOptions` 끝(번호만 옮겨도 사건이 없고, 같은 번호라도 문구가 바뀌었을 수 있다)마다 다시 단다. 고른 것이 없으면 뗀다. 문구가 마지막에 단 것과 같으면(`Text::IsIdentical`) 다시 달지 않는다 — 다시 달면 툴팁 revision이 올라 hover 중인 툴팁이 지연 전에 닫힌다(`SetOptions`를 자주 부르는 디테일 행). 순서는 공통 규칙대로 머리 툴팁을 고친 뒤 `OnSelectionChanged`다. `TextComboBox`가 사라지면 안쪽 콤보의 모델 콜백을 푼다(`DisconnectModel`).
    - 빈 Text(`Text::IsEmpty` — 기본 생성 Text·빈 원문)는 툴팁 없음이다. 경고하지 않는다: 무효 Text는 기본 생성 Text뿐이라 "없음"을 돌려주는 정상 값과 가릴 수 없다(`labelFor`가 무효를 실패로 보는 것과 다르다 — 툴팁은 덧붙임이다). `toolTipFor` 안의 Text 할당 실패도 같은 null 노드라 툴팁 없음으로 보인다.
    - 툴팁 할당 실패: 행은 목록 열기 실패(그 오류)다. 머리는 고름이 이미 바뀐 뒤라 호출(`Initialize`·`Select`·`SetOptions`·사용자 고름)을 실패시키지 않는다 — Error 로그를 남기고 툴팁을 뗀다(앞 선택지 문구가 남지 않는다).
    - `toolTipFor`가 비면 지금과 같다(툴팁 없음).
- 고른 것이 없을 때의 머리(개정 4): `ComboBox::Args::makeEmpty`가 머리 내용을 만든다(비면 지금처럼 빈 머리). `RefreshDisplay()`는 고름을 바꾸지 않고 머리만 다시 만든다. `TextComboBox`·`SearchableComboBox`는 `Args::emptyText`와 `SetEmptyText(Text)`로 글만 준다 — 디테일의 "Multiple Values", 후보에 없는 클래스 이름처럼 "값은 있으나 선택지에 없다"를 빈 칸으로 숨기지 않기 위해서다. 고른 것이 있으면 쓰지 않는다.
- `ComboBox::Args::decorateRow`(개정 3, `Delegate<Result<void>(usize, Element&)>`): 펼침 목록 행을 만들어 내용을 넣은 뒤, 목록에 붙이기 전에 (선택지 번호, 행)으로 부른다. 행 툴팁처럼 행에 거는 것을 위한 자리다(내용은 ComboBox가 HitTestInvisible로 두어 행이 누름·hover를 받는다 — UE는 생성 위젯이 툴팁을 가져도 되는 차이를 여기서 메운다). 실패를 돌려주면 목록을 열지 못한다(그 오류 — 팝업은 열리지 않는다). 비면 부르지 않는다. 펼칠 때마다 행마다 한 번 부른다(거르기로 접힌 행도 꾸민다 — 행은 만들어진다). `DisconnectModel`은 `makeOption`처럼 이것도 푼다.
  - 꾸미기가 해도 되는 것: 행에 툴팁·접근성 문구처럼 덧붙이는 것. 행의 자식·누름 콜백·Visibility는 바꾸지 않는다. 콜백 안에서 콤보를 고치지 않는다(`Refresh`·`Select`·`UpdateOptions` — `TextComboBox::SetOptions` 포함): `Refresh`와 다른 번호 `Select`는 목록을 만드는 중이라 Busy지만 `UpdateOptions`는 막지 않아 만드는 중인 목록과 수가 어긋난다(`makeOption`·`labelFor`도 같다).
- 좁은 콤보(개정 4, 개정 7에서 바꿈): 콤보가 고른 글자보다 좁으면 끝을 말줄임표로 줄인다. 글자가 화살표 위로 넘치지 않고, 잘린 것이 드러난다. 전체 글은 툴팁으로 본다(`EnableEllipsis`). UE는 표시 없이 제 칸에서 자른다(`STextBlock`의 기본 자르기 `OnDemand` — `STextBlock.h` 79행). `TextComboBox`와 ToolElements `SearchableComboBox`, 글자를 직접 넣는 Inspector 에셋 콤보와 메시 LOD 콤보가 같다.
- 콤보 툴팁 시험(개정 3): 처음 고른 값의 머리 툴팁, 펼친 목록 각 행이 그 Text의 툴팁을 가진다(`HasToolTip`·`MakeToolTip` 글자), 빈 Text·기본 생성 Text 행은 툴팁이 없고 경고도 없다(목록은 열림), 머리 툴팁은 고름을 따라 바뀌고 고름 해제 때 떨어진다, `SetOptions`가 고른 글자를 다른 번호로 옮기면 새 번호의 Text, 같은 번호를 다시 고르면 툴팁 revision이 그대로, 호출자가 `TextComboBox`에 단 툴팁은 남는다, `toolTipFor` 없으면 행·머리 모두 툴팁 없음, `decorateRow`는 펼칠 때마다 행마다 한 번 올바른 번호로 불린다(거른 행 포함), `decorateRow` 실패는 목록 열기 실패(`IsOpen` 거짓)이고 다시 열 수 있다, 같은 목록으로 `SetOptions`해도 머리 툴팁 revision이 그대로, 실제 hover로 머리 위에서는 고른 값의 문구(호출자 툴팁이 아님)가 열리고 툴팁 없는 행에서는 열리지 않는다. 툴팁 할당 실패(행·머리)는 주입 수단이 없어 시험하지 않는다.
- `EditableComboBox`(UE SEditableComboBox 105–347행 구조): 평소에는 콤보(여백 (4, 2)) + 이름 바꾸기 버튼(Ellipsis 12, 보이기 선택), 이름 바꾸기 중에는 같은 자리에 `EditableTextBox` + 확인 버튼(Check 16)을 겹쳐 보인다. 오른쪽 끝에 더하기(Plus 12)·지우기(Cross 12). 버튼은 모두 NoBorder·안 여백 2·칸 여백 1, 툴팁 인자. 이름 바꾸기는 `onGetEditableText`가 있어야 시작한다(편집 시작 글자). 편집 중에는 더하기·지우기·이름 바꾸기가 꺼지고, 고른 항목이 없으면 지우기·이름 바꾸기가 꺼진다. 확정은 `OnSelectionRenamed(text, reason)` — Escape(취소)면 부르지 않는다(UE 333행). 끝나면 초점은 콤보로 간다(UE HandleAcceptButtonClicked). 확인 버튼을 누르면 초점이 버튼으로 옮겨 가는 중에 편집 상자가 확정되고 버튼이 접힌다. 초점 이동 중에는 초점을 다시 정할 수 없으므로(`Busy`) 다음 프레임 시작에 콤보로 옮긴다. 그 사이 다른 요소가 초점을 받았으면 그대로 둔다. 목록 최대 높이 450.
- `SuggestionTextBox`(UE 199–419행): `EditableTextBox` + 제안 팝업(목록 — 최대 높이 250, 여백 2, 넘치면 세로로 스크롤하고 고른 제안이 보이게 따라간다). 키는 `SetOnKeyPreview`로 편집기보다 먼저 받는다.
  - 글자가 바뀌면: 비었으면 콜백 없이 닫는다(371행). 아니면 `OnShowingSuggestions(text, out)`(동기)로 채우고 비면 닫는다. 제안에서 입력과 같은 자리는 모두 강조한다(ASCII 대소문자 무시 — UE `HighlightText`).
  - 팝업이 열려 있을 때: ↑·↓는 고른 제안을 옮기고 상자 글자를 그 제안으로 바꾼다. 끝 다음(−1)은 고름을 지우고 **원문을 되살린다**(Rocks 개선 — UE는 목록 고름만 지운다, 139행). Tab은 고른 제안이 있으면 그것으로 확정, 없으면 첫 제안을 고르기만 한다(253행). Enter는 `commitOnSuggestionSelected`이고 고른 제안이 있으면 그것으로 확정, 아니면 지금 글자로 보통 확정. Escape는 팝업을 닫고 원문으로(`revertOnEscape`면 처음 글자로 — EditableTextBox 규칙).
  - 팝업이 닫혀 있을 때 ↑·↓는 `OnShowingHistory(out)` 이력을 같은 목록으로 열고 ↑는 마지막·↓는 처음을 고른다(264행).
  - 확정 통지(Rocks 규칙 — UE는 팝업이 열린 동안의 확정에서 OnTextCommitted를 부르지 않는다, 396행): 확정마다 `OnTextCommitted(text, reason)`를 정확히 한 번 부르고 팝업을 닫는다. 마우스로 초점이 밖으로 가면 닫고 FocusLost로 확정한다(UE OnUserMovedFocus 408–418행).
  - 재진입: 고름이 상자 글자를 바꾸는 동안 들어오는 글자 바뀜 통지는 무시한다(UE IgnoreUIUpdate). 콜백 안에서 SetText·지우기가 와도 안전하다.
  - 목록 모양(2027-01-03): `listFont`(행 글꼴), `listHeight`(고정 높이), `listMinWidth`, `toolTipFor`(행 툴팁)를 준다. UE 콘솔 입력(`SOutputLog.cpp` 273–291, 355–373행)은 Mono 9, 높이 250, 최소 폭 300이고 행 툴팁이 도움말이다. 정하지 않으면 UE `SSuggestionTextBox`처럼 내용 높이(최대 250)다. 시험 `UiFramework_SuggestionTextBoxShowsAConsoleStyleList`.
  - 확정 뒤 초점 지우기·전체 선택은 EditableTextBox 인자를 넘긴다. 오류는 `ErrorReporter`.

### 31.8 갤러리·self-test

- Widgets 탭 행(16.4 — 화면에는 UE 클래스 이름을 쓰지 않는다, 16장 규칙): Segmented Control / Alt, Section Header, Hyperlink, Separator, Action Buttons(종류 여섯), Text Combo / Editable Combo, Suggestion Text Box, Error Text / Error Hint / Notice Box. 펼침 영역(Element)은 Layout 탭, 트리 펼침 화살표(선 켬)는 Lists 탭 행. 16.4 표 상태 열: Breadcrumb·ColorBlock·NumericEntryBox·InlineEditableText·SearchBox는 "있음(UW4w·UW4p·UW4n)".
- self-test 250–257(31.2 종료 코드 규칙): 250 SegmentedFailed(누름 하나 고름·Shift 여럿·마지막 끄기 거부·고른 칸 다시 누름 알림·←→), 251 HyperlinkFailed(누름 콜백·Hand 커서·밑줄 점선 → 올림 실선), 252 ErrorTextFailed(빈 글자 접힘·ErrorHint 자리 유지·오류 펼침 0.15초 주입 시계·글자), 253 ActionButtonFailed(Positive 아이콘·onClicked 없음 → 메뉴 열림·비활성 상태), 254 ExpandableFailed(머리 누름 펼침·애니메이션 끝 높이·Space 토글·프로그램 SetExpanded 통지), 255 ExpanderFailed(트리 화살표 누름 펼침·Shift 재귀 토글·선 그림 — Rocks Strata ST9a5에서 Outliner 견본과 함께 은퇴, EngineTests `EditorBasicsTests`가 맡는다), 256 SuggestionFailed(타자 → 목록·↓ 고름 → 상자 글자·끝 다음 원문·Tab 고르기만 → Tab 확정·닫힌 팝업 ↑ 이력·Escape 원문), 257 EditableComboFailed(이름 바꾸기 확정 콜백·Escape는 콜백 없음·편집 중 버튼 꺼짐·더하기).
- 단위 시험: 부품마다 UiFramework 시험(접힘·Hidden 자리·애니메이션(주입 시계)·키·콜백·스타일 값·접근성 역할·상태), 마지막 고름 거부·여럿 고름 알림 정확성, 들여쓰기·선 bit 계산·64단계 넘는 깊이, 제안 이동 순환·이력·마우스 초점 이탈 확정·확정 콜백 안에서 위젯 지움(재진입), 이름 바꾸기 Escape, 비활성 버튼, `RolloutBox` 루트(타이머 없음) 끝값, 키 가로채기 Handled면 편집기 무시, `ErrorReporter` 주입 시 내장 팝업 안 뜸, self-test 종료 코드 255 넘김 로그.

### 31.9 단계·검증

- 순서: UW4c0 기반 → c1 → c2 → c3 → c4 → c5 → c6(갤러리 행·self-test·16장 표 갱신). 단계마다 빌드·시험, 리뷰어 한 명은 UW4c 끝에.
- 사람 확인(끝에 모아서): 링크 밑줄 모양·Hand 커서, 펼침 애니메이션 느낌, 세그먼트 모양, 제안 팝업 위치·키 느낌, 새 아이콘 모양.
- 진행(2026-12-02): UW4c0(이 커밋 — `AccessibleRole` Link·RadioButton·RadioGroup·ComboBox·TreeItem, `AccessibleState`(펼침·체크)와 `Element::GetAccessibleState`·`AccessibleNode::state`, CheckBox·ComboBox 상태, easing은 Core `EaseInAlpha`·`EaseOutAlpha`(지수 3)를 쓴다, `RolloutBox`·`RolloutEasing`(타이머는 배치 때 진행 — 시험은 프레임마다 배치), CoreIcons `Warning`·`Error`·`Info`·`Icon12`·`Icon24`(아이콘 SVG는 이미 있어 키만 — 색은 tint), `SimpleLabelButtonStyle`·`PrimaryIconButtonStyle`·`ButtonTextStyle`·`PrimaryButtonTextStyle`, `EditableText::SetOnKeyPreview`(IME 조합 밖에서만), `ErrorReporter`·`EditableTextBox::SetErrorReporter`, UiDemo self-test 종료 코드 255 자르기 + "Self-test failed with code" 로그(번호 이름은 로그에 없다), 시험 `EditorBasicsTests.cpp` 3개·`EditableTextTests` 2개). 다음 UW4c1.
- 진행(2026-12-02): UW4c1(이 커밋 — Layout `Orientation`·`Separator`·`SectionHeader`·`SectionHeaderAlignment`, Controls `Hyperlink`(Button 파생 — 밑줄은 레이블 아래에 직접 그린다: 실선·1 px 점선, 눌림 없음), `InlineErrorText`·`ErrorHint`(ErrorReporter 구현, RolloutBox 0.15초 선형 — UE FCurveSequence 기본), `NoticeKind`·`NoticeBox`(아이콘은 StyleBrush::Svg 종류 색 tint), Private `Text/PlainLabel`(평문 셰이핑 공용), 시험 `EditorBasicsTests.cpp` 6개). 다음 UW4c2.
- 진행(2026-12-02): UW4c2(이 커밋 — UiCore `ActionButtonKind`·`ActionButtonStyle`·`DefaultActionButtonStyle`(종류 표 — 값 순서 static_assert), UiFramework `ActionButton`(MenuAnchor 파생 — onClicked가 있으면 누름, 없으면 콤보, 아래 화살표 선택, 아이콘 없으면 0×16 빈칸, Simple 아이콘 전용 SimpleButtonStyle), 시험 2개). 다음 UW4c3.
- 진행(2026-12-02): UW4c3(이 커밋 — UiCore `SegmentedControlStyle`·`DefaultSegmentedControlStyle`, UiFramework `SegmentOption`·`SegmentedControl`(UniformGrid + Private `SegmentButton`(초점 없음·하나 고름이면 RadioButton 역할)), 수정키는 `ActivatingUser`의 Shift·Ctrl, 키보드 ←→·Space(숨긴 칸 건너뜀), 시험 3개). 다음 UW4c4.
- 진행(2026-12-02): UW4c4(이 커밋 — `TableItem` 필드(hasChildren·expanded·lastChild·wires — 기본값이 있어 기존 `{key, depth}` 그대로)·`MaxTableWireDepth`, TreeView 재구성에서 계산, `ExpanderArrow`(TreeView는 약한 참조 대신 부모를 거슬러 찾는다 — 행 수명과 무관, 화살표 누름의 올림도 처리), `ExpandableArea` Element(자식 0 머리 버튼·1 펼침 상자, 테두리는 자기가 그림, `HeaderSlot`·`BodySlot`), `RolloutBox::SetOnFinished`(접힘 끝 → 본문 Collapsed), UiWidget `ExpandableAreaWidget`이 Element를 감쌈(위젯 SetExpanded는 notify = false — 이중 통지 없음), Outliner 견본 행이 `ExpanderArrow`(10·16 — `ExpanderPoint`로 self-test), 시험 3개). Content Browser 폴더 행의 손수 만든 화살표도 같은 방식으로 바꿀 후속(UW4c6에서). 다음 UW4c5.
- 진행(2026-12-02): UW4c5(이 커밋 — `TextComboBox`(final ComboBox를 감쌈, 선택지 복사·같은 글자 따라가기), `EditableComboBox`(UE 구조 — 콤보·이름 바꾸기 ↔ 편집 상자·확인, 더하기·지우기, 편집기는 Escape에 되돌리기만 하므로 키 가로채기로 취소를 받는다, 생성자에 Platform), `SuggestionTextBox`(편집 상자 + 숨은 문맥 anchor `Open`(초점 유지)·바깥 누름 안 가로챔, 행은 버튼 + 고른 행 Select 바탕, 앞부분 Highlight 장식, 생성자에 Platform), 시험 3개 — 시험의 기록 문자열은 시험대보다 먼저 만든다: 시험대가 풀릴 때 초점 잃은 편집기가 FocusLost로 확정한다). 다음 UW4c6.
- 진행(2026-12-02): UW4c6(이 커밋 — UiDemo `Gallery/EditorBasicsRows`(Widgets 탭 행: Segmented Control·Section Header·Separator·Hyperlink·Action Buttons·Text Combo / Editable Combo·Suggestion Text Box·Error Text / Error Hint / Notice Box·Expandable Area — 펼침 영역도 Widgets 탭에 둔다), `GalleryWindow::WidgetsSamples`, self-test `VerifyEditorBasics` 250–257(애니메이션은 1/60초 걸음 — Application이 프레임 간격을 자른다, 끝에 Widgets 스크롤을 되돌린다), Content Browser 폴더 행도 `ExpanderArrow`(옛 `ToggleFolderExpansion` 삭제), 세그먼트 누름이 키보드 자리를 옮긴다, 16장 표·self-test 행 갱신). UW4c 구현 끝 — 다음 리뷰어.

### 31.10 스타일 형식 등록(UW4e — 2026-12-04)

UW4c에서 미룬 결정(링크·펼침 영역·알림 상자 값이 부품 헤더 상수였다)을 다른 Element 스타일과 같은 틀로 옮긴다: UiCore에 형식과 기본값(`Default*Style()`), 앱 StyleSet에 키 등록, 부품은 `SetStyle`(명시 — 앱 스타일보다 앞선다)이 없으면 `ApplyStyles`에서 활성 앱 스타일의 키를 찾는다(없으면 내장 기본값 — ScrollBar와 같은 규칙, 20.11절).

- `LabelUnderline`(None·Solid·Dotted)은 UiCore `Styles/LabelUnderline.h`로 옮긴다(스타일 형식이 쓰므로 — 정의는 하나, UiFramework 쪽 헤더는 없앤다).
- `HyperlinkStyle`(UE `FHyperlinkStyle` — UnderlineStyle·TextStyle·Padding, 키 "Hyperlink" StarshipCoreStyle.cpp 527–538행): `button`(바탕 없음·여백 0·전경 상속), 밑줄 `normal` Dotted·`hovered` Solid·`pressed` None, `underlineThickness` 1, `dotLength` 1·`dotStep` 2. 글자 크기는 지금처럼 `Args::fontSize`다.
- `ExpandableAreaStyle`(UE `FExpandableAreaStyle` 키 "ExpandableArea" — RolloutAnimationSeconds, 그리고 `SExpandableArea` 고정값): `headerPadding` (4, 2), `bodyPadding` 1, `arrowGap` 3, `border` RB(Panel, 4)("ExpandableArea.Border"), `rolloutSeconds` 0.1. `Args::border`·`bodyBrush`는 그대로 스타일보다 앞선다.
- `NoticeBoxStyle`(Rocks 키 "NoticeBox" — UE `SWarningOrErrorBox` 고정값과 RoundedWarning·RoundedError 브러시): `padding` 16, `leadingInset` 0(아이콘 앞에 더 두는 여백 — UE 새 프로젝트 창의 (8,4,4,4)는 `padding` 4와 이 값 4다), `trailingInset` 0(글 뒤, 내용이 있으면 내용 뒤에 더 두는 여백), `iconSize` 24(UE `IconSize`), `iconGap` 16, `cornerRadius` 4, `outline` 1, 종류 색 `warning` Warning·`error` Error·`info` Primary.
- 부품 헤더의 옛 상수(`HyperlinkUnderlineThickness`·`Expandable*`·`NoticeBox*`)는 없앤다(하위 호환 없음 — 스타일 기본값이 대신한다).
- 시험: 앱 스타일 키를 바꾸면 부품이 그 값을 쓰고, 명시 `SetStyle`이 앞선다(세 부품).

