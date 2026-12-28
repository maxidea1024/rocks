// screen-space ray 추적의 step 잡음이다(Docs/Design/Renderer 34.2절 RS10b·RS10e — UE
// RandomInterleavedGradientNoise.ush InterleavedGradientNoise(uv, FrameId)). Deferred·Forward+ SSR
// (Lighting/ScreenSpaceRayCast.rsh)과 contact shadow(Deferred/ContactShadows.rsh)가 같이 쓴다. CPU 짝은
// Renderer/Private/ScreenRayNoise.h다.
#pragma once

// UE 프레임 이동(프레임마다 uv += FrameId × (47, 17) × 0.695 — Rocks 공용 Math/ScreenNoise.rsh의 프레임 식과
// 다르다)과 IGN 계수다.
static const float2 ScreenRayNoiseFrameStep = float2(47.0, 17.0) * 0.695;
static const float2 ScreenRayNoiseWeights = float2(0.06711056, 0.00583715);
static const float ScreenRayNoiseScale = 52.9829189;

// [0, 1) 잡음이다. uv는 SV_Position.xy 그대로(픽셀 중심), frame은 view 프레임 번호를 쓰는 쪽의 주기로 나눈 나머지다.
float ScreenRayInterleavedGradientNoise(float2 uv, uint frame) {
    uv += float(frame) * ScreenRayNoiseFrameStep;
    return frac(ScreenRayNoiseScale * frac(dot(uv, ScreenRayNoiseWeights)));
}
