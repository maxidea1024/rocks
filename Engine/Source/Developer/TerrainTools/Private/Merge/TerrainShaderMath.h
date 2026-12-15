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

// unorm 8 bit의 최대 byte 값이다.
inline constexpr float UnormByteMax = 255.0f;

// unorm 8 bit texel 읽기다(byte / 255 — GPU 표본 값).
inline float ByteToUnorm(uint8 value) noexcept {
    return static_cast<float>(value) / UnormByteMax;
}

// unorm 8 bit render target 쓰기다(D3D float → UNORM: floor(clamp(v, 0, 1) · 255 + 0.5)). 병합
// weight·법선과 mip이 모두 이 식으로 쓴다.
inline uint8 UnormToByte(float value) noexcept {
    constexpr float RoundingOffset = 0.5f;
    const float clamped = math::Clamp(value, 0.0f, 1.0f);
    return static_cast<uint8>(math::Floor(clamped * UnormByteMax + RoundingOffset));
}

} // namespace rocks::terrain_shader_math
