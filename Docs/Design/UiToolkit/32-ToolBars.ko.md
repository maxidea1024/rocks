## 32. 메뉴·툴바 빌더(UW4d1 — 9.1절)

- 상태: 개정 9(2026-12-29 — 숨긴 명령의 단축키, Rocks Strata ST10d2b self-test). 개정 8(2026-12-24 — 32.6절 `MenuAction::keybinding`, Terrain TN10a5). 개정 7(2026-12-27 — 상태에 따라 바뀌는 단추 아이콘 `CommandAction::icon`, Rocks Strata ST10e4b). 개정 6(2026-12-26 — 아이콘만 두는 콤보의 넘침 메뉴 이름 `AddIconComboButton`, 머티리얼 편집기 self-test). 개정 5(2026-12-24 — 상태에 따라 바뀌는 단추 글 `CommandAction::label`, MeshEditor MX6b). 개정 4(2026-12-23 — 상태를 말하는 툴팁 `CommandAction::describe`, AudioSystem AU10h3c). 개정 3(2026-12-17 — 32.6절 `MenuBuilder::AddCommand` labelOverride, Rocks Strata ME1b2a). 설계 개정 2(2026-12-02 — 개정 1 초안, 개정 2 교차 검증 반영: 넘침은 visibility가 아닌 "잘림" 상태와 MenuBar와 공용 부품, 선택 색 상수, UE 초점·키보드 사실, 명령 상태 묶음 기반(BindEnabled·BindState), 명령 API 공용화·수명, 블록 여백 사실, 아이콘 여백 필드, 넘침 버튼 사실, 넘침 메뉴 위젯 factory, 툴팁 첫 유효 chord, 접근성, 파일·상수·행 번호). 이 장이 UW4d1의 기준이다.
- 목표: 에디터 화면의 툴바를 명령 목록으로 짓는다(UE `FToolBarBuilder`·`SToolBarButtonBlock`·`FToolBarStyle`). 메뉴 쪽(`MenuBuilder`·`MenuBar`·`MenuAnchor` 하위 메뉴 스택·문맥 메뉴 `OpenAt`)은 UW7c·UW4w8이 채웠다 — 이 단계는 툴바와, 메뉴·툴바가 공유할 기반(명령 → 동작 변환, 넘침 줄, 속성 묶음)을 더한다.
- 위치: 툴바 클래스는 도구 부품이라 Developer `ToolElements` 모듈에 둔다(Rocks Strata ST2 — 이동이 끝난 뒤 만든다). 스타일 형식 `ToolBarStyle`·`ToolBarWrapButtonStyle`은 UiCore(StyleSet이 닫힌 구조), 공용 기반(넘침 줄·속성 묶음·명령 동작 변환)은 UiFramework(MenuBar도 쓴다).

### 32.1 대응표

| UE | Rocks | 출처 |
|---|---|---|
| `FToolBarStyle` "ToolBar"·"SlimToolBar" | UiCore `ToolBarStyle`·`ToolBarWrapButtonStyle` + `DefaultToolBarStyle()`·`SlimToolBarStyle()` | `SlateCore/Public/Styling/ToolBarStyle.h`, `StarshipCoreStyle.cpp` 2314–2362·2364–2460행 |
| `FToolBarBuilder`·`FSlimHorizontalToolBarBuilder` | `ToolBarBuilder` + `ToolBarKind`(Normal·Slim) | `MultiBoxBuilder.h` 539–823행 |
| `SToolBarButtonBlock` | `ToolBarButton`(명령·동작·토글) | `SToolBarButtonBlock.cpp` 97–648행 |
| `SToolBarComboButtonBlock` | `ToolBarComboButton`(MenuAnchor 위) | `SToolBarComboButtonBlock.cpp` |
| `SToolBarSeparatorBlock` | `ToolBarSeparator` | `SToolBarSeparatorBlock.cpp`, 두께 2 `ToolBarStyle.cpp` 51행 |
| `SWidgetBlock` | 위젯 칸(위젯 factory) | `SWidgetBlock.cpp` 25–106행 |
| `SClippingHorizontalBox` + wrap 버튼 | UiFramework `ClippingRow`(MenuBar와 공용) | `SClippingHorizontalBox.cpp` ~330–410행, `MenuBar.cpp` 586–641행 |

### 32.2 스타일(UiCore)

- `ToolBarStyle` 필드: 바탕 brush·바탕 여백, 버튼 스타일, 토글 체크 스타일, 콤보 버튼 스타일, 버튼 여백·콤보 여백·체크 여백(UE 필드 — MultiBox가 쓰지 않아 Rocks도 쓰지 않음, 차이 없음), 블록 여백·들여쓴 블록 여백(위젯 칸), 구분선 brush·두께(2)·여백, 글자 스타일·글자 여백, 아이콘 크기·아이콘 여백·글자 보일 때 아이콘 여백(`IconPaddingWithVisibleLabel`), 글자 보이기(`showLabels`), 넘침 버튼 스타일(`ToolBarWrapButtonStyle`: 펼침 아이콘·구분선 포함 여부·구분선 여백·넘침 버튼 여백·콤보 스타일·아래 화살표(기본 있음)·툴팁 "Click to expand toolbar").
- 위젯 칸 라벨(2026-12-08 사람 확인 — 라벨과 위젯이 붙어 있었다): 라벨은 `ToolBarStyle::widgetLabelPadding`(기본 (6, 0, 10, 0) — 왼쪽은 처음 2였으나 구분선에 붙어 2026-12-24에 늘림) 안에 두고 위젯은 그 뒤다. UE `SWidgetBlock`은 라벨 칸 Padding (2, 0, 6, 0)과 글자 오른쪽 IconRightPadding 4를 코드에 박아 두었다(SWidgetBlock.cpp 172·214–222행) — Rocks는 합친 값을 스타일 필드로 두어 테마가 바꾼다. 버튼 글자 여백 `labelPadding`(Normal 0)은 위젯 칸에 쓰지 않는다. Editor Parts 툴바 견본의 Search 칸은 실제 `SearchBox`(글자 입력·돋보기·X, 폭 160)다 — 모양만 흉내 낸 틀이라 입력이 안 되던 것을 고침.
- Normal("ToolBar"): 바탕 Panel·여백 (0, 4), 버튼 여백 (2, 0), 콤보 (4, 0), 구분선 Background·여백 (1, 0, 1, 0), 글자 Normal, 블록 여백 (2, 2, 4, 4)·들여쓴 블록 여백 (18, 2, 4, 4), 버튼 = 바탕 없음·올림 선택 색·눌림 눌림 선택 색 둥근 4·여백 (2, 2, 2, 2)/(2, 3, 2, 1)·전경 상속, 토글 = 같은 선택 색(체크 = 눌림 색), 아이콘 40, 아이콘 여백 0, 넘침: 구분선 없음, menu 16.
- Slim("SlimToolBar"): 바탕 Panel·여백 (4, 6), 버튼 여백 (4, 0), 콤보 (0, 0), 구분선 Recessed·여백 (4, −5), 글자 여백 (4, 0, 0, 0), 버튼 = SimpleButton + 전경 Foreground/ForegroundHover·여백 (8, 4, 8, 4)/(8, 5, 8, 3), 콤보 = SimpleComboButton + 아래 화살표 여백 (1, 0, 2, 0), 토글 = ToggleButtonCheckbox + 여백 (8, 4, 8, 4), 아이콘 20, 넘침: 구분선 없음, 여백은 버튼 여백, 콤보는 툴바 버튼 스타일(옆 버튼과 같은 모양 — RocksStrata 44.4.5절 7. UE는 구분선 + 단색 Dropdown 상자).
- 선택 색은 이름 있는 상수다(테마 칸 아님 — UE `SelectionColor` #18A0FB, `SelectionColor_Pressed` 선형 (0.701, 0.225, 0.003), StarshipCoreStyle.cpp 60–63행): `ToolBarSelectionColor`·`ToolBarSelectionPressedColor`(선례 `BreadcrumbSelectionRgba`).

### 32.3 공용 기반(UiFramework)

- 속성 묶음(20.6절 방식 — 속성 갱신 단계에서 푼다): `Element::BindEnabled(getter)`(지금 `BindVisibility`만 있다), `CheckBox::BindState(getter)`. 툴바는 활성·체크·보이기를 명령 목록 질의(`IsEnabled`·`IsChecked`·`IsVisible`)에 묶는다 — `CommandList`에는 변경 알림이 없어 UE 속성처럼 프레임마다 묻는다. 단축키로 토글하면 툴바 모양이 따라온다.
- 명령 → 동작 변환: `MenuBuilder.cpp` 101–112행의 변환을 공용 `MakeCommandAction`으로 빼서 두 빌더가 쓴다. `CommandList`에 `Definitions()`·`Bindings()` 접근자와 `IsCheckable(id)`(체크 묶음이 있는 명령)를 더한다 — 두 빌더 서명이 `AddCommand(id, check, icon)`로 같아진다. 툴팁 단축키는 첫 유효 chord(primary 없으면 secondary — UE MultiBox.cpp 102–138행)이고 `FormatKeyChord`를 쓴다. 바인딩은 실행 중에 바뀌므로(`BindingManager::Override`) 툴팁은 보일 때 만든다(`SetToolTipFactory`). MenuBuilder의 secondary 무시도 같이 고친다.
- 넘침 줄 `ClippingRow`(UE SClippingHorizontalBox): 원하는 크기는 모든 자식 합(넘침 버튼 제외), 배치는 앞에서부터 넣고 남은 폭에 들지 않는 자식은 **잘림** 상태로 배치·그리기·hit·초점 검색에서 뺀다(visibility는 건드리지 않는다 — Collapsed로 하면 원하는 폭이 0이 되어 다음 프레임에 연쇄로 접힌다, MenuBar.cpp 594–597행. 명령 보이기 묶음과도 충돌하지 않는다). 판정은 ceil 반올림(subpixel 허용). 잘린 자식이 있으면 넘침 버튼을 오른쪽 끝(배정 폭 − 버튼 폭 − 여백 오른쪽)에 둔다. 잘린 자식이 초점을 가졌거나 열려 있으면 정리한다(MenuBar ScheduleHiddenCleanup 규칙). `MenuBar`도 이 부품으로 옮긴다(동작 같음 — MenuBar 시험 유지). 활성 자식은 보이는 앞 항목 + (넘칠 때) 넘침 버튼이고, 잘린 항목과 접힌 넘침 버튼은 배치 때 따로 재고 보이기 묶음도 그때 푼다(넓혀지면 다시 넣기 위해). 정리(다음 프레임): 새로 잘린 항목이 있거나 잘린 항목이 사용자 0 초점을 들었거나 넘침 버튼이 사라지면 `SetOnClippedCleanup` 콜백(잘린 번호마다, 사라진 넘침은 IndexNone)을 부르고 잘린 항목의 초점을 넘침 버튼으로 옮긴다. MenuBar는 `IsOverflowing()`을 더한다(넘침 버튼 보이기 대신 — 시험도 이 질의로). UE 5.8의 우선순위 잘림(`FMenuEntryResizeParams` ClippingPriority·AllowClipping·VisibleInOverflow)은 넣지 않는다 — 기본값(같은 우선순위)에서는 앞에서부터 채우기와 같고, 툴바 블록이 우선순위를 요구할 때 더한다. 한계: 잘린 항목의 속성 묶음(보이기 등)은 속성 갱신 단계(활성 자식만 걷는다)가 아니라 배치 때 푼다 — 배치가 다시 돌지 않으면 잘린 항목 묶음 값이 늦다(넘침 메뉴는 블록 질의를 그때그때 불러 정확하다).

- 덧붙임(2027-01-02, RocksStrata 44.4.7절·42.11절): 위에서 뒤로 미룬 우선순위 잘림은 `ClippingRowRule`로 넣었다. `MenuBuilder`에는 셋을 더했다.
  - `AddCommandSubMenu(id, commands, fill, check, icon, labelOverride)`: 누르면 명령을 부르고 머물면 선택지를 여는 줄이다. 단축키를 대문자로 보인다.
  - `AddColumns(columns)`: 메뉴 여럿을 폭이 같은 열로 나란히 둔다(UE 회전 각도 메뉴). 왼쪽과 오른쪽 키가 열 사이를 오간다.
  - `AddWidget(label, widget, icon)`: 아이콘을 항목 아이콘과 같은 자리에 그린다.

### 32.4 빌더·블록(ToolElements)

- `ToolBarBuilder(Allocator&, SharedPtr<TextShaper>, SharedPtr<const CommandList>, ToolBarKind, Optional<ToolBarStyle>)`(글자·툴팁 셰이핑에 shaper)(오래 사는 툴바라 명령 목록을 공유 소유 — MenuBuilder의 raw 포인터와 다름): `AddCommand(id, MenuCheckKind check = None, VectorImageKey icon = {}, StringView labelOverride = {})`, `AddButton(label, icon, MenuAction, toolTip)`, `AddToggle(label, icon, isChecked getter, onChanged, toolTip, isVisible = {})`(`isVisible`은 UE `FUIAction::IsActionVisibleDelegate` — 거짓이면 접히고, 비면 늘 보인다), `AddComboButton(label, icon, MenuFill, toolTip)`, `AddIconComboButton(menuLabel, icon, MenuFill, toolTip)`(툴바에는 아이콘만, 넘침 메뉴에는 `menuLabel` — UE는 이름이 빈 하위 메뉴를 빈 줄로 보인다), `AddWidget(label, WidgetFactory, noIndent = false)`(factory는 툴바용·넘침 메뉴용으로 두 번 부른다 — 한 요소는 두 부모에 붙지 않는다; UE는 같은 인스턴스를 메뉴에 옮긴다), `AddSeparator()`, `BeginSection(name, separator = true)`(UE BeginSection — 묶음 앞 구분선, 연속 구분선 하나로; 맨 끝 구분선은 툴바에서 지우지 않는다 — MenuBuilder는 지움, 차이 기록), `SetLabelVisibility(Optional<bool>)`, `MakeToolBar()`. 첫 실패를 보존한다. 명령도 라벨도 없는 버튼은 원인 로그와 함께 빼고(UE는 조용히 빠뜨림 — 97–126행), 넘침 메뉴에서도 같은 규칙.
- 글자 보이기(UE 178–191·254–276행): 덮어쓰기 → 스타일 `showLabels`가 거짓이면 숨김 → 그 밖에는 보임, 빈 글자는 늘 숨김. 아이콘 여백(Normal만 — 330–348행): 글자가 보이면 `IconPaddingWithVisibleLabel`, 아니면 `IconPadding`, 글자가 비면 아래를 위와 같게(두 스타일 모두 값 0이라 지금은 효과 없음 — 시험은 값을 바꿔 본다).
- 첫 모양(2027-01-01): 스타일 이름은 활성 집합을 볼 수 있을 때 찾는다. 툴바가 앱 트리에 **처음 붙는 순간** 바로 찾아 받으므로 첫 프레임부터 제 모양이다. 처음 붙은 툴바는 열린 메뉴와 초점이 없어 블록을 그 자리에서 바꿔도 된다. 그 뒤에 스타일이 바뀌거나 다른 앱으로 옮겨지면 지금처럼 배치 중에 값만 적고 다음 프레임 시작에 다시 짓는다. 전에는 첫 모양도 한 프레임 미뤄서, 등록부가 바뀌어 셸이 툴바를 다시 지을 때마다 기본 모양이 한 프레임 보였다.
- 후속(2026-12-12, Strata L3 — RocksStrata 20.11절): 덮어쓰기는 빌더 전체(`SetLabelVisibility`) 하나뿐이라 항목마다 글자 보이기를 따로 정할 길이 없다. UE는 블록마다 덮어쓴다(`FToolBarButtonBlock::SetLabelVisibility` — SToolBarButtonBlock.h 101행, 블록 스타일 이름 `FMultiBlock::SetStyleNameOverride` — MultiBox.h 178행). 블록별 스타일은 `SetNextBlockStyle`(RocksStrata 44.4.1절)이 하고, 글자 보이기는 `SetNextBlockLabelVisibility(Optional<bool>)`가 한다(2026-12-23, RocksStrata 51.6절 모드 콤보). 다음에 더하는 블록 하나에만 가고 빌더 값보다 먼저다. 구분선은 받지 않고 다음 블록에 넘기며, 빠진 블록의 값은 버린다.
- 블록 자료는 `ToolBarBlock`(종류·라벨·툴팁·아이콘·명령 id·체크 종류·실행·활성·체크·보이기 delegate·토글 알림·콤보 채우기·위젯 factory)을 툴바가 공유 소유하고, 툴바 버튼과 넘침 메뉴 항목이 같은 블록을 부른다. 토글은 `ToolBarButton`이 맡는다(Button 파생 — 해제 이미지로 버튼 스타일을 만들고 체크면 체크 이미지로 그린다, 활성·보이기·체크는 블록 delegate 묶음). 넘침 버튼도 `ToolBarComboButton`이다(펼침 아이콘 16, 글자 없음, 접근 이름 "More", 콤보 스타일은 wrapButton.comboButton, 없으면 툴바 콤보에 툴바 버튼 스타일을 덮은 것 — UE SClippingHorizontalBox 486–493행).
- 버튼 내용: Normal은 세로(아이콘 40 · 그 아래 가운데 글자), Slim은 가로(아이콘 20 · 글자 여백 (4, 0, 0, 0)). 칸 여백: 버튼·토글은 `ButtonPadding`(UE 508행 — 블록 묶음(BeginBlockGroup) 안이면 좌우를 자른다: MultiBoxDefs.h 176–202, MultiBox.cpp 1365–1415행), 콤보는 `ComboButtonPadding` 네 변(378행), 위젯 칸은 블록 여백(SWidgetBlock 106행). 콤보 아래 화살표는 `DefaultSimpleComboButtonStyle`·ActionButton 방식을 재사용한다.
- 초점·키보드: Normal 버튼은 초점을 받고 Slim은 받지 않는다(UE 값 — 공개 FToolBarBuilder true, Slim 등 protected 생성자 false, MultiBoxBuilder.h 559–567·773–781행; 넘침 버튼은 늘 받는다). ←·→는 일반 방향 navigation(Rocks NavigationConfig — UE와 같음), ↑·↓는 이전·다음 블록(UE SMultiBoxWidget::OnKeyDown, MultiBox.cpp 1887–1900행). 잘린 블록은 건너뛴다.
- 접근성: `AccessibleRole`에 Toolbar·MenuItem을 더한다. 툴바는 Toolbar, 아이콘만 보이는 버튼도 이름은 라벨, 토글은 `checked`, 콤보·넘침 버튼은 `expanded`, 넘침 버튼 이름은 "More" (툴팁 "Click to expand toolbar").
- 넘침 메뉴(32.3 ClippingRow 넘침 버튼): 잘린 블록을 MenuBuilder 항목으로 — 명령 → 명령 항목, 토글 → 체크 항목, 콤보 → 하위 메뉴(UE AddWrapperSubMenu), 구분선 → 구분선, 위젯 → `MenuBuilder::AddWidget`(새 — 위젯 factory의 메뉴용 인스턴스).

- 스타일 출처(42.7절 UWS3c3b): 빌더·툴바에 스타일을 주지 않으면 활성 집합의 "ToolBar"·"SlimToolBar"(종류별)를 따르고, 항목이 바뀌면 버튼·콤보·구분선 블록과 넘침 버튼을 다시 짓는다(`ClippingRow::ReplaceItem` — 같은 자리). 위젯 칸은 factory를 다시 부르지 않고 칸 여백·라벨만 고친다.

### 32.5 갤러리·self-test

- Editor Parts 탭(16.7 — 이 단계는 툴바 세 행만, 문맥 메뉴·명령 표 행은 UW4d2·d3과 함께. 메뉴 막대 견본은 창 위 주 메뉴 막대가 맡는다 — 탭 안 메뉴 막대는 Application 문맥이 필요해 따로 두지 않는다. 탭 추가로 UiDemo 배치 판 LayoutVersion 3): "Toolbar"(Normal — Save·Undo·Redo 명령, Play 토글, Options 콤보, 검색 위젯 칸), "Slim Toolbar"(같은 명령), "Narrow Toolbar"(폭 `NarrowToolBarWidth` 160 — 넘침 버튼과 메뉴).
- self-test 258–262(16.8 표에 더한다 — 255 넘김은 로그): 258 ToolBarCommandFailed(명령 버튼 누름 실행·사용 불가 명령 비활성·툴팁 단축키), 259 ToolBarToggleFailed(체크 명령 토글 → 모양, 단축키 토글 → 툴바 모양 따라옴), 260 ToolBarComboFailed(콤보 → 메뉴 항목 실행), 261 ToolBarOverflowFailed(좁은 툴바 넘침 버튼 → 숨긴 블록 메뉴 항목 실행·폭 늘리면 넘침 버튼 사라짐·연쇄 접힘 없음), 262 ToolBarKeyboardFailed(Normal 초점 ←·→·↑·↓·Space, Slim은 초점 없음).
- 단위 시험: 스타일 값(UE), 선택 색 상수, 섹션 구분선(연속 하나·맨 끝 유지), 글자 보이기 셋·아이콘 여백(값 바꿔), 툴팁 첫 유효 chord·바인딩 바뀜, 명령 상태 묶음(활성·체크·보이기), ClippingRow(경계 ceil·잘림이 visibility 안 바꿈·초점 정리·되살림), MenuBar 기존 넘침 시험 유지, 넘침 메뉴 항목 종류·위젯 factory, 명령·라벨 없는 버튼 로그, 접근성 역할·상태, 첫 실패 보존.

### 32.6 파일·단계

- UiCore: `ToolBarStyle.h`·`ToolBarWrapButtonStyle.h`(+ CoreStyles 함수·상수), `AccessibleRole` Toolbar·MenuItem, CoreIcons `Menu`(Common/Menu.svg는 있다). UiFramework: `Element::BindEnabled`, `CheckBox::BindState`, `Menus/MakeCommandAction`, `CommandList` 접근자·`IsCheckable`, `Layout/ClippingRow`, `MenuBuilder::AddWidget`·secondary chord, MenuBar의 ClippingRow 이전. ToolElements: `ToolBarKind`·`ToolBarBuilder`·`ToolBar`·`ToolBarButton`·`ToolBarComboButton`·`ToolBarSeparator`(클래스당 파일). 상수: `ToolBarIconSize` 40·`SlimToolBarIconSize` 20·`ToolBarWrapIconSize` 16·`NarrowToolBarWidth` 160.
- `MenuBuilder::AddCommand`는 `AddCommand(id, commands, check, icon, labelOverride)` 하나다(정의·바인딩은 `commands.Definitions()`·`Bindings()` — UW4d1a에서 옛 서명을 지우고 UiDemo `MainMenu`를 옮김). `labelOverride`(기본 빈 Text)가 비지 않았으면 명령 글 대신 보이고 툴팁·단축키·켜짐은 명령 그대로다(`ToolBarBuilder::AddCommand`와 같다 — UE `FMenuBuilder::AddMenuEntry(command, NAME_None, LabelOverride)`, 개정 3 — Rocks Strata MaterialEditor 5.7절 ME1b2a).
- `MenuAction::description`(기본 빈 Text)은 이름 아래의 작고 흐린 한 줄이다. 고르기 전에 뜻을 알아야 하는 선택에 쓴다(Assistant의 모드 — EditorAgent 2.4절). 비면 항목은 한 줄이고, 낭독기에는 요약으로 읽힌다. 글꼴과 색은 `MenuStyle::description`, 위아래 여백은 `descriptionPadding`이다. `MenuAction::isDimmed`는 이름과 아이콘을 흐리게 하고 고를 수는 있다(설치되지 않은 프로그램처럼 고르면 까닭을 알려 주는 항목). 꺼진 항목과 다르다. `MenuStyle::checksAtEnd`를 켜면 체크를 항목의 오른쪽 끝에 그린다(기본은 아이콘 앞).
- 상태 표시줄의 도구 막대(`MakeStatusBarToolBarStyle`)는 글자가 막대의 세로 가운데에 온다. 단추의 위아래 여백은 `Space.XXSmall`(2)이고 라벨 여백은 왼쪽 5뿐이다(UE는 (5, 5, 0, 5), StarshipCoreStyle.cpp 1985행). 막대는 상태 표시줄의 높이를 다 쓴다. 전에는 라벨이 1–2 아래로 처졌다.
- `MenuAction::keybinding`(기본 빈 Text)은 단축키 칸에 보일 글이다(UE `FMenuEntryParams::InputBindingOverride`). "Dbl-Click"처럼 키가 아닌 조작을 알릴 때 쓴다. `AddEntry`의 shortcut보다 앞서고, 툴바에는 보이지 않는다(개정 5).
- 순서: UW4d1a 기반(속성 묶음·명령 변환·접근자·접근성 역할·아이콘 키·스타일) → d1b ClippingRow·MenuBar 이전 → d1c ToolBar·빌더·블록 → d1d 넘침 메뉴·MenuBuilder AddWidget → d1e 갤러리 Editor Parts 탭·self-test. ToolElements 이동(rocks-e8)이 끝난 뒤 d1c를 시작한다(d1a·d1b는 UiCore·UiFramework라 이동 대상 밖 — 이동 push 뒤에 시작). 단계마다 빌드·시험, 리뷰어 한 명은 UW4d1 끝에.
- 사람 확인(끝에 모아서): 툴바 모양(Normal·Slim), 선택 색, 넘침 메뉴, 키보드 이동.

### 32.7 UW4d1 리뷰 반영(2026-12-02)

리뷰어 한 명의 지적 15건을 반영했다.
1. 툴바도 ClippingRow 정리 콜백을 단다 — 잘린 콤보 블록의 열린 메뉴, 사라진 넘침 버튼의 넘침 메뉴를 다음 프레임에 닫는다.
2. ↑·↓는 초점이 버튼·콤보 블록 자신에 있을 때만 미리보기에서 받는다(위젯 칸 안 입력은 위젯이 받는다). 끝 블록에서는 받지 않아 일반 방향 이동이 툴바 밖으로 옮긴다(UE ToNextFocusedPath).
3. 체크된 토글은 비활성이어도 체크 이미지로 그리고 비활성 효과만 덧씌운다(UE SCheckBox).
4. 넘침 버튼 앞 구분선(wrapButton.includeSeparator·brush·두께·여백, 없으면 툴바 값)을 넣는다 — 넘침 칸은 [구분선][넘침 버튼] 묶음이고 초점 정리는 그 안 버튼으로 간다(`SetOverflowButton(slot, padding, focusTarget)`).
5. Normal 넘침 버튼 콤보 스타일은 툴바 버튼 스타일을 덮는다.
6. 툴바는 라벨이나 아이콘이 있으면 버튼을 둔다(아이콘만 가능). 넘침 메뉴에서는 라벨 없는 비명령 버튼을 Warning 로그와 함께 뺀다(UE CreateMenuEntry).
7. 시험 보강: 넘침 메뉴 항목 종류(명령·체크·하위 메뉴·위젯, factory 두 번), 글자 보이기 셋·아이콘 여백, 콤보 expanded·정리 콜백, 위젯 칸 방향키, 토글 체크 전경색, 툴팁 없는 버튼. self-test 259는 실제 Ctrl+G(툴바 범위 명령 목록), 262는 Space·→·←를 더했다.
8. 넘침 버튼 배치는 UE 식이다(자리 = 폭 + 왼·오른 여백, 오른쪽 끝, 음수 여백만 경계를 넓힘, 버튼이 없으면 자리를 남기지 않음). 차이: UE는 버튼이 배정 폭보다 넓으면 넘침 버튼을 두지 않는데 Rocks는 둔다(그 폭의 툴바는 쓸 수 없다 — 필요해지면 맞춘다).
9. 묶음 구분선은 첫 블록이 들어올 때 넣는다(빈 묶음은 남기지 않는다). 명시한 구분선은 맨 앞·이어진 것도 그대로 둔다(UE와 같다).
10. 토글 여백은 토글 스타일 값 그대로(0이어도 대체하지 않음, 눌림 이동 없음 — UE와 같다), 전경색은 체크 스타일 값(체크·해제 × 눌림·올림).
11. 위젯 칸 라벨은 툴바에서 위젯 왼쪽(글자 스타일·labelPadding), 넘침 메뉴에서는 라벨 없이 넣는다(UE SWidgetBlock).
12. 버튼 글자 여백은 labelPadding 네 변(Normal·Slim), 글자 색은 label.color다. 툴팁은 블록 툴팁만 쓰고(라벨로 대체하지 않음) 설명도 명령도 없으면 툴팁이 없다. 차이: 글자 글꼴은 크기만 쓴다(일반 라벨 — 두 UE 스타일 모두 Regular라 같다), 아이콘 없는 버튼에 UE 일반 아이콘(`MultiBox.GenericToolBarIcon` — EditToolbar)을 대신 그리지 않는다(Rocks 아이콘이 없다 — 아이콘 칸 없이 둔다).
13. `MenuRow`·`MenuBarButton`의 접근 역할은 MenuItem이고, 체크 항목은 checked 상태를 알린다.
14. 수명 계약: 툴바는 명령 목록을 공유 소유하지만 CommandList가 정의·바인딩을 빌리므로 그 둘은 툴바보다 오래 살아야 한다(빌더 주석·견본 페이지에 적음).
15. self-test 주석 자리를 바로잡고 VerifyEditorParts 설명을 달았다.

**개정 4 — 상태를 말하는 툴팁(2026-12-23, AudioSystem AU10h3c)**

- `CommandAction`에 선택 동작 `describe`(`Delegate<Text()>`)를 더한다. 툴팁을 열 때 불러, 글이 비지 않으면 명령 설명 대신 보인다. 꺼진 단추가 왜 꺼졌는지 말하는 자리다(예: 오류가 있는 사운드 그래프의 Play).
- `CommandList::Describe(id)`는 그 글이다. 명령이 없거나 `describe`가 없으면 빈 Text다.
- 툴바 단추, 넘침 메뉴 항목, `MenuBuilder::AddCommand`로 만든 메뉴 항목이 같은 글을 쓴다. 단축키 표시는 그대로 붙는다.
- UE는 툴바 단추의 `TAttribute<FText>` 툴팁으로 같은 일을 한다. Rocks는 명령 목록이 상태를 알므로 단추마다 따로 적지 않는다.
- 시험: `UiFramework_CommandListDescribesState`, `ToolElements_ToolBarToolTipFollowsDescribe`, `ToolElements_MenuToolTipFollowsDescribe`.

**개정 5 — 상태에 따라 바뀌는 단추 글(2026-12-24, MeshEditor 14.6절)**

- `CommandAction`에 선택 동작 `label`(`Delegate<Text()>`)을 더한다. 켜고 끄는 명령이 지금 할 일을 말하는 자리다(예: "Activate Cloth Paint"·"Deactivate Cloth Paint"). UE는 단추 글의 `TAttribute<FText>`로 같은 일을 한다.
- `CommandList::LabelOf(id)`는 그 글이고, 묶지 않았거나 빈 글이면 명령 이름이다.
- 툴바 단추는 속성 갱신마다 묻고 글이 바뀌었을 때만 다시 셰이핑한다(UiFramework `LabelAttribute`. 굵은 글처럼 다른 글꼴이면 `FontStyle`을 받는 `Bind`를 쓴다 — Terrain TN12b3). 접근 이름도 같은 글이다. 메뉴와 넘침 메뉴는 열 때의 글이다.
- 항목이 글을 따로 정했거나(`labelOverride`) 아이콘만 있는 단추는 바뀌지 않는다.
- 시험: `ToolElements_ToolBarLabelFollowsState`, `UiFramework_CommandListLabelOf`.

**개정 7 — 상태에 따라 바뀌는 단추 아이콘(2026-12-27, RocksStrata 53.5c절)**

- `CommandAction`에 선택 동작 `icon`(`Delegate<VectorImageKey()>`)을 더한다. 마지막 방식으로 다시 시작하는 Play처럼 아이콘이 지금 상태를 보이는 자리다. UE는 툴바 항목의 `TAttribute<FSlateIcon>`으로 같은 일을 한다.
- `CommandList::IconOf(id)`는 그 아이콘이고, 묶지 않았으면 빈 키다. 빈 키면 항목이 정한 아이콘을 보인다.
- 툴바 단추는 속성 갱신마다 묻고 아이콘이 바뀌었을 때만 그림을 바꾼다(ToolElements `IconAttribute`). 넘침 메뉴는 열 때의 아이콘이다. 아이콘 없이 만든 단추에는 생기지 않는다.
- 시험: `ToolElements_ToolBarIconFollowsState`.

**개정 9 — 숨긴 명령의 실행(2026-12-29, RocksStrata 54.6절 4)**

- `CommandAction::isVisible`은 메뉴와 툴바에 자리를 둘지만 정한다. `CommandList::Execute`와 단축키는 `canExecute`만 본다. UE `FUICommandList::TryExecuteAction`이 보임을 보지 않는 것과 같다.
- 까닭: 게임이 도는 동안 Play·Simulate 단추는 숨지만 Alt+P와 Alt+S는 조종을 잡고 놓아야 한다. 전에는 숨긴 명령을 실행하지 않아 두 단축키가 듣지 않았다.
- 숨었을 때 실행하면 안 되는 명령은 `canExecute`에 그 조건을 둔다.
- 시험: `UiFramework_HiddenCommandStillRuns`.
