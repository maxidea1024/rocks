// 거칠기와 lobe 분산의 변환이다(Belcour 2018 식 6 — UE SubstrateStatisticalOperators.ush). 분산은 층과 표면을
// 지날 때 더해지므로 겹친 거칠기를 합칠 때 쓴다. CPU 참조는 Renderer/RoughRefraction.h다.
#pragma once

#include "/Engine/Private/Math/ScalarMath.rsh"

static const float LobeVarianceExponent = 1.1;
// 거칠기 1의 분산은 무한대다.
static const float LobeVarianceMaximumRoughness = 0.999;

float LobeRoughnessToVariance(float roughness) {
    const float spread = PowPositive(clamp(roughness, 0.0, LobeVarianceMaximumRoughness), LobeVarianceExponent);
    return spread / (1.0 - spread);
}

float LobeVarianceToRoughness(float variance) {
    return PowPositive(variance / (1.0 + variance), 1.0 / LobeVarianceExponent);
}
