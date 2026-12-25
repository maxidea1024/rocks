#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 곡선의 키 범위 밖 가운데 어느 쪽인지다(UE Pre-Infinity·Post-Infinity).
enum class CurveSide : uint8 {
    // 첫 키 앞이다.
    Before,
    // 마지막 키 뒤다.
    After,
};

} // namespace rocks::ui
