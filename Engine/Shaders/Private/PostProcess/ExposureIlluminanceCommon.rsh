// illuminance 노출 CS 둘(ExposureIlluminanceSetup.rsf·ExposureIlluminance.rsf)의 공용 식이다(Docs/Design/Renderer
// 51.4.6절 PP1f4 — UE PostProcessEyeAdaptation.usf IlluminanceRectToColorRect). CPU 참조는
// Renderer/ExposureIlluminance.h ExposureIlluminanceSceneTexel이다.
//
// 사용 예:
//   const int2 pixel = ExposureIlluminanceSceneTexel(int2(id.xy), illuminanceRect.zw, sceneRect);
#pragma once

// texel(illuminance 사각형 min 기준)이 읽는 장면 텍스처 texel이다. sceneRect = (view 사각형 min, 크기)다.
int2 ExposureIlluminanceSceneTexel(int2 texel, int2 rectSize, int4 sceneRect) {
    // (texel + 0.5) × 장면 ÷ 사각형을 정수로 낸다 — 반해상도처럼 정수에 맞아떨어지는 값이 나눗셈 반올림에 흔들리지
    // 않는다.
    const uint2 position = (2u * uint2(texel) + 1u) * uint2(sceneRect.zw) / (2u * uint2(rectSize));
    return sceneRect.xy + min(int2(position), sceneRect.zw - 1);
}
