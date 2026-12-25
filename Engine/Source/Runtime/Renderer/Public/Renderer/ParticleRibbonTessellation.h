#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderRibbonBatch.h>
#include <Renderer/ParticleDrawSettings.h>

// ribbon 구간을 몇 번 나눌지 정한다(Docs/Design/Renderer 53.13b절 FU13b — UE
// FNiagaraRendererRibbons::CalculateTessellationFactor). 곡선과 나눈 직선의 차이가 화면에서 정한
// 오차 안에 드는 가장 작은 수다.
//
// 사용 예:
//   const double distance = render::DistanceToBounds(bounds.origin, bounds.boxExtent, camera);
//   const uint32 factor = render::RibbonTessellationFactor(ribbon.tessellation, settings, distance,
//                                                          view.lodDistanceFactor);
namespace rocks::render {

// 상자(가운데·반 크기)에서 점까지의 거리 cm다. 안이면 0이다.
ROCKS_RENDERER_API double DistanceToBounds(const Vec3d& center, const Vec3d& extent,
                                           const Vec3d& point) noexcept;

// 1 이상이다. distance는 물체 bounds에서 카메라까지의 거리(cm)이고 lodDistanceFactor는 view의
// 배율이다.
ROCKS_RENDERER_API uint32 RibbonTessellationFactor(const RenderRibbonTessellation& tessellation,
                                                   const ParticleDrawSettings& settings,
                                                   double distance,
                                                   double lodDistanceFactor) noexcept;

} // namespace rocks::render
