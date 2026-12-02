#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 색 막대 방향이다(Docs/Design/UiToolkit 25.5절 — UE SColorSlider Orientation). 가로는 레이블·
// 막대·숫자 칸, 세로는 막대만이다.
enum class ColorSliderOrientation : uint8 {
    Horizontal,
    Vertical
};

} // namespace rocks::ui
