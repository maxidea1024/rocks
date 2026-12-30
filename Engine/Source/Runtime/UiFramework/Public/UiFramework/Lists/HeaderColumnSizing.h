#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 열 너비 규칙이다(UE SHeaderRow FillWidth·FixedWidth·ManualWidth — 26.5절).
enum class HeaderColumnSizing : uint8 {
    // 남은 폭을 무게(width)의 비율로 나눈다(끌어 바꾼다).
    Fill,
    // 고정 폭(width)이다(끌 수 없다).
    Fixed,
    // 처음 폭(width)에서 끌어 바꾸는 폭이다.
    Manual
};

} // namespace rocks::ui
