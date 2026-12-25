// 가는 물체 판정의 순수 함수다(Docs/Design/Renderer 54.5절 — UE 5.8 TSRThinGeometryCommon.ush·
// TSRDetectThinGeometry.usf·TSRWeightRelaxation.usf): 결과 텍스처의 부호화, 선 찾기, 덮임 비율이 앞 프레임과 같은
// 분포인지의 검정, 비율 → 이력을 풀어 주는 정도. 상수를 읽지 않아서 셰이더 probe가 그대로 쓴다.
//
// 사용 예:
//   const SuperResolutionCoverage previous = SuperResolutionDecodeCoverage(stored);
//   const float relaxation = SuperResolutionRelaxation(coverage);
//   target[pixel] = SuperResolutionEncodeThin(relaxation, true);
#pragma once

// 이번 프레임이 덮임 이력에 섞이는 몫이다.
static const float SuperResolutionCoverageBlend = 0.1;
// t 검정의 문턱(p = 0.05의 2.306 × 이웃 아홉)이다.
static const float SuperResolutionCoverageLimit = 20.754;
static const float SuperResolutionThinSteps = 127.0;
static const float SuperResolutionCoverageSteps = 63.0;
// 이보다 큰 덮임이 있는 화소만 풀어 준다.
static const float SuperResolutionMinCoverage = 0.99 / 127.0;
// 반투명이 화면 밝기의 이 몫을 넘으면 풀지 않는다.
static const float SuperResolutionTranslucencyLimit = 0.6;

// ---- 부호화 ----

// 이력을 풀어 주는 정도 7 bit와 "덮임 이력에서 나왔다" bit다(R8Unorm). 0에 가까운 값은 0이 된다.
float SuperResolutionEncodeThin(float weight, bool cluster) {
    const uint steps = uint(floor(saturate(weight) * SuperResolutionThinSteps));
    return float((steps << 1u) | (cluster ? 1u : 0u)) / 255.0;
}

// 한 눈금은 0으로 본다.
float SuperResolutionDecodeThin(float stored) {
    const uint steps = uint(round(stored * 255.0)) >> 1u;
    return steps > 1u ? float(steps) / SuperResolutionThinSteps : 0.0;
}

// 덮임 이력이다. line은 밝기 선을 본 적이 있는가, translucent는 앞 프레임에 반투명이 가렸는가(0·1)다.
struct SuperResolutionCoverage {
    float coverage;
    float lineSeen;
    float translucent;
};

// random([0, 1))으로 눈금을 고른다. 여러 프레임에 섞어도 한쪽으로 밀리지 않는다.
float SuperResolutionEncodeCoverage(SuperResolutionCoverage value, float random) {
    const float steps = clamp(floor(saturate(value.coverage) * SuperResolutionCoverageSteps + random), 0.0,
                              SuperResolutionCoverageSteps);
    const uint bits = (uint(steps) << 2u) | (value.translucent > 0.0 ? 2u : 0u) | (value.lineSeen > 0.0 ? 1u : 0u);
    return float(bits) / 255.0;
}

SuperResolutionCoverage SuperResolutionDecodeCoverage(float stored) {
    const uint bits = uint(round(stored * 255.0));
    SuperResolutionCoverage value;
    value.coverage = float(bits >> 2u) / SuperResolutionCoverageSteps;
    value.lineSeen = float(bits & 1u);
    value.translucent = float((bits >> 1u) & 1u);
    return value;
}

// ---- 선 ----

// 양옆보다 문턱 넘게 큰 쪽의 수(0–2)다. 두 값(깊이, 밝기)을 함께 본다.
float2 SuperResolutionLineSides(float2 center, float2 first, float2 second, float2 threshold) {
    return float2(center - first > threshold) + float2(center - second > threshold);
}

// 선을 따라 이어진 두 이웃의 LineSides로 구한 선의 정도([0, 1])다. 가운데가 양쪽 모두 커야 하고, 이웃 한 쪽까지는
// 한 면이 막혀도 된다.
float2 SuperResolutionLineAmount(float2 own, float2 before, float2 after) {
    return saturate(((before + after) * saturate(own - 1.0) - 2.0) * 0.5);
}

// ---- 덮임 이력 ----

// 앞 덮임(historySum)과 이번 덮임(currentSum)의 3 × 3 합이 얼마나 어긋났는가다. varianceSum은 h(1 − h)의 합이다.
// 이번이 더 많이 덮으면 0이다(새로 나타난 물체는 바로 받는다).
float SuperResolutionCoverageDistance(float historySum, float currentSum, float varianceSum) {
    const float missing = max(historySum - currentSum, 0.0);
    const float share = SuperResolutionCoverageBlend / (2.0 - SuperResolutionCoverageBlend);
    return missing / (sqrt(max(varianceSum, 0.0) + 1.0e-6) * sqrt(share * 72.0));
}

// 덮임 비율이 반에 가까울수록 이력을 더 풀어 준다. 0.47·0.53에서 1이다.
float SuperResolutionRelaxation(float coverage) {
    const float away = abs(coverage - 0.5) + 0.02;
    return away * exp(-20.0 * away) * (10.0 / 0.184);
}

// ---- 반투명 ----

// 반투명이 화면 밝기에서 차지하는 몫이다. 밝기는 guide 공간이다.
float SuperResolutionTranslucencyShare(float translucentLuma, float opaqueLuma, float transmittance) {
    return translucentLuma / (translucentLuma + opaqueLuma * transmittance + 0.0005);
}

// 반투명 몫에 따라 풀어 주는 정도에 곱하는 값이다. 선에는 반투명이 대부분일 때만 건다.
float SuperResolutionTranslucencyKeep(float share, bool cluster) {
    const float left = max(SuperResolutionTranslucencyLimit - share, 0.0);
    const float keep = min(left * left * 3.33, 1.0);
    return cluster || share > SuperResolutionTranslucencyLimit ? keep : 1.0;
}
