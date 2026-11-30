#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 16진 입력이 읽고 쓰는 색 공간이다(25.6절 — UE "Hex sRGB"·"Hex Linear").
enum class ColorPickerHexMode : uint8 {
    Srgb,
    Linear
};

} // namespace rocks::ui
