#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 요소가 내주는 값의 종류다.
enum class AccessibleValueKind : uint8 {
    None,
    // AccessibleValue::text다(편집 칸).
    Text,
    // AccessibleValue::number·minimum·maximum·step이다(슬라이더·진행 막대).
    Number
};

} // namespace rocks::ui
