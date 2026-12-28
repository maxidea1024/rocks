#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks {

// 거른 볼륨 라이트맵 texel이다(Docs/Design/Renderer 30.6.10절 — 텍스처 표본이 주는 값). 저장 값을
// 먼저 거르고 뒤에 되돌리는 것이 UE와 같다(VolumetricLightmapShared.ush).
//
// - ambient: SH 상수 항(색 RGB)이다.
// - shCoefficients: VolumeLightmapTexel::shCoefficients와 같은 배치의 [0, 1] 값이다(r, g, b, a).
// - skyBentNormal: bent normal × 0.5 + 0.5다.
// - directionalLightShadowing: Stationary directional 광원 가림이다(1이면 빛).
struct VolumeLightmapFilteredTexel {
    Vec3 ambient;
    Vec4 shCoefficients[VolumeLightmapShLayerCount];
    Vec3 skyBentNormal;
    float directionalLightShadowing = 1.0f;
};

} // namespace rocks
