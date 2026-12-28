#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineMeshIssue.h>
#include <TerrainTools/Spline/TerrainSplineMeshPlacement.h>

namespace rocks {

class TerrainSplineMeshBoxes;
struct TerrainSplineNetwork;

// segment 하나에 놓는 메시 수의 상한이다(UE UpdateSplinePoints).
inline constexpr uint32 MaxTerrainSplineSegmentMeshes = 20;

// spline에 놓을 메시 모두다(PlanTerrainSplineMeshes의 결과).
struct TerrainSplineMeshPlan {
    // 점들이 먼저고, segment는 번호와 메시 번호의 차례다.
    Array<TerrainSplineMeshPlacement> placements{TerrainAllocator()};
    // 이번에 계산하지 못한 segment의 번호다(오름차순). 전에 만든 메시를 그대로 둔다.
    Array<uint32> keptSegments{TerrainAllocator()};
    // 처음 만난 순서고 같은 것은 한 번이다.
    Array<TerrainSplineMeshIssue> issues{TerrainAllocator()};
    // 읽는 중인 메시가 있어 다 읽은 뒤 다시 계산해야 하는지다.
    bool isWaiting = false;
};

// network의 점과 segment에 놓을 메시를 out에 담는다(Docs/Design/Terrain 8.13.4절 — UE
// ULandscapeSplineSegment::UpdateSplinePoints의 메시 몫). World를 모르는 순수 함수다. out은 먼저
// 비운다. 자리는 spline component의 좌표다. 쓸 수 없는 점과, 그 점에 이은 segment는 건너뛴다.
//
// 사용 예:
//   TerrainSplineMeshPlan plan;
//   if (auto planned = PlanTerrainSplineMeshes(network, boxes, plan); !planned) { return planned; }
//   for (const TerrainSplineMeshPlacement& placement : plan.placements) { ... }
//
// 오류: 할당 실패(out은 비어 있다). 메시의 문제는 오류가 아니라 out.issues다.
ROCKS_TERRAINTOOLS_API Result<void> PlanTerrainSplineMeshes(const TerrainSplineNetwork& network,
                                                            TerrainSplineMeshBoxes& boxes,
                                                            TerrainSplineMeshPlan& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
