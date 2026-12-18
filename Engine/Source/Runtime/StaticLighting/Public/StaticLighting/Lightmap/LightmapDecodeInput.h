#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks {

// 라이트맵 texel 하나의 디코딩 입력이다(Docs/Design/Ignis 14.6.5절 — UE LightmapCommon.ush
// GetLightMapColorHQ·LQ의 입력).
//
// - coefficient0·coefficient1: atlas 위 절반(색)·아래 절반(방향) texel. 채널은 셰이더가 읽는
//   순서(r, g, b, a)이고 값은 byte / 255로 읽는다(BGRA8 메모리 순서는 상관없다).
// - scale·add: 고른 쌍(HQ 0·1 또는 LQ 2·3)의 양자화 되돌리기(UE LightMapScale[2]·
//   LightMapAdd[2] — NormalizeLightmapScaleAdd를 거친 값).
// - worldNormal: 단위 법선(World 공간).
// - directional: 방향성 사용(UE USE_LM_DIRECTIONALITY — 거짓이면 방향성 상수 0.6).
// - evaluateBackface: 뒷면(subsurface) 조도도 계산한다(UE bEvaluateBackface).
struct LightmapDecodeInput {
    Color coefficient0;
    Color coefficient1;
    Vec4 scale[LightmapCoefficientPairSize];
    Vec4 add[LightmapCoefficientPairSize];
    Vec3 worldNormal = Vec3(0.0f, 0.0f, 1.0f);
    bool directional = true;
    bool evaluateBackface = false;
};

} // namespace rocks
