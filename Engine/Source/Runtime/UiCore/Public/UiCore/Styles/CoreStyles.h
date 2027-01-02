#pragma once

#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/CheckBoxStyle.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <UiCore/Styles/ChartStyle.h>
#include <UiCore/Styles/CodeEditorStyle.h>
#include <UiCore/Styles/ColorPickerStyle.h>
#include <UiCore/Styles/SpinBoxStyle.h>
#include <UiCore/Styles/DockTabStyle.h>
#include <UiCore/Styles/DropTargetStyle.h>
#include <UiCore/Styles/EditableTextBoxStyle.h>
#include <UiCore/Styles/ExpandableAreaStyle.h>
#include <UiCore/Styles/HeaderRowStyle.h>
#include <UiCore/Styles/HyperlinkStyle.h>
#include <UiCore/Styles/MenuBarStyle.h>
#include <UiCore/Styles/MenuStyle.h>
#include <UiCore/Styles/NoticeBoxStyle.h>
#include <UiCore/Styles/OutputLogStyle.h>
#include <UiCore/Styles/ProgressBarStyle.h>
#include <UiCore/Styles/ScrollBarStyle.h>
#include <UiCore/Styles/SearchBoxStyle.h>
#include <UiCore/Styles/SliderStyle.h>
#include <UiCore/Styles/SplitterStyle.h>
#include <UiCore/Styles/TableRowStyle.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiCore/Styles/MarkdownStyle.h>
#include <UiCore/Styles/ToolTipStyle.h>
#include <UiCore/Styles/WindowStyle.h>
#include <UiCore/Styles/BoxShadow.h>

namespace rocks::ui {

// 그림자 높이 단계다(Docs/Design/UiToolkit 45.3절 7항 — 지정 검정에 알파만 다르다). 에디터 부품의
// 기본 겉모습은 평평하게 둔다(UE 5.8 에디터와 같다). 쓰는 곳은 게임 UI 스타일과 갤러리 견본이다.
inline constexpr BoxShadow ShadowElevationLow{
    .offset = {0, 1},
    .blur = 3,
    .color = {ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 0.30f}}};
inline constexpr BoxShadow ShadowElevationMedium{
    .offset = {0, 4},
    .blur = 12,
    .color = {ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 0.35f}}};
inline constexpr BoxShadow ShadowElevationHigh{
    .offset = {0, 8},
    .blur = 24,
    .color = {ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 0.40f}}};

// 부품이 활성 앱 스타일에서 찾는 등록 이름이다(UE 키 — 등록은 AddCoreStyles).
inline constexpr StringView ToolTipStyleName = "ToolTip";
inline constexpr StringView ComboButtonStyleName = "ComboButton";
inline constexpr StringView SimpleButtonStyleName = "SimpleButton";
// 글자가 있는 단순 버튼(SimpleLabelButtonStyle)이다.
inline constexpr StringView SimpleLabelButtonStyleName = "SimpleLabelButton";
inline constexpr StringView ButtonStyleName = "Button";
inline constexpr StringView PrimaryButtonStyleName = "PrimaryButton";
inline constexpr StringView MenuStyleName = "Menu";
inline constexpr StringView CheckBoxStyleName = "Checkbox";
inline constexpr StringView ToggleButtonCheckBoxStyleName = "ToggleButtonCheckbox";
inline constexpr StringView ToggleButtonCheckBoxAltStyleName = "ToggleButtonCheckboxAlt";
inline constexpr StringView RadioButtonStyleName = "RadioButton";
inline constexpr StringView BasicFilterButtonStyleName = "FilterBar.BasicFilterButton";
inline constexpr StringView TransparentCheckBoxStyleName = "TransparentCheckBox";
inline constexpr StringView SimpleComboButtonStyleName = "SimpleComboButton";
inline constexpr StringView ComboBoxStyleName = "ComboBox";
inline constexpr StringView SimpleComboBoxStyleName = "SimpleComboBox";
inline constexpr StringView DockTabStyleName = "Docking.Tab";
inline constexpr StringView MajorDockTabStyleName = "Docking.MajorTab";
inline constexpr StringView WindowStyleName = "Window";
inline constexpr StringView SearchBoxStyleName = "SearchBox";
inline constexpr StringView SegmentedControlStyleName = "SegmentedControl";
// 단추와 좁은 메뉴 단추를 붙인 칸이다(메뉴가 없으면 Solo 하나, 있으면 Left와 Right).
inline constexpr StringView SegmentedComboSoloStyleName = "SegmentedCombo.ButtonOnly";
inline constexpr StringView SegmentedComboLeftStyleName = "SegmentedCombo.Left";
inline constexpr StringView SegmentedComboRightStyleName = "SegmentedCombo.Right";

// UE 5.8 에디터 핵심 스타일(14장)의 상수와 기본 스타일이다. 위젯은 스타일을 따로 받지 않으면 이
// 값을 쓴다. 여백·반경 상수는 기본 단계(DefaultStyleMetrics — 42장)에서의 값(UE 값)이다. 등록된
// 스타일은 단계로 만들어지므로(AddCoreStyles(styles, metrics)) 다른 밀도에서는 단계와 같은 칸이
// 바뀐다 — 어느 칸이 단계인지는 CoreStyles.cpp의 Make*Style이 정한다.

// UE 5.8 에디터 핵심 스타일 상수다(14장 3절). 대응: FocusOutlineRadius = UE InputFocusRadius,
// ControlOutlineThickness = InputFocusThickness(CoreStyle.cpp 61–62행).
// ButtonPadding·IconButtonPadding·ButtonCornerRadius는 Rocks 값이다(Docs/Design/UiToolkit 42.8절).
// 기본 버튼과 주 동작 버튼은 외곽선이 없고 높이가 24다(글 14 + 5×2, 아이콘 16 + 4×2).
// SimpleButtonPadding·PressedSimpleButtonPadding = SimpleButtonIconOnly 여백(StarshipCoreStyle.cpp
// 1493–1495행).
inline constexpr float FocusOutlineRadius = 4.0f;
inline constexpr float ControlOutlineThickness = 1.0f;
// 기본 버튼 반경은 컨트롤 반경 단계의 1.5배다.
inline constexpr float ButtonCornerScale = 1.5f;
inline constexpr float ButtonCornerRadius = 6.0f;
inline constexpr float CheckBoxCornerRadius = 3.0f;
// UE SDockTabDefs::TabVerticalPaddingScaleOverride(SDockTab.cpp 30행)다.
inline constexpr float DockTabVerticalPaddingScale = 0.85f;
// UE "DockTab_Foreground" 이미지의 9분할 여백 4/20에 맞춘 탭 위쪽 반경이다(이미지는 UE 클론에 없어
// 모양은 미확인).
inline constexpr float DockTabCornerRadius = 4.0f;
// Panel 탭의 최대 크기다(UE FDockingConstants::MaxMinorTabSize — SDockingTabWell.cpp 9행).
inline constexpr Vec2 PanelTabMaxSize{160.0f, 25.0f};
// 메이저 탭의 최대 크기다(UE FDockingConstants::MaxMajorTabSize).
inline constexpr Vec2 MajorTabMaxSize{210.0f, 50.0f};
inline constexpr float CheckBoxOutlineThickness = 1.0f;
inline constexpr Vec4 ButtonPadding{12.0f, 5.0f, 12.0f, 5.0f};
inline constexpr Vec4 PressedButtonPadding{12.0f, 6.0f, 12.0f, 4.0f};
inline constexpr Vec4 SimpleButtonPadding{2.0f, 1.0f, 2.0f, 1.0f};
inline constexpr Vec4 PressedSimpleButtonPadding{2.0f, 2.0f, 2.0f, 0.0f};
// 글자가 있는 단순 버튼 여백과 아이콘이 있는 기본·주 동작 버튼 여백이다. 단순 버튼은 UE
// SimpleButtonLabelAndIcon(4)보다 넓은 8이다 — 올림 배경이 글자에 붙지 않게
// 한다(Docs/Design/RocksStrata 44.4.5절).
inline constexpr Vec4 SimpleLabelButtonPadding{8.0f, 1.0f, 8.0f, 1.0f};
inline constexpr Vec4 PressedSimpleLabelButtonPadding{8.0f, 2.0f, 8.0f, 0.0f};
inline constexpr Vec4 IconButtonPadding{12.0f, 4.0f, 12.0f, 4.0f};
inline constexpr Vec4 PressedIconButtonPadding{12.0f, 5.0f, 12.0f, 3.0f};
// 눌림 여백은 보통 여백에서 내용을 이만큼 내린 값이다(위 +1·아래 -1 — UE PressedButtonMargins·
// PressedComboButtonMargin 등, CoreStyle.cpp 54–59행).
inline constexpr float ButtonPressOffset = 1.0f;

// 글꼴 크기(96 DPI 포인트)다(14장 2절 — StarshipCoreStyle.cpp 34–40행).
inline constexpr float NormalFontSize = 10.0f;
inline constexpr float SmallFontSize = 8.0f;
inline constexpr float LargeFontSize = 14.0f;

// 기본 버튼 스타일이다(UE 핵심 스타일 "Button" — StarshipCoreStyle.cpp 1460–1470행, 1506행).
ROCKS_UICORE_API const ButtonStyle& DefaultButtonStyle() noexcept;

// 주 동작 버튼 스타일이다(UE "PrimaryButton" — 1445–1455행).
ROCKS_UICORE_API const ButtonStyle& PrimaryButtonStyle() noexcept;

// 아이콘·단순 버튼 스타일이다(UE "SimpleButton" = SimpleButtonIconOnly — 1493–1495행, 1508행).
ROCKS_UICORE_API const ButtonStyle& SimpleButtonStyle() noexcept;

// 글자가 있는 단순 버튼 스타일이다(UE "SimpleButtonLabelAndIcon" 모양, 가로 여백은 8). 활성 스타일
// 집합의 이름은 SimpleLabelButtonStyleName이다.
ROCKS_UICORE_API const ButtonStyle& SimpleLabelButtonStyle() noexcept;

// 아이콘이 있는 주 동작 버튼 스타일이다(UE PrimaryButton + PrimaryButtonLabelAndIcon 여백 —
// ToolWidgetsStyle.cpp 140–141행).
ROCKS_UICORE_API const ButtonStyle& PrimaryIconButtonStyle() noexcept;

// 기본 체크 상자 스타일이다(UE "Checkbox" — StarshipCoreStyle.cpp 1661–1691행: 상자 RB(Input, 3,
// Secondary, 1) 18×18, 올림·눌림 외곽선 Hover, 표시 Primary·PrimaryHover·PrimaryPress, 전경
// ForegroundHover).
ROCKS_UICORE_API const CheckBoxStyle& DefaultCheckBoxStyle() noexcept;

// 토글 버튼 여백(UE ToggleButtonMargins (16, 2) — CoreStyle.cpp 57행), 라디오 여백(UE "RadioButton"
// 4)과 라디오 상자 크기(UE radio SVG 16 — 바탕 없음)다.
inline constexpr Vec4 ToggleButtonMargins{16.0f, 2.0f, 16.0f, 2.0f};
inline constexpr Vec4 RadioButtonPadding{4.0f, 4.0f, 4.0f, 4.0f};
inline constexpr Vec2 RadioButtonBoxSize{16.0f, 16.0f};
// 토글 버튼 바탕 반경이다(UE FSlateRoundedBoxBrush(…, 4.0f) — StarshipCoreStyle.cpp 1712–1745행).
inline constexpr float ToggleButtonCornerRadius = 4.0f;

// 토글 버튼 체크 상자다(UE "ToggleButtonCheckbox" — 1709–1726행: 체크 RB(Primary, 4)·올림
// PrimaryHover·눌림 Dropdown, 해제 없음·올림·눌림 RB(Dropdown, 4), 전경 Foreground·나머지
// ForegroundHover, 여백 (16, 2)).
ROCKS_UICORE_API const CheckBoxStyle& DefaultToggleButtonCheckBoxStyle() noexcept;
// 다른 토글 버튼이다(UE "ToggleButtonCheckboxAlt" — 1729–1745행: 체크 RB(Input, 4)·올림 RB(Hover,
// 4)·눌림 RB(Input, 4), 해제 없음·올림 RB(Hover, 4)·눌림 RB(Input, 4), 체크 전경 White).
ROCKS_UICORE_API const CheckBoxStyle& DefaultToggleButtonCheckBoxAltStyle() noexcept;
// 디테일 격자의 구획 단추다(UE "FilterBar.BasicFilterButton" — StarshipCoreStyle.cpp 957–965행:
// 해제 RB(Header, 4, Input 1)·올림·눌림 RB(Hover, …), 체크 RB(Primary, …)·올림·눌림
// RB(PrimaryHover, …), 여백 (16, 4), 전경은 ToggleButtonCheckbox와 같다).
ROCKS_UICORE_API const CheckBoxStyle& DefaultBasicFilterButtonStyle() noexcept;
// 투명 토글이다(UE "TransparentCheckBox" — 1688–1706행: 이미지 없음, 전경 Foreground·나머지
// ForegroundHover).
ROCKS_UICORE_API const CheckBoxStyle& DefaultTransparentCheckBoxStyle() noexcept;
// 라디오 버튼이다(UE "RadioButton" — 1818–1840행: 체크 상자 형식, 바탕 없음, 해제 RadioOff
// Dropdown·올림 Hover·눌림 Dropdown, 체크 RadioOn Primary·올림 PrimaryHover·눌림 Primary, 미정
// RadioOff White25·올림·눌림 ForegroundHover, 전경 White, 여백 4).
ROCKS_UICORE_API const CheckBoxStyle& DefaultRadioButtonStyle() noexcept;

// 패널 탭 스타일이다(UE "Docking.Tab" — StarshipCoreStyle.cpp 1876–1899행: 선택 탭 Panel, 올림
// Panel 80%, 내용 Panel, 탭 줄 Background, 여백 (4, 3, 10, 4), 간격 2, 전경 Foreground·올림
// ForegroundHover).
ROCKS_UICORE_API const DockTabStyle& DefaultDockTabStyle() noexcept;
// 메이저 탭 스타일이다(UE "Docking.MajorTab" — StarshipCoreStyle.cpp 1902–1923행: 선택 탭 Panel,
// 올림 Panel 80%, 내용·탭 줄 Background, 여백 (4, 4, 10, 4), 전경 Foreground·올림·선택 White). 창
// 맨 위의 문서 탭 줄(DockTabLook::Major)이 쓴다.
ROCKS_UICORE_API const DockTabStyle& DefaultMajorDockTabStyle() noexcept;

// 보이지 않는 버튼 스타일이다(UE "NoBorder" — 232–240행, 252행: brush 없음, 전경 ForegroundHover,
// 여백 0). 펼침 영역 머리처럼 내용만 보이는 클릭 영역에 쓴다.
ROCKS_UICORE_API const ButtonStyle& NoBorderButtonStyle() noexcept;

// 기본 슬라이더 스타일이다(UE "Slider" — StarshipCoreStyle.cpp 589–609행: 막대 RB(Input, 2, Input,
// 1) 두께 4, 비활성 막대 외곽선 Recessed, 손잡이 8x8 원 Foreground·올림 ForegroundHover).
ROCKS_UICORE_API const SliderStyle& DefaultSliderStyle() noexcept;

// 기본 진행 막대 스타일이다(UE "ProgressBar" — 561–569행: 바탕 Color(Foldout), 채움·marquee
// PrimaryHover).
ROCKS_UICORE_API const ProgressBarStyle& DefaultProgressBarStyle() noexcept;
// 양 끝이 둥근 진행 막대다. EditorStyle의 "ProgressBar"라서 편집기 창의 막대가 모두 이 모양이다.
ROCKS_UICORE_API const ProgressBarStyle& RoundedProgressBarStyle() noexcept;

// 기본 스크롤 막대 스타일이다(UE "Scrollbar" — 186–195행: 손잡이 RB(Hover, 4), 올림·끌기 RB(Hover2,
// 4), 트랙 없음, 두께 8).
ROCKS_UICORE_API const ScrollBarStyle& DefaultScrollBarStyle() noexcept;
// 링크·펼침 영역·알림 상자 기본값이다(31.10절 — 앱 스타일
// "Hyperlink"·"ExpandableArea"·"NoticeBox").
ROCKS_UICORE_API const HyperlinkStyle& DefaultHyperlinkStyle() noexcept;
ROCKS_UICORE_API const ExpandableAreaStyle& DefaultExpandableAreaStyle() noexcept;
ROCKS_UICORE_API const NoticeBoxStyle& DefaultNoticeBoxStyle() noexcept;
// 드롭 대상 표시 기본값이다(36.10절 — 앱 스타일 "DropTarget").
ROCKS_UICORE_API const DropTargetStyle& DefaultDropTargetStyle() noexcept;
// Output Log 기본값이다(37.3절 — 앱 스타일 "OutputLog").
ROCKS_UICORE_API const OutputLogStyle& DefaultOutputLogStyle() noexcept;
// 분할 막대 손잡이다(UE "Splitter" — 보통 Background·올림 Secondary, 두께 5 — 26.4절).
ROCKS_UICORE_API const SplitterStyle& DefaultSplitterStyle() noexcept;
// 열 머리다(UE "TableView.Header" 2284–2293행 — 바탕 Recessed, 열 Header·올림 Dropdown, 경계 1
// Recessed, 아래 구분선 2 Recessed, 정렬 화살표 12 — 26.5절).
ROCKS_UICORE_API const HeaderRowStyle& DefaultHeaderRowStyle() noexcept;
// 열 경계 판정 두께다(경계 1보다 넓게 — 끌기 쉬움, UE 분할 막대 기본 판정 5).
inline constexpr float HeaderColumnHitSize = 5.0f;
inline constexpr float HeaderColumnBoundarySize = 1.0f;
// 패널 사이 분할 막대다(UE "SplitterPanel" — 보통 Panel·올림 (96, 96, 96)).
inline constexpr uint8 SplitterPanelHighlightByte = 96;
ROCKS_UICORE_API const SplitterStyle& DefaultSplitterPanelStyle() noexcept;

// 콤보 버튼 여백이다(UE ComboButtonMargin (8, 1, 8, 1)·PressedComboButtonMargin (8, 2, 8, 0) —
// CoreStyle.cpp 58–59행)와 펼침 목록 행 여백(UE "ComboBox" (8, 3)·"SimpleComboBox" (8, 2) —
// StarshipCoreStyle.cpp 1590·1617행)이다.
inline constexpr Vec4 ComboButtonMargin{8.0f, 1.0f, 8.0f, 1.0f};
inline constexpr Vec4 PressedComboButtonMargin{8.0f, 2.0f, 8.0f, 0.0f};
inline constexpr Vec4 ComboMenuRowPadding{8.0f, 3.0f, 8.0f, 3.0f};
inline constexpr Vec4 SimpleComboMenuRowPadding{8.0f, 2.0f, 8.0f, 2.0f};
// 콤보 입력 반경·외곽선 두께다(UE InputFocusRadius 4·InputFocusThickness 1).
inline constexpr float ComboCornerRadius = 4.0f;
inline constexpr float ComboOutlineThickness = 1.0f;

// 기본 콤보 버튼 스타일이다(UE "ComboButton" — StarshipCoreStyle.cpp 1557–1584행: 버튼 RB(Input,
// 4, InputOutline, 1)·올림·눌림 RB(Input, 4, Hover, 1)·비활성 RB(Dropdown, 4, DropdownOutline, 1),
// 전경 Foreground·나머지 ForegroundHover, 내용 여백 0, 화살표 wide-chevron-down 16, 목록 바탕
// RB(Dropdown, 0, DropdownOutline, 1)·여백 0).
ROCKS_UICORE_API const ComboButtonStyle& DefaultComboButtonStyle() noexcept;
// 테두리 없는 콤보 버튼이다(UE "SimpleComboButton" — 버튼은 단순 버튼 스타일).
ROCKS_UICORE_API const ComboButtonStyle& DefaultSimpleComboButtonStyle() noexcept;
// 기본 콤보 상자 스타일이다(UE "ComboBox" — 내용 여백 0, 행 여백 (8, 3)).
ROCKS_UICORE_API const ComboBoxStyle& DefaultComboBoxStyle() noexcept;
// 테두리 없는 콤보 상자다(UE "SimpleComboBox" — 행 여백 (8, 2)).
ROCKS_UICORE_API const ComboBoxStyle& DefaultSimpleComboBoxStyle() noexcept;

// 단추에 좁은 메뉴 단추를 붙인 칸의 모양이다(UE "SegmentedCombo.*" — StarshipCoreStyle.cpp
// 1777–1815행). 누르면 바로 하는 일과, 같은 종류에서 고르는 메뉴를 한 칸에 둘 때 쓴다. 메뉴가 없는
// 칸은 네 모서리가 둥근 Solo, 있는 칸은 왼쪽만 둥근 Left와 오른쪽만 둥근 Right를 붙이고 사이에 1
// 두께의 구분선을 둔다. 토글의 여백은 0이라 내용이 자기 여백을 정한다.
//
// 사용 예:
//   (void)toggle->SetThemeCheckBoxStyle(SegmentedComboLeftStyleName,
//                                       DefaultSegmentedComboLeftStyle);
//   (void)menu->SetThemeComboStyle(SegmentedComboRightStyleName,
//                                  DefaultSegmentedComboRightStyle);
ROCKS_UICORE_API const CheckBoxStyle& DefaultSegmentedComboSoloStyle() noexcept;
ROCKS_UICORE_API const CheckBoxStyle& DefaultSegmentedComboLeftStyle() noexcept;
ROCKS_UICORE_API const ComboBoxStyle& DefaultSegmentedComboRightStyle() noexcept;
// Right의 화살표 양옆 여백이다(UE SAssetFamilyShortcutBar ContentPadding (7, 0)).
inline constexpr float SegmentedComboArrowInset = 7.0f;
// 콤보 펼침 목록 행 스타일이다(UE "ComboBox.Row" — 1620–1640행: 바탕 없음·올림 Color(Primary),
// 선택 행 바탕 없음·올림 Primary, 초점 선택 RB(Transparent, 4, Select, 1), 글자 White).
ROCKS_UICORE_API const TableRowStyle& DefaultComboBoxRowStyle() noexcept;
// 목록 행 스타일이다(UE "TableView.Row" — StarshipCoreStyle.cpp 2174–2196행: 바탕 Recessed, 올림
// SelectHover, 선택 Select, 초점 없는 선택 SelectInactive, 글자 Foreground, 선택 글자
// ForegroundHover).
ROCKS_UICORE_API const TableRowStyle& DefaultTableRowStyle() noexcept;
// 줄무늬가 있는 목록 행 스타일이다(UE "TableView.AlternatingRow" — "TableView.Row"에서 홀수 행
// 바탕만 Background다. Outliner·컴포넌트 트리·Content Browser 목록이 쓴다).
//
// 사용 예:
//   view.SetRowStyle(DefaultAlternatingTableRowStyle());
ROCKS_UICORE_API const TableRowStyle& DefaultAlternatingTableRowStyle() noexcept;
// 바탕 없는 목록 행 스타일이다(UE "SimpleTableView.Row" — 메뉴나 팝업처럼 바탕을 이미 칠한 곳에
// 놓는 목록. 선택 글자는 ForegroundInverted).
ROCKS_UICORE_API const TableRowStyle& DefaultSimpleTableRowStyle() noexcept;

// 숫자 입력 글자 칸 여백과 채움 막대 안쪽 여백이다(UE "SpinBox" TextPadding (7, 2.5)·InsetPadding
// 1).
inline constexpr Vec4 SpinBoxTextPadding{7.0f, 2.5f, 7.0f, 2.5f};
inline constexpr Vec4 SpinBoxInsetPadding{1.0f, 1.0f, 1.0f, 1.0f};
// 기본 숫자 입력 스타일이다(UE "SpinBox" — StarshipCoreStyle 614–625행: 바탕 RB(Input, 4,
// InputOutline, 1)·올림 RB(Input, 4, Hover, 1)·활성 RB(Input, 4, Primary, 1), 채움 활성 RB(Primary,
// 4)· 올림 RB(Hover, 4)·보통 RB(Dropdown, 4), 화살표 없음, 전경 ForegroundHover, 글자 여백
// (7, 2.5), 안쪽 여백 1). "NumericEntrySpinBox"도 같은 값이다.
ROCKS_UICORE_API const SpinBoxStyle& DefaultSpinBoxStyle() noexcept;
// 어두운 숫자 입력 칸이다(UE "NumericEntrySpinBox_Dark" — 632–640행: 활성 바탕 없음(올림을 쓴다),
// 채움 활성 RB(Hover, 4)·보통 RB(Secondary, 4), 글자 여백 0).
ROCKS_UICORE_API const SpinBoxStyle& DefaultDarkNumericEntrySpinBoxStyle() noexcept;

// 색 선택 반경·외곽선·선택자 크기다(UE ColorPicker.* — InputFocusRadius 4, 1 px, Circle 8×8,
// RecessedBackground 8).
inline constexpr float ColorPickerCornerRadius = 4.0f;
inline constexpr float ColorPickerRecessedRadius = 8.0f;
inline constexpr float ColorPickerOutlineThickness = 1.0f;
inline constexpr Vec2 ColorPickerSelectorSize{8.0f, 8.0f};
// 견본 버튼 덮개 색이다(UE ColorPreviewButton (0,0,0,0.4)).
inline constexpr LinearColor ColorPreviewOverlay{0.0f, 0.0f, 0.0f, 0.4f};
// 기본 색 선택 스타일이다(UE StarshipCoreStyle 2040–2159행: 입력 테두리 투명 + InputOutline·
// Primary·Hover 1 px 반경 4, MultipleValuesBackground RB(Input, 4), RecessedBackground RB(Recessed,
// 8), AddButton 투명 + DropdownOutline(올림 Hover2), DeleteButton 투명(올림 DropdownOutline),
// ThemesComboButton RB(Dropdown, 4, Input, 1), HexMode RB(Panel, 4, Panel, 1), 선택자 흰 원
// 8×8(검정 외곽선 1 — UE Circle 그림 대신), "ColorSlider.SpinBox" = 기본 숫자 칸에 바탕
// Input·외곽선 없음).
ROCKS_UICORE_API const ColorPickerStyle& DefaultColorPickerStyle() noexcept;
// 차트 여백 기본값이다(42.7절 UWS4c — 앱 스타일 "Chart", 멤버 기본값과 같다).
ROCKS_UICORE_API const ChartStyle& DefaultChartStyle() noexcept;
// 코드 편집기의 색과 여백이다(53.13.7절 — 앱 스타일 "CodeEditor"). 구문 색은 UE
// SyntaxHighlight.SourceCode.* 값이다.
ROCKS_UICORE_API const CodeEditorStyle& DefaultCodeEditorStyle() noexcept;
// 밝은 바탕에 쓰는 구문 색이다(53.13.7절). 밝은 테마를 쓰는 앱이 "CodeEditor" 스타일에 넣는다.
//
// 사용 예:
//   CodeEditorStyle style = DefaultCodeEditorStyle();
//   style.syntax = LightCodeSyntaxColors();
//   (void)styles.Set<CodeEditorStyle>(CodeEditorStyleName, style);
ROCKS_UICORE_API const CodeSyntaxColors& LightCodeSyntaxColors() noexcept;

// 편집 글자 상자의 반경·여백이다(UE "NormalEditableTextBox" — StarshipCoreStyle.cpp 1364–1378행:
// RB(…, InputFocusRadius 4, …), Padding (8, 3, 8, 4)).
inline constexpr float EditableTextBoxCornerRadius = 4.0f;
inline constexpr Vec4 EditableTextBoxPadding{8.0f, 3.0f, 8.0f, 4.0f};

// 기본 편집 글자 스타일이다(UE "NormalEditableText" — 1346–1356행: 선택 바탕 Highlight, caret
// White, 조합 밑줄은 전경 점선, 힌트 불투명도 0.35 — SlateEditableTextLayout.h 79행).
ROCKS_UICORE_API const EditableTextStyle& DefaultEditableTextStyle() noexcept;

// 기본 편집 글자 상자 스타일이다(UE "NormalEditableTextBox" — 14장 4.4절: 바탕 RB(Input, 4,
// InputOutline, 1)·올림 RB(Input, 4, Hover, 1)·초점 RB(Input, 4, Primary, 1)·읽기 전용 RB(Header,
// 4, InputOutline, 1), 전경 Foreground·초점 White·읽기 전용 물려받음, 오류 표지 RB(Error, 4)).
ROCKS_UICORE_API const EditableTextBoxStyle& DefaultEditableTextBoxStyle() noexcept;
// 검색 상자다(UE "SearchBox" 1383–1389행 — 외곽선 보통 Secondary·올림 Hover·초점 Primary, 읽기
// 전용 Header·InputOutline, 나머지는 편집 상자와 같다 — 26.6절).
ROCKS_UICORE_API const SearchBoxStyle& DefaultSearchBoxStyle() noexcept;
// 경로 표시 조각 버튼이다(UE "BreadcrumbButton" 680–686행 — 보통 없음, 올림 선택색
// 18A0FB(sRGB)·눌림 (0.701, 0.225, 0.003)(선형), 반경 4 — 26.7절).
ROCKS_UICORE_API const ButtonStyle& DefaultBreadcrumbButtonStyle() noexcept;
inline constexpr uint32 BreadcrumbSelectionRgba = 0x18A0FBFFu;
inline constexpr LinearColor BreadcrumbPressedColor{0.701f, 0.225f, 0.003f, 1.0f};
inline constexpr float BreadcrumbCornerRadius = 4.0f;

// 툴팁 글꼴 크기(UE "ToolTip.Font" = Regular 9 — StarshipCoreStyle.cpp 510행)와 줄바꿈 폭(UE
// Slate.ToolTipWrapWidth 기본 1000 — SToolTip.cpp 9–12행)이다.
inline constexpr float ToolTipFontSize = 9.0f;
inline constexpr float ToolTipWrapWidth = 1000.0f;
// 툴팁 여백이다(UE SToolTip TextMargin 기본 8 — SToolTip.h 30행). 모든 툴팁이 같다(9.1절 UW4t
// 정정 — UE 글자 전용 경로의 11은 밝은 바탕용이라 쓰지 않는다).
inline constexpr float ToolTipPadding = 8.0f;
// 툴팁 바탕 모서리 반경이다(UE "ToolTip.Background"는 각졌다 — 메뉴 판과 같은 4로 둥글린다,
// 사용자 결정 2026-12-08).
inline constexpr float ToolTipCornerRadius = 4.0f;
// 툴팁 단축키 표지다(UE "ToolTip.KeybindBorder" RB(#808080, 4)·"ToolTip.KeybindText" Bold 10 흰색 —
// DocumentationStyleSet.cpp 65–69행, 여백 (4, 2)·제목과 9 — SDocumentationToolTip.cpp 189–193행).
// 설명 줄 간격은 Padding(0, 5, 0, 0)(278행)이다.
inline constexpr float ToolTipShortcutRadius = 4.0f;
inline constexpr Vec4 ToolTipShortcutPadding{4.0f, 2.0f, 4.0f, 2.0f};
inline constexpr float ToolTipShortcutGap = 9.0f;
inline constexpr float ToolTipShortcutFontSize = 10.0f;
inline constexpr float ToolTipLineGap = 5.0f;

// 툴팁 스타일이다 — 글자·제목/단축키/설명·내용 툴팁이 모두 이것이다(Docs/Design/UiToolkit 9.1절
// UW4t 정정, 사용자 결정 2026-12-08). 바탕 RB(Dropdown, ToolTipCornerRadius, DropdownOutline, 1)·
// 여백 8·글자 Regular 9 Foreground, 제목 ForegroundHover·설명 Foreground다(UE "ToolTip.Background"
// 색 — StarshipCoreStyle.cpp 511행, 모서리만 둥글림). 테마를 바꾸면 툴팁도 따라 바뀐다.
ROCKS_UICORE_API const ToolTipStyle& DefaultToolTipStyle() noexcept;
// 마크다운 뷰 기본값이다(Docs/Design/UiToolkit 28.3절 — MarkdownStyle 기본 멤버 값).
ROCKS_UICORE_API const MarkdownStyle& DefaultMarkdownStyle() noexcept;

// 바탕·여백 없는 툴팁 스타일이다(UE UWidget::SetToolTip — SToolTip.TextMargin(0).BorderImage(
// nullptr), Widget.cpp 1514–1516행). 모양을 스스로 그리는 사용자 위젯 툴팁에 쓴다.
ROCKS_UICORE_API const ToolTipStyle& BareToolTipStyle() noexcept;

// 창 버튼 판 크기(UE IMAGE_BRUSH_SVG(..., FVector2f(42, 23)) — StarshipCoreStyle.cpp 770–800행)다.
inline constexpr Vec2 WindowButtonSize{42.0f, 23.0f};
// 창 버튼 올림 바탕이다(UE "Window.MinMaxRestoreButtonHover" FColor(255, 255, 255, 40), 닫기
// "Window.CloseButtonHover" FColor(255, 20, 20, 150) — 824–830행). 선형 색(sRGB 20 → 0.007).
inline constexpr LinearColor WindowButtonHoverFill{1.0f, 1.0f, 1.0f, 40.0f / 255.0f};
inline constexpr LinearColor WindowCloseHoverFill{1.0f, 0.007f, 0.007f, 150.0f / 255.0f};
// 창 틀이다(UE "Window" — 815–820행: 바탕 Recessed, 틀 RB(Recessed, 2, WindowBorder, 2), 외곽선
// RB(Recessed, 2, InputOutline, 1)을 2 안쪽(SWindow.cpp 620–624행), 내용 여백 3).
inline constexpr float WindowCornerRadius = 2.0f;
inline constexpr float WindowBorderThickness = 2.0f;
inline constexpr float WindowOutlineInset = 2.0f;
inline constexpr Vec4 WindowBorderPadding{3.0f, 3.0f, 3.0f, 3.0f};
// 제목 글자 여백(SWindowTitleBar.cpp 297행)과 작은 앱 아이콘이다. UE "AppIcon.Small"은 24x24에 여백
// (4, 4, 0, 0)이지만(StarshipCoreStyle.cpp 289–290행) 그 SVG는 그림 안에 여백이 있다. Rocks 로고는
// 칸을 꽉 채워 같은 값이면 제목 막대·메뉴에 붙어 답답했다(사용자 지적 2026-12-08). 그래서 20x20에
// 사방 여백(좌우 8, 위아래 4)을 둔다 — 칸 높이는 UE와 같은 28이라 제목 막대 높이는
// 그대로다(19.6절).
inline constexpr Vec4 WindowTitlePadding{5.0f, 2.0f, 5.0f, 2.0f};
inline constexpr Vec2 WindowAppIconSize{20.0f, 20.0f};
inline constexpr Vec4 WindowAppIconPadding{8.0f, 4.0f, 8.0f, 4.0f};
// 큰 앱 아이콘이다(UE "AppIcon" 45x45, 여백 5 — StarshipCoreStyle.cpp 283–284행). 제목 막대는
// 25이고 그 아래 메이저 탭 줄이 아이콘 폭 + 12에서 시작한다(SDockingTabStack.cpp 980–987행).
inline constexpr Vec2 WindowLargeAppIconSize{45.0f, 45.0f};
inline constexpr Vec4 WindowLargeAppIconPadding{5.0f, 5.0f, 5.0f, 5.0f};
inline constexpr float WindowLargeIconBarHeight = 25.0f;
inline constexpr float WindowLargeIconTabInset = WindowLargeAppIconSize.x + 12.0f;
// 비활성 창의 제목·앱 아이콘 불투명도다(UE FWidgetStyle::SubdueAmount 0.6 — WidgetStyle.cpp 11행).
// UE Starship은 활성·비활성 제목 brush가 둘 다 없어 차이가 없다 — 어느 창이 활성인지 보이게 하는
// Rocks 개선이다.
inline constexpr float InactiveWindowTitleOpacity = 0.6f;

// 메뉴 값이다(UE StarshipCoreStyle.cpp 2505–2653행·SMenuEntryBlock.cpp 583–664행): 항목 칸 여백
// "Menu.Block.Padding" (12, 1, 5, 1), 아이콘 칸 "Menu.MenuIconSize" 14(+2)·여백 (2, 0, 6, 0), 라벨
// 여백 (2, 0, 6, 0), 단축키 앞 25 + 여백 (16, 0, 4, 0), 하위 메뉴 표시 앞 7·chevron 16, 구분선
// White25 1 px·여백 (12, 6), 묶음 제목 Bold 7·자간 250·White25·여백 (12, 6)·오른쪽 선까지 14,
// 라디오 8x8(Input·누름 Hover2·켜면 White), 체크 상자 18x18(Panel·반경 3·Hover 외곽선), 상자 없는
// 체크 16, 체크 칸 여백 (2, 0, 8, 0)과 그 뒤 내용 여백 2, 항목 버튼 여백 (0, 2)·눌림 (0, 3, 0, 1).
inline constexpr Vec4 MenuRowPadding{12.0f, 1.0f, 5.0f, 1.0f};
inline constexpr float MenuIconSize = 14.0f;
inline constexpr Vec4 MenuIconPadding{2.0f, 0.0f, 6.0f, 0.0f};
inline constexpr Vec4 MenuCheckPadding{2.0f, 0.0f, 10.0f, 0.0f};
inline constexpr float MenuCheckSize = 16.0f;
inline constexpr float MenuCheckBoxSize = 18.0f;
inline constexpr float MenuCheckBoxCornerRadius = 3.0f;
inline constexpr float MenuCheckGap = 2.0f;
inline constexpr Vec4 MenuLabelPadding{2.0f, 0.0f, 6.0f, 0.0f};
// UE에 없는 값이다(이름 아래 설명 줄이 있는 항목의 위아래 — MenuStyle::description).
inline constexpr float MenuDescriptionPadding = 6.0f;
inline constexpr float MenuKeybindingGap = 25.0f;
inline constexpr Vec4 MenuKeybindingPadding{16.0f, 0.0f, 4.0f, 0.0f};
inline constexpr float MenuSubMenuGap = 7.0f;
inline constexpr float MenuSubMenuIconSize = 16.0f;
inline constexpr float MenuSeparatorThickness = 1.0f;
inline constexpr Vec4 MenuSeparatorPadding{12.0f, 6.0f, 12.0f, 6.0f};
inline constexpr float MenuHeadingFontSize = 7.0f;
inline constexpr int32 MenuHeadingLetterSpacing = 250;
inline constexpr Vec4 MenuHeadingPadding{12.0f, 6.0f, 12.0f, 6.0f};
inline constexpr float MenuHeadingLineGap = 14.0f;
inline constexpr float MenuRadioSize = 8.0f;
inline constexpr Vec4 MenuButtonPadding{0.0f, 2.0f, 0.0f, 2.0f};
inline constexpr Vec4 MenuButtonPressedPadding{0.0f, 3.0f, 0.0f, 1.0f};
// 메뉴 막대 버튼 여백이다("WindowMenuBar.MenuBar.Padding" (12, 4)).
inline constexpr Vec4 MenuBarButtonPadding{12.0f, 4.0f, 12.0f, 4.0f};
// 패널 안쪽 여백이다(MultiBox.cpp 1496행). 강조는 좌우 끝까지 닿고, 외곽선은 내용 위에 겹쳐 그려
// 자리를 차지하지 않는다(MenuStack.cpp 121–126행).
inline constexpr Vec4 MenuPanelPadding{0.0f, 8.0f, 0.0f, 8.0f};
// 메뉴의 가장 큰 높이다(FMenuBuilder::MakeWidget). 넘으면 스크롤한다.
inline constexpr float MenuMaxHeight = 1000.0f;
// 이름이 있는 위젯 항목의 들여쓰기다(SWidgetBlock — "Menu.Block.IndentedPadding" 18 + 체크 칸 14,
// 오른쪽 8). 체크 상자가 있는 메뉴에서 이름이 항목 이름과 같은 자리에 온다.
inline constexpr float MenuWidgetIndent = 32.0f;
inline constexpr float MenuWidgetTrailing = 8.0f;
// 긴 메뉴의 스크롤 위치 막대 폭·반경이다(VS Code 메뉴 스크롤 막대처럼 얇게).
inline constexpr float MenuScrollThumbWidth = 4.0f;
inline constexpr float MenuScrollThumbRadius = 2.0f;

// 펼친 메뉴 기본 스타일이다(UE "Menu").
ROCKS_UICORE_API const MenuStyle& DefaultMenuStyle() noexcept;

// 메뉴 막대 기본 스타일이다(UE "WindowMenuBar").
ROCKS_UICORE_API const MenuBarStyle& DefaultMenuBarStyle() noexcept;

// 직접 그린 창 테두리 기본 스타일이다(UE "Window").
ROCKS_UICORE_API const WindowStyle& DefaultWindowStyle() noexcept;

// 키보드 초점 외곽선이다(UE 핵심 스타일 "FocusRectangle" — StarshipCoreStyle.cpp 217행: 투명 채움,
// 반경 FocusOutlineRadius, 외곽선 Primary·ControlOutlineThickness).
ROCKS_UICORE_API const StyleBrush& FocusOutlineStyle() noexcept;

// 강조색(Primary) 바탕 위의 초점 외곽선이다(외곽선 White — Primary 외곽선은 Primary 바탕에 묻힌다.
// UE에 없는 Rocks 개선, Docs/Design/UiToolkit 9.1절 UW4f1).
ROCKS_UICORE_API const StyleBrush& FocusOutlineOnAccentStyle() noexcept;

// 보통 텍스트 스타일이다(UE "NormalText" — 1252–1258행: Regular 10, 상속 전경색).
ROCKS_UICORE_API const TextStyle& NormalTextStyle() noexcept;

// 버튼 글자 스타일이다(UE "ButtonText"·"SmallButtonText" = NormalText + 말줄임 — 1498–1523행;
// 말줄임은 레이블 설정이라 글자 모양은 NormalText와 같다).
ROCKS_UICORE_API const TextStyle& ButtonTextStyle() noexcept;

// 주 동작 버튼 글자 스타일이다(UE "PrimaryButtonText" — NormalBold, 1511행).
ROCKS_UICORE_API const TextStyle& PrimaryButtonTextStyle() noexcept;

} // namespace rocks::ui
