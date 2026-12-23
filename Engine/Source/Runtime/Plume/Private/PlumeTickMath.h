#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks::plume_tick {

// UE FMath::Fmod 크기 하한이다(UE_SMALL_NUMBER — 나누는 값 절댓값이 이 값 이하면 0).
inline constexpr float FmodSmallNumber = 1.0e-8f;

// UE FMath::Fmod(float)다(GenericPlatformMath.cpp 88–98): |divisor| ≤ 1e-8이면 0, 아니면 정확한
// 나머지(C fmodf와 같다 — math::Fmod).
inline float UeFmod(float dividend, float divisor) noexcept {
    if (math::Abs(divisor) <= FmodSmallNumber) {
        return 0.0f;
    }

    return math::Fmod(dividend, divisor);
}

// UE FMath::FloorToInt(float)를 포화로 정한 것이다(PUD148): NaN은 0, int32 범위 밖은 끝값이다(UE
// (int)floorf는 범위 밖이 정의되지 않는다).
inline int32 FloorToIntSaturate(float value) noexcept {
    if (math::IsNaN(value)) {
        return 0;
    }

    const float floored = math::Floor(value);
    // 2^31은 float로 정확하다. 그 이상·−2^31 미만은 끝값이다.
    constexpr float UpperExclusive = 2147483648.0f;
    constexpr float Lower = -2147483648.0f;
    if (floored >= UpperExclusive) {
        return NumericLimits<int32>::Max();
    }

    if (floored < Lower) {
        return NumericLimits<int32>::Min();
    }

    return static_cast<int32>(floored);
}

} // namespace rocks::plume_tick
