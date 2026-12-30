#pragma once

#include <Core/Math/Color.h>

namespace rocks::ui {

// 그라데이션 스톱 하나다(25.2절 — UE FSlateGradientStop). position은 축을 따라 0..1, color는
// straight alpha 선형 색이다.
struct GradientStop {
    float position = 0;
    LinearColor color{1, 1, 1, 1};
};

} // namespace rocks::ui
