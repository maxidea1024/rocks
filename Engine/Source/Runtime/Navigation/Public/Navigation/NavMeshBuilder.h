#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavMeshGenerationSettings.h>

namespace rocks {

// 월드 삼각형으로 tile navmesh를 짓는다(Docs/Design/Navigation 2.3절 — UE FRecastNavMeshGenerator의
// tile 빌드, upstream 직접 경로 heightfield → region → contour → poly mesh → detail mesh, 결정
// ND6). NV1은 빌드 경계와 겹치는 tile을 차례로 짓는다(worker 병렬은 NV2).
//
// 사용 예:
//   NavGeometry geometry;
//   geometry.AddTriangle(...);
//   Result<NavMesh> navMesh = NavMeshBuilder::Build(geometry, bounds, NavAgentSettings{},
//                                                   NavMeshGenerationSettings{});
class ROCKS_NAVIGATION_API NavMeshBuilder {
public:
    // geometry를 bounds(Rocks 월드 좌표 cm — 이 상자와 겹치는 tile만 짓고 높이 범위도 이 상자다)
    // 안에서 agent·generation 설정으로 짓는다. 삼각형이 없는 경계는 tile 없는 navmesh다(오류 아님).
    // 실패: InvalidArgument(설정 범위 밖·비유한, 비유한 꼭짓점, 3의 배수가 아닌 색인 수, 범위 밖
    // 색인, 빈·비유한 bounds, tile 수가 Detour tile bit(2^28)를 넘음), OutOfMemory(Recast·Detour
    // 할당 실패 — 그 navmesh는 만들지 않는다).
    static Result<NavMesh> Build(const NavGeometry& geometry, const Box<double>& bounds,
                                 const NavAgentSettings& agent,
                                 const NavMeshGenerationSettings& generation) noexcept;
};

} // namespace rocks
