#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

// 병합 셰이더(HLSL)의 산술을 CPU에서 같은 순서로 하는 도우미다(Docs/Design/Terrain 5.3절). 모두 32
// bit float다.
namespace rocks::terrain_shader_math {

// HLSL round다: 가장 가까운 정수, 정확히 반이면 짝수 쪽(DXIL Round_ne).
inline float RoundHalfToEven(float value) noexcept {
    const float lower = math::Floor(value);
    const float fraction = value - lower;
    constexpr float Half = 0.5f;
    if (fraction > Half) {
        return lower + 1.0f;
    }

    if (fraction < Half) {
        return lower;
    }

    const float halfLower = lower * Half;
    return math::Floor(halfLower) == halfLower ? lower : lower + 1.0f;
}

// HLSL lerp(a, b, t) = a + t · (b − a)다.
inline float ShaderLerp(float a, float b, float t) noexcept {
    return a + t * (b - a);
}

} // namespace rocks::terrain_shader_math
