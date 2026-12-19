#pragma once

#include "BakeMaterialEvalCommon.h"
#include "BakeMaterialNoiseFloat3.h"
#include "BakeMaterialNoiseFloat4.h"

// Noise 이식(BakeMaterialNoise.cpp·BakeMaterialNoiseLut.cpp)이 함께 쓰는 float3·float4 식·상수다
// (Docs/Design/Ignis 14.9.2절 "라이브러리"). 원문 HLSL 식의 연산 순서를 그대로 둔다: 성분마다 따로
// 반올림하고, dot는 성분 순서대로 곱해 더하며(DXIL Dot3·Dot4), 축약하지 않는다(-ffp-contract=off).
namespace rocks::bake_material_noise {

// 반 칸이다(원문 0.5 리터럴 — texel·칸 가운데, 반올림, [−1, 1] ↔ [0, 1]).
inline constexpr float NoiseHalf = 0.5f;
// [0, 1] → [−1, 1] 식(x × 2 − 1)의 곱이다.
inline constexpr float NoiseSignedScale = 2.0f;
// PerlinRamp 6t⁵ − 15t⁴ + 10t³의 계수다(MaterialNoise.rsh:56–59).
inline constexpr float PerlinRampFifth = 6.0f;
inline constexpr float PerlinRampFourth = 15.0f;
inline constexpr float PerlinRampThird = 10.0f;

inline NoiseFloat3 Splat3(float value) noexcept {
    return {value, value, value};
}

inline NoiseFloat3 operator+(NoiseFloat3 a, NoiseFloat3 b) noexcept {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline NoiseFloat3 operator-(NoiseFloat3 a, NoiseFloat3 b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline NoiseFloat3 operator*(NoiseFloat3 a, NoiseFloat3 b) noexcept {
    return {a.x * b.x, a.y * b.y, a.z * b.z};
}

inline NoiseFloat3 operator/(NoiseFloat3 a, NoiseFloat3 b) noexcept {
    return {a.x / b.x, a.y / b.y, a.z / b.z};
}

inline NoiseFloat3 operator+(NoiseFloat3 a, float b) noexcept {
    return a + Splat3(b);
}

inline NoiseFloat3 operator-(NoiseFloat3 a, float b) noexcept {
    return a - Splat3(b);
}

inline NoiseFloat3 operator*(NoiseFloat3 a, float b) noexcept {
    return a * Splat3(b);
}

inline NoiseFloat3 operator*(float a, NoiseFloat3 b) noexcept {
    return Splat3(a) * b;
}

inline NoiseFloat3 operator/(NoiseFloat3 a, float b) noexcept {
    return a / Splat3(b);
}

// HLSL dot(float3) — DXIL Dot3.
inline float Dot(NoiseFloat3 a, NoiseFloat3 b) noexcept {
    float sum = a.x * b.x;
    sum = sum + a.y * b.y;
    return sum + a.z * b.z;
}

// HLSL dot(float4) — DXIL Dot4.
inline float Dot(NoiseFloat4 a, NoiseFloat4 b) noexcept {
    float sum = a.x * b.x;
    sum = sum + a.y * b.y;
    sum = sum + a.z * b.z;
    return sum + a.w * b.w;
}

inline NoiseFloat3 Floor(NoiseFloat3 v) noexcept {
    return {bake_material::EvalFloor(v.x), bake_material::EvalFloor(v.y),
            bake_material::EvalFloor(v.z)};
}

inline NoiseFloat3 Frac(NoiseFloat3 v) noexcept {
    return {bake_material::EvalFrac(v.x), bake_material::EvalFrac(v.y),
            bake_material::EvalFrac(v.z)};
}

// HLSL normalize(float3) — DXC TranslateNormalize: v × rsqrt(dot(v, v)).
inline NoiseFloat3 Normalize(NoiseFloat3 v) noexcept {
    return v * bake_material::EvalRsqrt(Dot(v, v));
}

// [0, 1] 값을 [−1, 1]로 편다(원문 x * 2 - 1 — 곱한 뒤 뺀다).
inline float ToSigned(float value) noexcept {
    return value * NoiseSignedScale - 1.0f;
}

inline NoiseFloat3 ToSigned(NoiseFloat3 value) noexcept {
    return value * NoiseSignedScale - 1.0f;
}

// [−1, 1] 값을 [0, 1]로 접는다(원문 x * 0.5 + 0.5).
inline float ToUnsigned(float value) noexcept {
    return value * NoiseHalf + NoiseHalf;
}

// :56–59 UE PerlinRamp(w 성분은 결과에 쓰지 않는다).
inline float PerlinRamp(float t) noexcept {
    return t * t * t * (t * (t * PerlinRampFifth - PerlinRampFourth) + PerlinRampThird);
}

inline NoiseFloat3 PerlinRamp(NoiseFloat3 t) noexcept {
    return {PerlinRamp(t.x), PerlinRamp(t.y), PerlinRamp(t.z)};
}

// HLSL float → int(성분마다 — 14.9.2절 고정값: NaN 0, 범위 밖은 끝 값).
inline int32 ToInt(float value) noexcept {
    return static_cast<int32>(bake_material::EvalFloatToInteger(value, true));
}

} // namespace rocks::bake_material_noise
