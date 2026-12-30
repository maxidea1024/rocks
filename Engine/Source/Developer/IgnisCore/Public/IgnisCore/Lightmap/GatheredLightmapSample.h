#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// SH L1 계수 수다(상수 하나, 방향 셋).
inline constexpr uint32 GatheredLightmapShCoefficientCount = 4;

// 라이트맵 texel 하나의 HQ 또는 LQ 누적 값이다(Docs/Design/Ignis 7.6·9.1절 — UE Lightmass
// FGatheredLightSample의 SHVector·SHCorrection·IncidentLighting).
//
// - sh: RGB SH L1 입사 휘도, 계수 i마다 (R, G, B)(UE SHVector.R·G·B.V[i]).
// - shCorrection: 법선으로 표본한 SH 값(UE SHCorrection).
// - incidentLighting: 법선 방향 입사 조도(UE IncidentLighting).
struct GatheredLightmapSample {
    Vec3 sh[GatheredLightmapShCoefficientCount];
    float shCorrection = 0.0f;
    Vec3 incidentLighting;
};

} // namespace rocks::ignis
