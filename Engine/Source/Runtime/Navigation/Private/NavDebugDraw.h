#pragma once

#include "NavDebugDrawOptions.h"
#include "NavRebuildingTiles.h"

#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

class LineBatcher;
class NavMesh;

} // namespace rocks

namespace rocks::navigation {

// navMesh를 viewer 둘레에서 out에 그린다(Docs/Design/Navigation 9.5절 — UE
// UNavMeshRenderingComponent). 가까운 tile부터 그리므로 batcher 상한에 닿으면 먼 tile이 빠진다. 빈
// navmesh는 그릴 것이 없다. rebuilding의 tile은 붉은 면이다(9.6절). 오류: OutOfMemory(그때까지 그린
// 것은 남는다).
// 시험이 World 없이 부르려고 내보낸다.
ROCKS_NAVIGATION_API Result<void> DrawNavMesh(const NavMesh& navMesh,
                                              const NavDebugDrawOptions& options,
                                              const NavRebuildingTiles& rebuilding,
                                              const Vec3d& viewer, LineBatcher& out) noexcept;

} // namespace rocks::navigation
