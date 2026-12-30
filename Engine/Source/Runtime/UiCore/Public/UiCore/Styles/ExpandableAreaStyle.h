#pragma once

#include <Core/Math/Vector4.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 펼침 영역 스타일이다(Docs/Design/UiToolkit 31.10절 — UE FExpandableAreaStyle "ExpandableArea"
// RolloutAnimationSeconds와 SExpandableArea 고정값): 머리 여백(4, 2), 본문 여백 1, 화살표 뒤 3,
// 테두리 RB(Panel, 4)("ExpandableArea.Border"), 펼침 0.1초.
// 기본값(UE SExpandableArea.h 46–48행 HeaderPadding(4, 2)·Padding(1)·화살표 뒤 3, "ExpandableArea.
// Border" RB(Panel, 4) — StarshipCoreStyle.cpp 581–586행, RolloutAnimationSeconds 0.1 —
// SlateTypes.cpp 420행)이다.
inline constexpr Vec4 ExpandableAreaHeaderPadding{4, 2, 4, 2};
inline constexpr Vec4 ExpandableAreaBodyPadding{1, 1, 1, 1};
inline constexpr float ExpandableAreaArrowGap = 3.0f;
inline constexpr float ExpandableAreaCornerRadius = 4.0f;
inline constexpr double ExpandableAreaRolloutSeconds = 0.1;

// 멤버 기본값이 곧 기본 스타일이다(DefaultExpandableAreaStyle과 같다).
struct ExpandableAreaStyle {
    Vec4 headerPadding = ExpandableAreaHeaderPadding;
    Vec4 bodyPadding = ExpandableAreaBodyPadding;
    float arrowGap = ExpandableAreaArrowGap;
    StyleBrush border = StyleBrush::RoundedBox(ThemeSlot::Panel, ExpandableAreaCornerRadius);
    double rolloutSeconds = ExpandableAreaRolloutSeconds;
    bool operator==(const ExpandableAreaStyle&) const noexcept = default;
};

} // namespace rocks::ui
