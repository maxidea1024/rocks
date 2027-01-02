#pragma once

#include "NavDebugDrawOptions.h"

#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

class LineBatcher;
class NavAreaTable;
class NavCollectWarnings;
class World;
struct PhysicsSettings;

} // namespace rocks

namespace rocks::navigation {

class NavElementIndex;
struct NavDebugCollection;
struct NavDynamicState;

// viewer 둘레의 입력 형상이 collection에 없으면 다시 모은다(Docs/Design/Navigation 9.6절 ND80).
// 다시 모았으면 참이다. 실패하면 collection은 비고 다음에 다시 모은다. 오류: CollectElementsInBox의
// 오류.
Result<bool> UpdateDebugCollection(World& world, const PhysicsSettings& physics,
                                   const NavAreaTable& areas, const NavDynamicState& state,
                                   double fillDistance, const Vec3d& viewer,
                                   NavCollectWarnings& warnings,
                                   NavDebugCollection& collection) noexcept;

// 면 거리가 fillDistance일 때 모으는 수평 거리다(0이면 제한이 없다).
double DebugCollectionReach(double fillDistance) noexcept;

// collection에서 viewer의 면 거리 안에 드는 삼각형과 heightfield 칸을 그린다(UE
// bDrawPathCollidingGeometry). batcher의 상한에 닿으면 멈춘다(LineBatcher가 알린다).
void DrawDebugCollection(const NavDebugCollection& collection, const Vec3d& viewer,
                         LineBatcher& out) noexcept;

// index가 쥔 요소의 상자를 그린다(UE bDrawOctreeDetails). 꺼진 색인은 그릴 것이 없다. 오류:
// OutOfMemory.
Result<void> DrawNavElements(const NavElementIndex& index, const NavDebugDrawOptions& options,
                             const Vec3d& viewer, LineBatcher& out) noexcept;

} // namespace rocks::navigation
