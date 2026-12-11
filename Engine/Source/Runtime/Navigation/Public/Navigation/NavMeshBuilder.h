#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavMeshGenerationSettings.h>

namespace rocks {

class WorkerScheduler;

// 월드 삼각형으로 tile navmesh를 짓는다(Docs/Design/Navigation 2.3절 — UE FRecastNavMeshGenerator의
// tile 빌드, upstream 직접 경로 heightfield → region → contour → poly mesh → detail mesh, 결정
// ND6). 빌드 경계와 겹치는 tile을 짓고, scheduler가 있으면 tile을 worker에 나눈다(NV2c).
//
// 사용 예:
//   NavGeometry geometry;
//   geometry.AddTriangle(...);
//   const Box<double> bounds[] = {levelBounds};
//   Result<NavMesh> navMesh = NavMeshBuilder::Build(geometry, bounds, NavAgentSettings{},
//                                                   NavMeshGenerationSettings{}, NavAreaTable());
class ROCKS_NAVIGATION_API NavMeshBuilder {
public:
    // geometry를 bounds(Rocks 월드 좌표 cm 상자 여럿 — UE InclusionBounds) 안에서 agent·generation
    // 설정으로 짓는다. 어느 경계와 겹치는 tile만 짓고, 경계 밖 voxel은 넓힌 경계 모두의 밖일 때
    // 지운다. 높이 범위와 원점은 경계들의 합 상자다. 삼각형이 없는 경계는 tile 없는 navmesh다(오류
    // 아님).
    //
    // geometry.modifiers를 침식 뒤 칠한다(2.6절 — agent 반경만큼 넓혀 UE 순서로). poly flag는
    // areas의 area flag이고 navmesh가 areas 사본을 쥔다(NavMesh::Areas). 기본 area만이면
    // NavAreaTable()을 넘긴다.
    //
    // scheduler가 있으면 tile을 worker와 함께 짓는다(부른 스레드도 일한다 — 같은 scheduler의 worker
    // 안에서 부르면 혼자 짓는다). 결과 tile 데이터는 scheduler 유무와 같다. tile 하나라도 실패하면
    // 빌드 전체가 tile 순서로 처음 실패한 오류로 실패한다.
    //
    // 실패: InvalidArgument(설정 범위 밖·비유한, 비유한 꼭짓점, 3의 배수가 아닌 색인 수, 범위 밖
    // 색인, 경계 없음·빈·비유한 경계, 합 높이가 span 한도를 넘음, 경계가 원점(합 상자 중심)에서
    // 2^22 cm(float 정밀도 한도 — 경계끼리 너무 멀어도 그렇다)를 넘음, 경계마다 더한 tile 수가
    // Detour tile bit(2^28)를 넘음, 잘못된 modifier — 모양·좌표·크기·area 표 밖 번호·Null 바꾸기),
    // OutOfMemory(Recast·Detour 할당 실패 — 그 navmesh는 만들지 않는다).
    static Result<NavMesh> Build(const NavGeometry& geometry, Span<const Box<double>> bounds,
                                 const NavAgentSettings& agent,
                                 const NavMeshGenerationSettings& generation,
                                 const NavAreaTable& areas,
                                 WorkerScheduler* scheduler = nullptr) noexcept;
};

} // namespace rocks
