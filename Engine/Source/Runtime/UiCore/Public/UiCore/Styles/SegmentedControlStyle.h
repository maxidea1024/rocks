#pragma once

#include <UiCore/Styles/CheckBoxStyle.h>
#include <UiCore/Styles/TextStyle.h>

namespace rocks::ui {

// 세그먼트 컨트롤 스타일이다(UE FSegmentedControlStyle — StarshipCoreStyle.cpp 1751–1776행): 칸
// 토글 체크 스타일(첫·가운데·끝 — Starship은 셋이 같다: 평소 없음·올림 Hover·눌림 Header·고름
// Dropdown, 전경 Foreground·ForegroundHover, 여백 (8, 3)), 바탕 RB(Input, InputFocusRadius), 칸
// 여백 1(오른쪽은 바탕 오른쪽 여백으로), 글자 SmallButtonText.
struct SegmentedControlStyle {
    CheckBoxStyle control{};
    CheckBoxStyle first{};
    CheckBoxStyle last{};
    StyleBrush background{};
    Vec4 uniformPadding{};
    TextStyle text{};
    bool operator==(const SegmentedControlStyle&) const noexcept = default;
};

ROCKS_UICORE_API const SegmentedControlStyle& DefaultSegmentedControlStyle() noexcept;

} // namespace rocks::ui
