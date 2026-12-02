#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 선택기 숫자 막대 채널이다(25.6절 — 왼쪽 R·G·B·A, 오른쪽 H·S·V).
enum class ColorPickerChannel : uint8 {
    Red,
    Green,
    Blue,
    Alpha,
    Hue,
    Saturation,
    Value,
    // 끝 표지다(채널 수).
    Count
};

} // namespace rocks::ui
