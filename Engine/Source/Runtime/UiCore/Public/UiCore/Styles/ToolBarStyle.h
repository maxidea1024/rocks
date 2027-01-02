#pragma once

#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/CheckBoxStyle.h>
#include <UiCore/Styles/ComboButtonStyle.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiCore/Styles/ToolBarWrapButtonStyle.h>

namespace rocks::ui {

// 툴바 아이콘 크기다(UE "ToolBar" Icon40x40·"SlimToolBar" Icon20x20, 넘침 아이콘 Icon16x16 —
// StarshipCoreStyle.cpp 2357·2360·2440행).
inline constexpr float ToolBarIconSize = 40.0f;
inline constexpr float SlimToolBarIconSize = 20.0f;
inline constexpr float ToolBarWrapIconSize = 16.0f;
// 툴바 선택 색이다(테마 칸 아님 — UE SelectionColor #18A0FB(sRGB)·SelectionColor_Pressed (0.701,
// 0.225, 0.003)(선형), StarshipCoreStyle.cpp 60–63행).
inline constexpr uint32 ToolBarSelectionRgba = 0x18A0FBFFu;
inline constexpr LinearColor ToolBarSelectionPressedColor{0.701f, 0.225f, 0.003f, 1.0f};
// 구분선 두께 기본값이다(UE FToolBarStyle SeparatorThickness 2 — ToolBarStyle.cpp 51행).
inline constexpr float ToolBarSeparatorThickness = 2.0f;
// 등록 이름이다(UE "ToolBar"·"SlimToolBar" — StarshipCoreStyle.cpp 2362·2460행, CoreStyle 집합).
inline constexpr StringView ToolBarStyleName = "ToolBar";
inline constexpr StringView SlimToolBarStyleName = "SlimToolBar";
// 상태 표시줄 툴바 이름이다(UE "StatusBarToolBar" — 1982–1989행). ToolBarBuilder::SetStyleName으로
// 쓴다.
inline constexpr StringView StatusBarToolBarStyleName = "StatusBarToolBar";
// 플레이 묶음 backplate 칸 스타일 이름이다(UE StarshipStyle.cpp 6173–6282행 — 에디터 스타일 집합,
// Docs/Design/RocksStrata 44.4.1 3). 툴바 칸 스타일(ToolBarBuilder::SetNextBlockStyle)로 쓴다.
inline constexpr StringView BackplateLeftToolBarStyleName = "Toolbar.BackplateLeft";
inline constexpr StringView BackplateLeftPlayToolBarStyleName = "Toolbar.BackplateLeftPlay";
inline constexpr StringView BackplateCenterToolBarStyleName = "Toolbar.BackplateCenter";
inline constexpr StringView BackplateCenterStopToolBarStyleName = "Toolbar.BackplateCenterStop";
inline constexpr StringView BackplateRightToolBarStyleName = "Toolbar.BackplateRight";
inline constexpr StringView BackplateRightComboToolBarStyleName = "Toolbar.BackplateRightCombo";
// 주 툴바의 편집 모드 콤보 칸 스타일 이름이다(에디터 스타일 집합 — Docs/Design/RocksStrata 51.6절,
// UE LevelEditorToolBar.cpp 1351–1460행). 바탕이 있는 보통 콤보이고 아이콘 16, 글자와의 사이 6,
// 좌우 10이다.
inline constexpr StringView EditorModesToolBarStyleName = "Toolbar.EditorModes";
// 뷰포트 툴바다(UE "ViewportToolbar" — 에디터 스타일 집합, Docs/Design/RocksStrata 44.4.7절).
// 높이 32, 아이콘 16이다. 접힌 콤보는 ViewportToolBarStyleName, 그 메뉴에서 꺼내 펼친 단추는 Raised
// 이름을 쓴다. Transform 묶음은 펼친 단추 사이가 붙는 TransformTools 이름이다.
inline constexpr StringView ViewportToolBarStyleName = "ViewportToolbar";
inline constexpr StringView ViewportToolBarRaisedStyleName = "ViewportToolbar.Raised";
inline constexpr StringView ViewportTransformToolBarStyleName = "ViewportToolbar.TransformTools";
inline constexpr StringView ViewportTransformToolBarRaisedStyleName =
    "ViewportToolbar.TransformTools.Raised";
// 눌러서 고칠 것을 알리는 펼친 단추다(실시간 꺼짐).
inline constexpr StringView ViewportWarningToolBarRaisedStyleName = "ViewportToolbarWarning.Raised";

// 단계 밖 UE 여백 값이다(나머지 여백은 단계 — Docs/Design/UiToolkit 42.7절 UWS3c3a): 들여 쓴 위젯
// 칸 왼쪽 18(2329행), Slim 바탕 세로 6(2366행), Slim 구분선 세로 -5(2381행), Slim 넘침 칸
// (0, -6, -4, -6)(2393행), Slim 넘침 단추 가로 6(2404–2405행).
inline constexpr float ToolBarIndentedBlockLeft = 18.0f;
inline constexpr float SlimToolBarBackgroundPaddingY = 6.0f;
inline constexpr float SlimToolBarSeparatorPaddingY = -5.0f;
// 상태 표시줄 툴바 값이다(UE 1985–1986행). UE의 라벨 여백은 (5, 5, 0, 5)인데, 위아래 5까지 두면
// 높이 32인 막대에 글자가 다 들어가지 않아 아래로 처진다. 세로는 가운데에 놓는 것으로 충분하다.
inline constexpr Vec4 StatusBarToolBarLabelPadding{5.0f, 0.0f, 0.0f, 0.0f};
inline constexpr float StatusBarToolBarIconSize = 16.0f;

// 툴바 스타일이다(UE FToolBarStyle — SlateCore ToolBarStyle.h 71–290행, Docs/Design/UiToolkit
// 32.2절). 칸 여백: 버튼·토글은 buttonPadding 좌우(UE SToolBarButtonBlock 508행), 콤보는
// comboButtonPadding 네 변(SToolBarComboButtonBlock 378행), 위젯 칸은 blockPadding(들여쓰면
// indentedBlockPadding — SWidgetBlock 106행). checkBoxPadding은 UE 필드이고 UE MultiBox가 쓰지
// 않는다(값만 같게 둔다).
// 위젯 칸 라벨 여백 기본값이다(UE SWidgetBlock 라벨 칸 Padding (2, 0, 6, 0) + 글자 오른쪽
// IconRightPadding 4 — SWidgetBlock.cpp 172·214–222행).
inline constexpr Vec4 ToolBarWidgetLabelPadding{6.0f, 0.0f, 10.0f, 0.0f};

struct ToolBarStyle {
    StyleBrush background{};
    Vec4 backgroundPadding{};
    ButtonStyle button{};
    CheckBoxStyle toggleButton{};
    ComboButtonStyle comboButton{};
    // 앞 단추의 선택지를 여는 좁은 콤보다(UE SettingsComboButton — 세로 말줄임 그림만,
    // ToolBarBuilder::AddSettingsComboButton).
    ComboButtonStyle settingsComboButton{};
    // 분할 콤보(누르면 켜고 끄는 토글 + 선택지를 여는 콤보)의 두 쪽이다(UE ".SplitToggleButton"·
    // ".SplitComboButton"). 비우면 toggleButton과 comboButton이다.
    Optional<CheckBoxStyle> splitToggleButton{};
    Optional<ComboButtonStyle> splitComboButton{};
    // 분할 콤보의 어느 쪽이든 올렸을 때 블록 전체에 까는 바탕이다(UE BlockHovered).
    StyleBrush blockHovered = StyleBrush::None();
    Vec4 buttonPadding{};
    Vec4 comboButtonPadding{};
    // 선택지 콤보의 칸 여백이다. 앞 단추가 오른쪽 칸 여백을 버리므로 왼쪽 0이면 둘이 맞닿는다(UE는
    // 한 블록 안에 둘을 붙인다 — SToolBarComboButtonBlock bIsSplitButton).
    Vec4 settingsComboButtonPadding{};
    Vec4 checkBoxPadding{};
    Vec4 blockPadding{};
    Vec4 indentedBlockPadding{};
    StyleBrush separator{};
    float separatorThickness = ToolBarSeparatorThickness;
    Vec4 separatorPadding{};
    TextStyle label{};
    Vec4 labelPadding{};
    // 위젯 칸(AddWidget) 라벨 여백이다 — 라벨과 위젯 사이는 오른쪽 값이다(32.2절). UE는 코드
    // 고정값, Rocks는 스타일 필드다.
    Vec4 widgetLabelPadding = ToolBarWidgetLabelPadding;
    float iconSize = 16.0f;
    Vec4 iconPadding{};
    // 글자가 보일 때의 아이콘 여백이다(UE IconPaddingWithVisibleLabel — 비우면 iconPadding).
    Optional<Vec4> iconPaddingWithVisibleLabel{};
    bool showLabels = true;
    // 메뉴에서 꺼내 펼친 단추 묶음 뒤의 빈칸이다(UE RaisedChildrenRightPadding).
    float raisedChildrenRightPadding = 0.0f;
    ToolBarWrapButtonStyle wrapButton{};
    bool operator==(const ToolBarStyle&) const noexcept = default;
};

// 보통 툴바다(UE "ToolBar" — StarshipCoreStyle.cpp 2314–2362행: 바탕 Panel·여백 (0, 4), 버튼은
// 바탕 없음·올림 선택 색·눌림 눌림 선택 색, 토글은 체크가 눌림 색, 아이콘 40, 넘침 구분선 없음).
ROCKS_UICORE_API const ToolBarStyle& DefaultToolBarStyle() noexcept;
// 얇은 툴바다(UE "SlimToolBar" — 2364–2440행: 바탕 Panel·여백 (4, 6), SimpleButton 기반 버튼,
// SimpleComboButton 콤보, ToggleButtonCheckbox 토글, 아이콘 20, 넘침 버튼은 단색 콤보).
ROCKS_UICORE_API const ToolBarStyle& DefaultSlimToolBarStyle() noexcept;
// 상태 표시줄 툴바다(UE "StatusBarToolBar" — 1982–1989행: SlimToolBar에서 바탕을 빼고 바탕 여백
// (4, 4), 아이콘 16). 막대가 상태 표시줄의 높이를 다 쓴다.
ROCKS_UICORE_API const ToolBarStyle& DefaultStatusBarToolBarStyle() noexcept;

} // namespace rocks::ui
