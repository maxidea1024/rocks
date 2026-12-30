#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 선택기 색 영역 모드다(Docs/Design/UiToolkit 25.6절 — UE Wheel·Spectrum, 사각형은 Rocks 추가).
// 모드 버튼·색 영역 오른쪽 누름은 이 순서로 돈다.
enum class ColorPickerMode : uint8 {
    Wheel,
    Spectrum,
    Square,
    // 끝 표지다(모드 수).
    Count
};

} // namespace rocks::ui
