// 화면에서 찾은 수평선 두 각으로 열린 비율과 열린 쪽의 평균 방향을 구한다(Docs/Design/Renderer 37.5n절 7.1, UE
// LumenScreenSpaceBentNormal.usf HorizonSearch의 해석식). 자원을 쓰지 않는다.
//
// 각은 모두 시선(표면에서 카메라 쪽)에서 잰 라디안이고, 보는 평면 안에서 살피는 방향 쪽이 +다. normalAngle은 그 평면에
// 내린 법선의 각이다. low는 − 쪽, high는 + 쪽의 수평선이다. 가려지지 않으면 normalAngle ∓ π/2다.
#pragma once

#include "/Engine/Private/Math/MathConstants.rsh"

// 절반 해상도의 texel이 보는 픽셀(2 × 2 안의 자리)이다. 네 프레임에 네 자리를 모두 돈다.
uint2 RadiaOcclusionJitter(uint2 texel, uint sequence) {
    const uint turn = ((texel.x & 1u) + (texel.y & 1u) * 2u + sequence) & 3u;
    return uint2(turn >> 1u, 1u - (turn & 1u));
}

// 시선에서 horizon까지의 cos(θ − normalAngle) · |sin θ|의 적분이다.
float RadiaHorizonArc(float horizon, float normalAngle) {
    return (cos(normalAngle) + 2.0 * horizon * sin(normalAngle) - cos(2.0 * horizon - normalAngle)) * 0.25;
}

// 다 열렸을 때 1인 비율은 이 값을 RadiaOpenArcs로 나눈 것이다.
float RadiaHorizonArcs(float low, float high, float normalAngle) {
    return RadiaHorizonArc(low, normalAngle) + RadiaHorizonArc(high, normalAngle);
}

float RadiaOpenArcs(float normalAngle) {
    return normalAngle * sin(normalAngle) + cos(normalAngle);
}

// 같은 무게로 모은 방향이다: x는 살피는 방향, y는 시선 쪽이다. 길이는 1이 아니다.
float2 RadiaHorizonDirection(float low, float high, float normalAngle) {
    const float n = normalAngle;
    const float along = 6.0 * (sin(low - n) + sin(high - n)) - sin(3.0 * low - n) - sin(3.0 * high - n) +
                        16.0 * sin(n) - 3.0 * (sin(low + n) + sin(high + n));
    const float toward =
        8.0 * cos(n) - cos(3.0 * low - n) - cos(3.0 * high - n) - 3.0 * (cos(low + n) + cos(high + n));
    return float2(along, toward) / 12.0;
}
