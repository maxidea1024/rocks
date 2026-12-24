#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>

// 후처리 설정을 확인하고 크기를 정하는 식들이 같이 쓰는 도우미다(Docs/Design/Renderer 51장).
namespace rocks::render::post_math {

inline constexpr float PercentToFraction = 0.01f;

constexpr bool Within(int32 value, int32 low, int32 high) noexcept {
    return value >= low && value <= high;
}

// NaN이면 거짓이다.
constexpr bool Inside(float value, float low, float high) noexcept {
    return value >= low && value <= high;
}

template <usize Count>
bool AllFinite(const float (&values)[Count]) noexcept {
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

constexpr int32 DivideRoundUp(int32 value, int32 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

constexpr IntVec2 DivideRoundUp(IntVec2 value, int32 divisor) noexcept {
    return IntVec2(DivideRoundUp(value.x, divisor), DivideRoundUp(value.y, divisor));
}

} // namespace rocks::render::post_math
