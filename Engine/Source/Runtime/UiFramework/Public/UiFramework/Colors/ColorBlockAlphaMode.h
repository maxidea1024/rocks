#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 색 견본의 알파 표시다(Docs/Design/UiToolkit 25.3절 — UE EColorBlockAlphaDisplayMode).
enum class ColorBlockAlphaMode : uint8 {
    // 알파를 적용해 하나로 보인다.
    Combined,
    // 긴 축의 앞 절반은 알파 적용, 뒤 절반은 불투명이다.
    Separate,
    // 앞 절반은 불투명, 뒤 절반은 알파 적용이다.
    SeparateReverse,
    // 알파를 무시하고 불투명으로 보인다.
    Ignore
};

} // namespace rocks::ui
