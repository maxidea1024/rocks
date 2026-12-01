#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/String.h>

namespace rocks::ui {

// 테마 안 색 하나다(Docs/Design/UiToolkit 25.7절 — UE FColorInfo). 값은 HSV(R = H 도, G = S, B = V,
// A)이고 레이블은 비어 있을 수 있다.
struct ColorThemeColor {
    explicit ColorThemeColor(Allocator& allocator) noexcept : label(allocator) {
    }

    LinearColor hsv{0, 0, 1, 1};
    String label;
};

} // namespace rocks::ui
