#pragma once

#include <Core/Math/VolumeShape.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 볼륨 라이트맵 밀도 볼륨이다(Docs/Design/Ignis 14.8.2·14.8.3절). 형상은 장면 원점 기준이고 벽돌
// 세분 단계를 [allowedMipLevelMin, allowedMipLevelMax](0 ≤ min ≤ max ≤ 3)로 제한한다.
struct BakeDensityVolume {
    LightBakeKey key;
    VolumeShape shape;
    uint32 allowedMipLevelMin = 1;
    uint32 allowedMipLevelMax = 3;
};

// 밀도 볼륨 세분 단계의 상한이다(VolumeLightmapDensityVolumeComponent::MaxMipLevel과 같다).
inline constexpr uint32 BakeDensityVolumeMaxMipLevel = 3;

} // namespace rocks
