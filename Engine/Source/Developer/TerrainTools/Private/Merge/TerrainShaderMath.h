#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

// 병합 셰이더(HLSL)의 산술을 CPU에서 같은 순서로 하는 도우미다(Docs/Design/Terrain 5.3절). 모두 32
// bit float다.
namespace rocks::terrain_shader_math {

// 크기가 이 값(2²³) 이상인 float는 이미 정수다.
inline constexpr float FloatIntegerThreshold = 8388608.0f;

// HLSL round다: 가장 가까운 정수, 정확히 반이면 짝수 쪽(DXIL Round_ne). 크기가 2²³보다 작으면 2²³을
// 더했다 빼서 IEEE 기본 반올림(가장 가까운 짝수)으로 소수 부분을 버린다(floor 호출 없이 — 기준
// x86-64 빌드에서 floorf는 라이브러리 호출이다, Terrain 12.5절 측정). 부호는 되살린다(−0.4 → −0).
// NaN·무한·2²³ 이상은 그대로다.
inline float RoundHalfToEven(float value) noexcept {
    const float magnitude = math::Abs(value);
    if (!(magnitude < FloatIntegerThreshold)) {
        return value;
    }

    const float rounded = (magnitude + FloatIntegerThreshold) - FloatIntegerThreshold;
    return math::CopySign(rounded, value);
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
// weight·법선과 mip이 모두 이 식으로 쓴다. 0.5 – 255.5의 음 아닌 값이라 정수 변환(0 쪽 자르기)이
// floor와 같다.
inline uint8 UnormToByte(float value) noexcept {
    constexpr float RoundingOffset = 0.5f;
    const float clamped = math::Clamp(value, 0.0f, 1.0f);
    return static_cast<uint8>(clamped * UnormByteMax + RoundingOffset);
}

} // namespace rocks::terrain_shader_math
