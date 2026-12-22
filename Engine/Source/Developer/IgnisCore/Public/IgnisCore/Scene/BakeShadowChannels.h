#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks {

// 채널을 받을 광원인지다: Stationary이고 usesShadowChannel이 참이다(Docs/Design/Ignis 14.11.2절).
ROCKS_IGNISCORE_API bool IsShadowChannelCandidate(const BakeLight& light) noexcept;

// 두 광원의 영향 범위가 겹치는지다. 서로의 경계 구를 비출 때만 참이다(UE LightComponent.cpp
// ReassignStationaryLightChannels). directional은 모든 광원과 겹친다. 순서를 바꿔도 같다.
ROCKS_IGNISCORE_API bool DoBakeLightsOverlap(const BakeLight& left,
                                             const BakeLight& right) noexcept;

// Stationary 광원에 정적 그림자 채널(0–3)을 준다(Docs/Design/Ignis 9.3·14.11.2절). 결과는
// scene.lights와 길이·번호가 같고, 후보가 아니거나 채널이 모자란 광원은 NoShadowMapChannel
// (StaticLighting/Lightmap/LightmapConstants.h)이다.
// 겹치는 두 광원은 같은 채널을 받지 않는다. 같은 lights면 어느 머신에서나 같은 결과다.
//
// 예:
//   auto channels = AssignShadowChannels(scene, allocator);
//   if (channels) { scene.shadowChannels = Move(channels.Value()); }
//
// 읽는 것은 scene.lights뿐이다. 오류: OutOfMemory.
// 스레드: 장면을 읽기만 한다.
ROCKS_IGNISCORE_API Result<Array<int32>> AssignShadowChannels(const BakeScene& scene,
                                                              Allocator& allocator) noexcept;

} // namespace rocks
