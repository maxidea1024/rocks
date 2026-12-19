#pragma once

#include "BakeMaterialEvalCommon.h"

// Noise 이식(BakeMaterialNoise.cpp·BakeMaterialNoiseLut.cpp)이 함께 쓰는 float3·float4 식이다
// (Docs/Design/Ignis 14.9.2절 "라이브러리"). 원문 HLSL 식의 연산 순서를 그대로 둔다: 성분마다 따로
// 반올림하고, dot는 성분 순서대로 곱해 더하며(DXIL Dot3·Dot4), 축약하지 않는다(-ffp-contract=off).
namespace rocks::bake_material_noise {

struct NoiseFloat3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct NoiseFloat4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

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

// HLSL float → int(성분마다 — 14.9.2절 고정값: NaN 0, 범위 밖은 끝 값).
inline int32 ToInt(float value) noexcept {
    return static_cast<int32>(bake_material::EvalFloatToInteger(value, true));
}

} // namespace rocks::bake_material_noise
