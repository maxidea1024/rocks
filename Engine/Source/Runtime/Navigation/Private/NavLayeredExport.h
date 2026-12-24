#pragma once

// 저장 데이터에서 뺄 Actor가 닿는 tile만 그 Actor 없이 다시 짓는다(Docs/Design/Navigation 8.8절
// NV9d). NavigationWorldSubsystem::ExportLevelData가 쓴다.
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/ObjectHandle.h>

#include "NavElementIndex.h"
#include "NavLinkTable.h"

namespace rocks {

class NavAreaTable;
class NavCollectWarnings;
class World;
struct PhysicsSettings;

namespace navigation {

// tile 입력을 모으는 데 쓰는 것이다. 모두 빌린 값이다.
struct NavTileInputs {
    World& world;
    const PhysicsSettings& physics;
    const NavAreaTable& areas;
    // 모든 navigation 요소를 따라가는 색인이다(Dynamic World).
    const NavElementIndex& index;
    const NavLinkTable& links;
    NavCollectWarnings& warnings;
};

// 뺄 요소다.
struct NavExcludedElements {
    // 요소가 navmesh에 닿던 영역이다.
    struct Area {
        Box<double> bounds;
        bool usesAgentHeight = false;
    };

    NavExcludedElements() noexcept
        : components(NavigationAllocator()), areas(NavigationAllocator()),
          movedLinks(NavigationAllocator()) {
    }

    // 뺄 Actor의 Component다(경계 volume 상자는 넣지 않는다).
    HashSet<ObjectHandle> components;
    Array<Area> areas;
    // 빼지 않는 링크 가운데 뺄 Actor 위로 떨어지던 것을, 그 Actor 없이 다시 투영한 원소다(컴포넌트
    // handle 순).
    Array<NavLinkEntry> movedLinks;
};

// actors의 Component 가운데 index나 links에 입력을 낸 것을 out에 모은다. 없는 Actor는 넘어간다.
// 오류: OutOfMemory.
Result<void> FindExcludedElements(World& world, const NavElementIndex& index,
                                  const NavLinkTable& links, Span<const ObjectHandle> actors,
                                  NavExcludedElements& out) noexcept;

// links에서 FindExcludedElements가 모은 것을 뺀 나머지 링크를, 뺄 actors를 무시하고 다시 투영한다.
// 점이 달라진 링크를 out.movedLinks에 두고 옛 상자와 새 상자를 out.areas에 더한다. links는 바꾸지
// 않는다. boundsHeight는 ProjectLinkComponent의 것이다. 오류: OutOfMemory.
Result<void> ProjectKeptLinks(World& world, const NavAreaTable& areas, double boundsHeight,
                              const NavLinkTable& links, Span<const ObjectHandle> actors,
                              NavExcludedElements& out) noexcept;

// excluded를 빼면 바뀔 수 있는 navMesh tile 가운데 boxes의 tile 범위에 드는 좌표를 (y, x) 순서로
// 겹치지 않게 out에 둔다. 오류: OutOfMemory.
Result<void> ListExcludedTiles(const NavMesh& navMesh, Span<const Box<double>> boxes,
                               const NavExcludedElements& excluded,
                               Array<NavTileCoord>& out) noexcept;

// tiles를 excluded 없이 지은 새 navmesh다(NavMeshBuilder::BuildSubset). navMesh는 바꾸지 않는다.
// 오류: 수집·빌드 오류.
//
// 스레드: World의 게임 스레드 전용이다.
Result<NavMesh> BuildTilesWithout(const NavTileInputs& inputs, const NavMesh& navMesh,
                                  Span<const NavTileCoord> tiles,
                                  const NavExcludedElements& excluded) noexcept;

} // namespace navigation

} // namespace rocks
