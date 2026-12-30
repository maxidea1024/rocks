// 거친 굴절 공용 식이다(Docs/Design/Renderer 53.10절 FU10, CPU 참조 Renderer/RoughRefraction.h).
#pragma once

#include "/Engine/Private/Math/LobeVariance.rsh"

// R16Float에 담는 거리(m)의 상한이다. 하늘과 굴절 표면이 없는 화소의 값이다.
static const float RoughRefractionMaximumDistance = 65504.0;
static const float RoughRefractionCentimeterToMeter = 0.01;
// 밉 k의 흐림은 원래 해상도에서 표준편차 2 x 2^k px다.
static const float RoughRefractionMipDeviation = 2.0;
// 가까운 물체가 흐려진 자리에서 거리가 갑자기 커지지 않게 같이 읽는 밉이다.
static const float RoughRefractionDistanceMip = 4.0;

// 장면 거리(m)에서 픽셀 하나의 반경(cm)이다(CPU 참조 RoughRefractionPixelRadius). halfExtent는 원근 view면 화각 반의
// tan ÷ 화면 크기, 직교 view면 화면 반의 크기(cm) ÷ 화면 크기다. 직교 투영은 거리와 상관없다.
float RoughRefractionPixelRadiusAt(float sceneDistance, float2 halfExtent, bool orthographic) {
    const float scale = orthographic ? 1.0 : sceneDistance / RoughRefractionCentimeterToMeter;
    return scale * min(abs(halfExtent.x), abs(halfExtent.y));
}

// 표면에서 1 cm 뒤에 맺히는 lobe의 표준편차(cm)다(UE GetVarianceFromRoughness의 제곱근).
float RoughRefractionDeviation(float roughness) {
    const float variance =
        roughness * (-0.000332564 + roughness * (-0.0168059 + roughness * (0.115569 - 0.0526336 * roughness)));
    return sqrt(saturate(variance));
}
