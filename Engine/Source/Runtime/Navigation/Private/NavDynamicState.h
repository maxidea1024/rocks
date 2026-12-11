#pragma once

// 실행 중 navmesh 갱신 상태다(Docs/Design/Navigation 4.10절 NV4a3a — 색인·dirty 영역·agent별 대기
// tile).
#include "NavElementIndex.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Shapes.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavigationAllocator.h>

namespace rocks::navigation {

// dirty 영역 표지다(UE ENavigationDirtyFlag — UseAgentHeight는 원천이 없다, 차이 17).
inline constexpr uint8 NavDirtyGeometry = 1u << 0;
inline constexpr uint8 NavDirtyDynamicModifier = 1u << 1;
inline constexpr uint8 NavDirtyNavigationBounds = 1u << 2;

// 한 Tick에 쌓인 바뀐 영역이다(월드 AABB, 표지).
struct NavDirtyArea {
    Box<double> bounds;
    uint8 flags = 0;
};

// agent 하나의 대기 tile이다(들어온 차례, 좌표 하나에 한 항목 — queued가 좌표 열쇠).
struct NavPendingTiles {
    NavPendingTiles() noexcept : queue(NavigationAllocator()), queued(NavigationAllocator()) {
    }

    Array<NavTileCoord> queue;
    HashSet<uint64> queued;
};

// tile 좌표의 대기 집합 열쇠다.
inline uint64 PendingTileKey(NavTileCoord coord) noexcept {
    return (static_cast<uint64>(static_cast<uint32>(coord.x)) << 32) |
           static_cast<uint64>(static_cast<uint32>(coord.y));
}

// Static이 아닌 World의 갱신 상태다(subsystem이 Initialize에서 만든다).
struct NavDynamicState {
    NavDynamicState() noexcept : dirtyAreas(NavigationAllocator()), pending(NavigationAllocator()) {
    }

    NavElementIndex index;
    Array<NavDirtyArea> dirtyAreas;
    // agent 번호마다 하나다.
    Array<NavPendingTiles> pending;
};

} // namespace rocks::navigation
