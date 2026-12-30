#pragma once

#include <Core/Math/Vector3.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis {

// 양자화 전 라이트맵 texel 값이다(Docs/Design/Ignis 9.1절 — UE Lightmass FLightSample).
//
// - coefficients: 계수 넷(HQ 0 색·1 방향, LQ 2 색·3 방향). 방향 계수는 상수 항 0.282095를 뺀
//   (x, y, z)다.
// - skyOcclusion·aoMaterialMask·mapped: LightmapTexelInput에서 그대로 옮긴 값.
struct LightmapTexelValue {
    Vec3 coefficients[LightmapCoefficientCount];
    Vec3 skyOcclusion;
    float aoMaterialMask = 0.0f;
    bool mapped = false;
};

} // namespace rocks::ignis
