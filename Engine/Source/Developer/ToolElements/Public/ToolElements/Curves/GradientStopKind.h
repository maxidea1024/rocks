#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 그라데이션 정지점의 줄이다.
enum class GradientStopKind : uint8 {
    // R·G·B 곡선에 함께 있는 키다. 막대 위 줄이다.
    Color,
    // A 곡선의 키다. 막대 아래 줄이다.
    Opacity
};

} // namespace rocks::ui
