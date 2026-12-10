#pragma once

// GPU 셰이더 내장 함수의 CPU 참조다(Renderer CPU 참조·인코딩이 셰이더와 같은 값을 내도록 — GBuffer
// 인코딩, 화면 AO). math::Clamp와 달리 NaN을 HLSL처럼 다룬다.
namespace rocks::render::detail {

// HLSL saturate다. NaN은 0이다(DXIL·SPIR-V saturate·clamp는 fmax → fmin이다).
inline float HlslSaturate(float value) noexcept {
    return value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
}

// HLSL clamp(value, low, high)다(low ≤ high). NaN은 low다(fmax(NaN, low) = low).
inline float HlslClamp(float value, float low, float high) noexcept {
    return value > low ? (value < high ? value : high) : low;
}

} // namespace rocks::render::detail
