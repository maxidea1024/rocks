#pragma once

#include <IgnisCore/Estimate/BakeLighting.h>
#include <IgnisCore/Estimate/BakeRayQuery.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>
#include <IgnisCore/Sky/BakeSkyMedium.h>
#include <IgnisCore/Sky/BakeSkyRay.h>
#include <IgnisCore/Sky/BakeSkySample.h>

namespace rocks::ignis {

// 하늘 광선 하나가 지나는 반투명 층 수의 상한이다.
inline constexpr uint32 BakeMaxSkyLayers = 256;

// 하늘 광선 하나를 가까운 표면부터 따라가며 화면과 같은 식으로 합친다(Docs/Design/Ignis 14.12.5절).
// BakeInstanceFlags::SkyCapture가 있는 인스턴스만 보인다. lighting은 하늘이 없는 장면의 것이다(sky
// light가 자신이 찍는 표면을 비추면 되먹임이 된다).
//
// platform::RunWithDeterministicFloatingPoint 안에서 부른다.
ROCKS_IGNISCORE_API BakeSkySample TraceBakeSky(const BakeTraceScene& trace,
                                               const BakeLighting& lighting,
                                               const BakeRayQuery& query,
                                               const BakeSkyMedium& medium,
                                               const BakeSkyRay& skyRay) noexcept;

} // namespace rocks::ignis
