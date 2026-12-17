#pragma once

#include <Core/Math/Vector3.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks {

// 볼륨 라이트맵 표본 하나의 값이다(Docs/Design/Ignis 9.5·14.6.5절 — UE FVolumeLightingSample의
// HighQualityCoefficients·SkyBentNormal·DirectionalLightShadowing).
//
// - shCoefficients: 3 band SH 조도 계수 9개, 계수마다 (R, G, B)(UE FThreeBandSHVectorRGB의 R·G·B
//   V[i]).
// - skyBentNormal: Stationary sky light bent normal(길이 = 보이는 하늘 비율).
// - directionalLightShadowing: Stationary directional 광원 가림(1이면 빛).
struct VolumeLightmapSample {
    Vec3 shCoefficients[VolumeLightmapShCoefficientCount];
    Vec3 skyBentNormal;
    float directionalLightShadowing = 1.0f;
};

} // namespace rocks
