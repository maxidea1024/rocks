#pragma once

#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderSplineMeshDesc.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>

namespace rocks {

// 곡선 계산을 렌더러에 보내는 값으로 바꾼다(Docs/Design/Renderer 56.9절). 렌더러의 정점 셰이더가 이
// 값으로 curve.DeformPoint와 같은 자리를 float로 계산한다. 컴포넌트 없이 스플라인 메시를 장면에
// 넣는 도구와 시험도 쓴다.
//
// 사용 예:
//   desc.kind = render::RenderInstanceKind::SplineMesh;
//   desc.splineMesh = SplineMeshRenderDesc(curve);
//   desc.localBounds = SplineMeshRenderBounds(curve);
ROCKS_WORLDINTEGRATION_API render::RenderSplineMeshDesc
SplineMeshRenderDesc(const SplineMeshCurve& curve) noexcept;

// 휜 메시를 감싸는 인스턴스 local 상자다(cm).
ROCKS_WORLDINTEGRATION_API render::RenderLocalBounds
SplineMeshRenderBounds(const SplineMeshCurve& curve) noexcept;

} // namespace rocks
