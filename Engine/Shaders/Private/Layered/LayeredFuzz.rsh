// fuzz(천의 잔털) 반응이다(Docs/Design/LayeredSurface 8.7절 — UE SubstrateEvaluation.ush의 cloth 층). 분포는 Charlie,
// 가시성은 Neubelt다. 방향 알베도 표가 없으므로 수치 적분한 값에 맞춘 식을 쓴다(LSD19).
#pragma once

#include "/Engine/Private/Math/ScalarMath.rsh"

static const float LayeredMinimumFuzzRoughness = 0.15;

// D·V다. 두 식 모두 거칠기 0.15 아래에서는 맞지 않으므로 자른다.
float LayeredFuzzLobe(float roughness, float NoH, float NoV, float NoL) {
    const float inverse = 1.0 / max(roughness, LayeredMinimumFuzzRoughness);
    const float sinSquared = max(1.0 - NoH * NoH, 1.0e-6);
    const float distribution = (2.0 + inverse) * exp(log(sinSquared) * (inverse * 0.5)) / (2.0 * Pi);
    return distribution / max(4.0 * (NoL + NoV - NoL * NoV), 1.0e-4);
}

// LayeredFuzzLobe를 cos 가중으로 적분한 반사율이다. 거칠기 0.15–1, NoV 0.02–1에서 최대 오차 0.052, 평균 0.0053이다.
float LayeredFuzzAlbedo(float roughness, float NoV) {
    const float r = clamp(roughness, LayeredMinimumFuzzRoughness, 1.0);
    const float x = saturate(NoV);
    const float constant = 0.2435 + r * (-1.667 + r * (1.0446 - 0.079 * r));
    const float linearTerm = -4.4241 + r * (5.2967 - 3.3557 * r);
    const float squareTerm = 1.6517 + 0.9094 * r;
    return saturate(exp(constant + x * (linearTerm + x * (squareTerm - 1.6881 * x))));
}

// fuzz가 아래층에 남기는 빛의 비율이다.
float LayeredFuzzTransmission(float roughness, float amount, float NoV) {
    return 1.0 - amount * LayeredFuzzAlbedo(roughness, NoV);
}
