#pragma once

#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 분할 막대 손잡이 모양이다(UE FSplitterStyle — Docs/Design/UiToolkit 26.4절). 손잡이는 자식 위에
// 그린다. 보통·올림(끄는 중 포함) brush와 손잡이 두께·판정 두께다.
struct SplitterStyle {
    StyleBrush handle{};
    StyleBrush handleHighlight{};
    float handleSize = 5.0f;
    float hitSize = 5.0f;
    bool operator==(const SplitterStyle&) const noexcept = default;
};

} // namespace rocks::ui
