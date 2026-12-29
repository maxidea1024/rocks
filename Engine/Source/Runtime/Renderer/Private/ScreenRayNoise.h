#pragma once

#include <Base/Types.h>
#include <Platform/PlatformMath.h>

// screen-space ray 추적 step 잡음의 CPU 참조다(셰이더 Lighting/ScreenRayNoise.rsh — UE
// RandomInterleavedGradientNoise.ush InterleavedGradientNoise(uv, FrameId)). SSR·contact shadow CPU
// 참조가 같이 쓴다. float 연산 순서를 셰이더와 같게 둔다.
namespace rocks::render::detail {

// UE 프레임 이동(프레임마다 uv += FrameId × (47, 17) × 0.695)과 IGN 계수다.
inline constexpr float ScreenRayNoiseFrameStep[2] = {47.0f * 0.695f, 17.0f * 0.695f};
inline constexpr float ScreenRayNoiseWeights[2] = {0.06711056f, 0.00583715f};
inline constexpr float ScreenRayNoiseScale = 52.9829189f;

// [0, 1) 잡음이다. x·y는 픽셀 중심 좌표(SV_Position.xy), frame은 view 프레임 번호를 쓰는 쪽의
// 주기로 나눈 나머지다.
inline float ScreenRayInterleavedGradientNoise(float x, float y, uint32 frame) noexcept {
    x += static_cast<float>(frame) * ScreenRayNoiseFrameStep[0];
    y += static_cast<float>(frame) * ScreenRayNoiseFrameStep[1];
    const float inner = x * ScreenRayNoiseWeights[0] + y * ScreenRayNoiseWeights[1];
    const float fracInner = inner - platform::PlatformMath::Floor(inner);
    const float outer = ScreenRayNoiseScale * fracInner;
    return outer - platform::PlatformMath::Floor(outer);
}

} // namespace rocks::render::detail
