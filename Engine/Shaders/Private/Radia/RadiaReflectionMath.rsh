// Radia 반사의 식이다(Docs/Design/Renderer 37.5o절 5·6). 자원을 읽지 않는다.
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/ScalarMath.rsh"

// 잡음을 지우는 공간에서 밝기 1을 누르는 정도다(UE r.Lumen.Reflections.DenoiserTonemapRange 10의 역수).
static const float RadiaDenoiserScale = 0.1;
// 이 공간의 값이 되돌릴 수 있는 가장 밝은 값을 넘지 않게 한다.
static const float RadiaDenoiserMinWeight = 1.0e-3;

// 밝은 값을 눌러 잡음을 줄인 빛이다. 밝기가 10에 다가간다.
float3 ToRadiaDenoiser(float3 radiance) {
    return radiance / (1.0 + Luminance(radiance) * RadiaDenoiserScale);
}

float3 FromRadiaDenoiser(float3 encoded) {
    return encoded / max(1.0 - Luminance(encoded) * RadiaDenoiserScale, RadiaDenoiserMinWeight);
}

// 2 × 2픽셀 가운데 이번 프레임에 쏘는 자리다.
uint2 RadiaReflectionJitter(uint2 texel, uint frame) {
    const uint turn = ((texel.x & 1u) + (texel.y & 1u) * 2u + (frame & 3u)) & 3u;
    return uint2(turn >> 1u, 1u - (turn & 1u));
}

// 표본의 pdf가 맡는 입체각의 원뿔이다. 반각(라디안)을 낸다.
float RadiaConeAngleOfPdf(float pdf) {
    // acos(1 − x)와 같다. x가 아주 작아도 정밀하다. asin이 아니라 atan2를 쓴다: D3D의 asin 근사는 0 근처에서
    // 상대 오차가 2%를 넘는다.
    const float halfShare = 0.5 * min(1.0 / max(TwoPi * pdf, 1.0e-6), 1.0);
    return 2.0 * atan2(sqrt(halfShare), sqrt(1.0 - halfShare));
}

// 그 원뿔의 입체각(1 ÷ pdf)이다. 거울은 0이다.
float RadiaConeSolidAngle(float coneAngle) {
    const float sine = sin(0.5 * coneAngle);
    return 2.0 * TwoPi * sine * sine;
}

// 반사가 거울 방향을 따르는 정도다(Lagarde·de Rousiers, "Moving Frostbite to PBR", 2014).
float RadiaMirrorShare(float roughness) {
    const float smoothness = saturate(1.0 - roughness);
    return smoothness * (sqrt(smoothness) + roughness);
}

// GGX lobe의 에너지 3/4을 담는 반각이다(같은 글).
float RadiaLobeHalfAngle(float roughness) {
    return atan(roughness * roughness * 3.0);
}

// 이력이 센 수의 상한이다. 거울은 광선 하나로 충분하고 오래 쌓으면 끌린다.
float RadiaReflectionFrameLimit(float roughness, float limit, bool full) {
    return full ? lerp(min(limit, 2.0), limit, saturate(roughness / 0.05)) : limit;
}
