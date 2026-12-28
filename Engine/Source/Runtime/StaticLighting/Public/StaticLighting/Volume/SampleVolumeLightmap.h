#pragma once

#include <Core/Math/Vector3.h>
#include <StaticLighting/Volume/VolumeLightmapSample.h>
#include <StaticLighting/Volume/VolumeLightmapView.h>

namespace rocks {

// 월드 위치 position(cm)의 볼륨 라이트맵 값이다(Docs/Design/Renderer 30.6.10절 — UE
// VolumetricLightmapShared.ush ComputeVolumetricLightmapBrickTextureUVs와
// GetVolumetricLightmapSH3). 범위 안의 비율을 0–0.99로 자르고(범위 밖은 가장자리 값), 색인으로
// 벽돌을 찾아 벽돌 안에서 삼선형으로 거른 뒤 되돌린다. 렌더러 셰이더의 CPU 기준이다.
//
// view의 차원과 byte 수가 서로 맞고, 색인이 가리키는 벽돌이 atlas 안이며, 칸 수가 1 이상이어야
// 한다(LevelLightingData와 렌더러의 검사가 확인한다). 어기면 Fatal이다. 빈 skyBentNormal은 가림
// 없는 위쪽, 빈 directionalLightShadowing은 1이다.
//
// 사용 예:
//   const VolumeLightmapSample sample = SampleVolumeLightmap(view, Vec3d(100.0, 0.0, 50.0));
ROCKS_STATICLIGHTING_API VolumeLightmapSample SampleVolumeLightmap(const VolumeLightmapView& view,
                                                                   const Vec3d& position) noexcept;

} // namespace rocks
