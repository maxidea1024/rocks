#pragma once

#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/ComboButtonStyle.h>

namespace rocks::ui {

// 툴바 넘침 버튼 툴팁이다(UE SClippingHorizontalBox "Click to expand toolbar" — Docs/Design/
// UiToolkit 32.2절).
inline constexpr TextLiteral ToolBarWrapButtonToolTip =
    Loc("UiCore.ToolBarWrapButton.ToolTip", "Click to expand toolbar");

// 툴바 넘침 버튼 스타일이다(UE FWrapButtonStyle — ToolBarStyle.h 12–63행, 기본값 ToolBarStyle.cpp
// 8–14행). 잘린 블록이 있을 때 툴바 끝에 보이는 콤보 버튼이고, 누르면 잘린 블록을 메뉴로 연다.
// 비운 Optional은 툴바 값을 쓴다(콤보는 툴바 comboButton, 구분선 brush·두께·여백은 툴바 값).
struct ToolBarWrapButtonStyle {
    // 넘침 버튼 바깥 여백이다(UE Padding).
    Vec4 padding{};
    // 펼침 아이콘이다(UE ExpandBrush — Normal·Slim 모두 "Common/menu" 16).
    StyleBrush expandBrush{};
    bool hasDownArrow = true;
    Optional<ComboButtonStyle> comboButton{};
    // 넘침 버튼 앞에 구분선을 둔다(UE bIncludeSeparator — 기본 true, Normal 툴바는 false).
    bool includeSeparator = true;
    Optional<StyleBrush> separatorBrush{};
    Optional<float> separatorThickness{};
    Optional<Vec4> separatorPadding{};
    bool operator==(const ToolBarWrapButtonStyle&) const noexcept = default;
};

} // namespace rocks::ui
