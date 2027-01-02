// UI 픽셀 셰이더의 대상 공간 변환이다(Docs/Design/UiToolkit 53.8절 4항 — UE SlateElementPixelShader.usf
// GammaCorrect). 색 계산은 늘 선형 값으로 하고, 마지막에만 대상 공간으로 바꾼다.
//
// 순열:
// - UI_OUTPUT_GAMMA 1: 대상이 감마 공간(RGBA8Unorm)이다. rgb를 sRGB로 부호화해 쓰고 블렌드는 부호화된
//   값끼리 한다. 0이면 선형 값을 쓰고 장치가 부호화한다(RGBA8UnormSrgb).
// - UI_SOURCE: 읽는 텍스처다(C++ UiPictureSource와 같은 번호). 0은 선형 값을 주는 그림, 1은 부호화된
//   값을 담은 감마 렌더 타깃, 2는 R이 덮임률인 텍스처(rgb는 1), 3은 R만 있는 회색 그림(알파는 1)이다.
//
// 사용 예:
//   return UiOutputColor(color);   // straight 알파 색
#pragma once

#include "/Engine/Private/Color/TransferFunctions.rsh"

#ifndef UI_OUTPUT_GAMMA
#define UI_OUTPUT_GAMMA 0
#endif

#ifndef UI_SOURCE
#define UI_SOURCE 0
#endif

// 미리 곱한 알파로 나눌 때의 하한이다(8비트 알파 한 칸보다 작다 — 알파 0 픽셀은 rgb도 0이다).
static const float UiMinPremultipliedAlpha = 1.0e-4;

// 선형 straight 알파 색을 대상 값으로 바꾼다. 알파는 그대로다. 블렌드가 알파를 곱하므로 premultiplied
// 대상에서도 부호화가 알파 곱하기보다 먼저다.
float4 UiOutputColor(float4 color) {
#if UI_OUTPUT_GAMMA
    return float4(LinearToSrgb(color.rgb), color.a);
#else
    return color;
#endif
}

// straight 알파 텍스처 표본을 선형 색으로 바꾼다.
float4 UiSourceColor(float4 sampled) {
#if UI_SOURCE == 1
    return float4(SrgbToLinear(sampled.rgb), sampled.a);
#elif UI_SOURCE == 2
    return float4(1.0, 1.0, 1.0, sampled.r);
#elif UI_SOURCE == 3
    return float4(sampled.rrr, 1.0);
#else
    return sampled;
#endif
}

// premultiplied 표면 표본을 대상 공간의 premultiplied 값으로 바꾼다. 공간이 같으면 그대로다(UE NoGamma).
// 다르면 알파로 나눠 바꾼 뒤 다시 곱한다.
float4 UiRetainedColor(float4 sampled) {
#if UI_SOURCE == UI_OUTPUT_GAMMA
    return sampled;
#else
    const float3 straight = sampled.rgb / max(sampled.a, UiMinPremultipliedAlpha);
#if UI_OUTPUT_GAMMA
    return float4(LinearToSrgb(straight) * sampled.a, sampled.a);
#else
    return float4(SrgbToLinear(straight) * sampled.a, sampled.a);
#endif
#endif
}
