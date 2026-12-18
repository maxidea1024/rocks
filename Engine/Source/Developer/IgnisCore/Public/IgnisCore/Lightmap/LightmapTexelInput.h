#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Lightmap/GatheredLightmapSample.h>

namespace rocks::ignis {

// 라이트맵 texel 하나의 누적 결과다(Docs/Design/Ignis 9.1·9.4절 — UE Lightmass
// FGatheredLightMapSample).
//
// - highQuality·lowQuality: HQ(Stationary sky light 제외)·LQ(포함) 누적 값.
// - skyOcclusion: HQ 하늘 bent normal(길이 = 보이는 하늘 비율).
// - aoMaterialMask: AO material mask(IG11 — 지금은 저장만 한다).
// - mapped: 이 texel이 표면에 덮였는지다(UE bIsMapped).
struct LightmapTexelInput {
    GatheredLightmapSample highQuality;
    GatheredLightmapSample lowQuality;
    Vec3 skyOcclusion;
    float aoMaterialMask = 0.0f;
    bool mapped = false;
};

} // namespace rocks::ignis
