// TSR 깜박임 이력의 해석이다(Docs/Design/Renderer 54.2절 5항). 판정 pass(SuperResolutionMeasureFlicker)와
// 가시화(SuperResolutionVisualize)가 같은 값을 본다.
//
// 이력 한 화소(RGBA8Unorm): x 휘도의 제곱근, y 기울기([−1, 1]), z 뒤집힌 기울기의 합, w 뒤집힌 횟수 ÷ 한도.
#pragma once

#include "/Engine/Private/PostProcess/SuperResolution/SuperResolutionCommon.rsh"

// 한 프레임에 섞는 가장 작은 몫과 이력에 남는 몫이다(UE MinBlendFinal — C++ SuperResolutionMinBlend).
static const float FlickerMinBlend = 0.05;
static const float FlickerDecay = 1.0 - 0.05;
// 기울기 이력 8 bit의 한 눈금과 세는 횟수의 한도다.
static const float FlickerGradientStep = 1.0 / 127.0;
static const float FlickerMaxCount = 20.0;

// 휘도(luma — 반투명을 그리기 전)를 잰 뒤 반투명이 바꾼 만큼이다. 이만큼은 깜박임이 아니다.
float SuperResolutionFlickerCovered(float luma, float4 opaque, float4 translucency) {
    const float sceneLuma = SuperResolutionMeasureLuma(opaque.rgb);
    float covered = max(abs(luma - sceneLuma) - 0.5 / 255.0, 0.0);
    if (SuperResolutionHas(SUPER_RESOLUTION_FLAG_TRANSLUCENCY)) {
        const float composedLuma = SuperResolutionMeasureLuma(SuperResolutionCompose(opaque, translucency).rgb);
        covered = max(covered, max(abs(composedLuma - sceneLuma), saturate(1.0 - translucency.a)));
    }

    return covered;
}

// 뒤집힌 횟수가 깜박임으로 볼 만큼 쌓였는가([0, 1])다. inverseThreshold는 tsrFlicker.y다.
float SuperResolutionFlickerCounted(float count, float inverseThreshold) {
    return saturate(count * inverseThreshold - 0.5);
}

// 깜박임의 진폭이다. 횟수마다 눈금의 오차가 더해진다.
float SuperResolutionFlickerSize(float variation, float count) {
    return abs(variation) * SuperResolutionSafeRcp(count) + count * FlickerGradientStep;
}
