#pragma once

#include <StaticLighting/Volume/VolumeLightmapFilteredTexel.h>
#include <StaticLighting/Volume/VolumeLightmapSample.h>
#include <StaticLighting/Volume/VolumeLightmapTexel.h>

namespace rocks {

// SH 계수 coefficient(1–8)의 층 정규화 배율이다(UE FIrradianceBrickData::
// SetFromVolumeLightingSample의 CoefficientNormalizationScale0·1 — 예: 계수 1은 0.282095 /
// 0.488603). 인코딩(IgnisCore)이 쓴다. 계수 0이나 범위 밖이면 1이다.
ROCKS_STATICLIGHTING_API float VolumeLightmapShNormalizationScale(uint32 coefficient) noexcept;

// SH 계수 coefficient(1–8)의 역정규화 배율이다(UE VolumetricLightmapShared.ush
// SHDenormalizationScales0·1 — 예: 계수 1은 0.488603 / 0.282095). 디코딩이 쓴다. 계수 0이나 범위
// 밖이면 1이다.
ROCKS_STATICLIGHTING_API float VolumeLightmapShDenormalizationScale(uint32 coefficient) noexcept;

// 볼륨 라이트맵 texel을 표본 값으로 되돌린다(Docs/Design/Ignis 14.6.5절 — UE
// VolumetricLightmapShared.ush GetVolumetricLightmapSH3·SkyBentNormal·DirectionalLightShadowing).
// 계수 0 = ambient, 계수 k(1–8) = (층 texel × 2 − 1) × ambient × 역정규화 배율이다. 층 byte는
// byte / 255로 읽는다. 순수 함수이고 실패하지 않는다.
// 예: const VolumeLightmapSample sample = DecodeVolumeLightmapTexel(texel);
ROCKS_STATICLIGHTING_API VolumeLightmapSample
DecodeVolumeLightmapTexel(const VolumeLightmapTexel& texel) noexcept;

// 거른 texel을 표본 값으로 되돌린다(식은 위와 같다). 삼선형으로 거른 값을 받을 때 쓴다.
// 예: const VolumeLightmapSample sample = DecodeVolumeLightmapTexel(filtered);
ROCKS_STATICLIGHTING_API VolumeLightmapSample
DecodeVolumeLightmapTexel(const VolumeLightmapFilteredTexel& texel) noexcept;

} // namespace rocks
