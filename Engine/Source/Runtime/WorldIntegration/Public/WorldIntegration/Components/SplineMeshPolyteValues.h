#pragma once

#include <RenderData/RenderSplineMeshDesc.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>

namespace rocks {

// 휘는 Polyte 메시의 culling이 쓰는 값을 채운다(Docs/Design/Renderer 56.10.1절): 거리 배율의 상한,
// 오차 배율, 곡선이 부푸는 양이다. 곡선을 예순네 구간으로 재므로 Polyte 데이터가 있는 메시에만
// 부른다. 부르지 않은 desc의 기본값은 휘지 않은 메시의 값이다.
//
// 인자: curve는 desc를 만든 곡선, meshBox는 정점이 들어 있는 메시 local
// 상자(StaticMeshLoadInfo::sourceBounds)다.
//
// 사용 예:
//   render::RenderSplineMeshDesc desc = SplineMeshRenderDesc(curve);
//   if (info.hasPolyte) {
//       SetSplineMeshPolyteValues(curve, info.sourceBounds, desc);
//   }
ROCKS_WORLDINTEGRATION_API void
SetSplineMeshPolyteValues(const SplineMeshCurve& curve, const ComponentBounds& meshBox,
                          render::RenderSplineMeshDesc& desc) noexcept;

} // namespace rocks
