#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 범위의 어느 끝인지다. 상수는 Minimum만 쓴다.
enum class DistributionEnd : uint8 {
    Minimum,
    Maximum,
};

inline constexpr uint32 DistributionEndCount = 2;

} // namespace rocks::ui
