#pragma once

#include <StaticLighting/Volume/VolumeLightmapFilteredTexel.h>
#include <StaticLighting/Volume/VolumeLightmapSample.h>
#include <StaticLighting/Volume/VolumeLightmapTexel.h>

namespace rocks::ignis {

// 볼륨 라이트맵 표본 하나를 벽돌 texel로 바꾼다(Docs/Design/Ignis 9.5·14.6.5절 — UE
// FIrradianceBrickData::SetFromVolumeLightingSample, AdaptiveVolumetricLightmap.cpp:877–946).
//
// - ambient = Float3Packed(계수 0).
// - 색 채널 c마다 층 2c = (계수 1–4 × 정규화 배율 / max(계수 0의 c, 1e−4)) × 0.5 + 0.5, 층
//   2c + 1 = 계수 5–8의 같은 값, 채널마다 반올림(UE QuantizeRound — [0, 1]로 자르고 NaN은 0).
// - skyBentNormal = (bent normal, 1) × 0.5 + 0.5 반올림.
// - directionalLightShadowing = round(가림 × 255), [0, 255].
//
// 디코딩은 StaticLighting DecodeVolumeLightmapTexel이다. 실패하지 않는다.
ROCKS_IGNISCORE_API VolumeLightmapTexel
EncodeVolumeLightmapTexel(const VolumeLightmapSample& sample) noexcept;

// 저장된 texel을 거른 값을 다시 저장할 texel로 반올림한다. 고운 벽돌의 가장자리를 거친 이웃이
// 화면에 내는 값에 맞출 때 쓴다(14.18.7절 6). 실패하지 않는다.
ROCKS_IGNISCORE_API VolumeLightmapTexel
QuantizeVolumeLightmapTexel(const VolumeLightmapFilteredTexel& texel) noexcept;

} // namespace rocks::ignis
