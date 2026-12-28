#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Float3Packed.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks {

// 볼륨 라이트맵 벽돌 texel 하나의 층 값이다(Docs/Design/Ignis 9.5·14.6.5절 — UE
// FIrradianceBrickData의 한 칸). 층 byte로 옮길 때 SH·하늘은 BGRA8(또는 RGBA8) 채널 순서로,
// ambient는 R11G11B10F 32 bit little-endian으로 쓴다.
//
// - ambient: SH 상수 항(색 RGB — UE AmbientVector FFloat3Packed).
// - shCoefficients: 색 채널 c마다 두 층(2c: 계수 1–4, 2c + 1: 계수 5–8)의 정규화 값 × 0.5 + 0.5.
//   채널은 셰이더가 읽는 순서(r, g, b, a)다.
// - skyBentNormal: bent normal × 0.5 + 0.5(a = 255).
// - directionalLightShadowing: Stationary directional 광원 가림 × 255.
struct VolumeLightmapTexel {
    friend constexpr bool operator==(const VolumeLightmapTexel&,
                                     const VolumeLightmapTexel&) noexcept = default;

    Float3Packed ambient;
    Color shCoefficients[VolumeLightmapShLayerCount];
    Color skyBentNormal;
    uint8 directionalLightShadowing = 0;
};

} // namespace rocks
