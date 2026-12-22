// illuminance 노출 CS 둘(ExposureIlluminanceSetup.rsf·ExposureIlluminance.rsf)의 공용 식이다(Docs/Design/Renderer
// 51.4.6절 PP1f4 — UE PostProcessEyeAdaptation.usf IlluminanceRectToColorRect). CPU 참조는
// Renderer/ExposureIlluminance.h ExposureIlluminanceSceneTexel이다.
//
// 사용 예:
//   const int2 pixel = ExposureIlluminanceSceneTexel(int2(id.xy), illuminanceRect.zw, sceneRect);
#pragma once

// texel(illuminance 사각형 min 기준)이 읽는 장면 텍스처 texel이다. sceneRect = (view 사각형 min, 크기)다.
int2 ExposureIlluminanceSceneTexel(int2 texel, int2 rectSize, int4 sceneRect) {
    const float2 position = (float2(texel) + 0.5) * float2(sceneRect.zw) / float2(rectSize);
    return sceneRect.xy + min(int2(position), sceneRect.zw - 1);
}
