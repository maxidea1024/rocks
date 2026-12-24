#pragma once

#include "NavDebugDrawOptions.h"
#include "NavDebugLabelOptions.h"

#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

class DebugTextBatch;
class NamePool;
class NavMesh;

} // namespace rocks

namespace rocks::navigation {

// navMesh의 tile과 다각형에 글자를 붙인다(Docs/Design/Navigation 9.7절). 가까운 tile부터 넣고
// 상한에 닿으면 멈춘다. drawing에서는 올리는 높이와 선 거리만 쓴다. names는 area 이름을 읽는
// pool이다(없으면 번호만 낸다). 빈 navmesh는 아무것도 하지 않는다. 시험이 부르려고 내보낸다. 오류:
// OutOfMemory(그때 까지 넣은 글자는 남는다).
ROCKS_NAVIGATION_API Result<void> AddNavMeshLabels(NavMesh& navMesh,
                                                   const NavDebugLabelOptions& labels,
                                                   const NavDebugDrawOptions& drawing,
                                                   NamePool* names, const Vec3d& viewer,
                                                   DebugTextBatch& out) noexcept;

} // namespace rocks::navigation
