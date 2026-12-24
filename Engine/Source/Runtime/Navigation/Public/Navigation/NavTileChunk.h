#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Navigation/NavigationAllocator.h>

namespace rocks {

// 묶음에 든 tile 하나의 자리다. 원본 데이터의 agent 번호와 그 agent 안 tile 번호다.
struct NavChunkTile {
    uint32 agent = 0;
    uint32 tile = 0;
};

// 함께 스트리밍할 navigation tile 묶음 하나다(Docs/Design/Navigation 8.2절 ND62·ND63 — UE
// ANavigationDataChunkActor). BuildNavTileChunks가 만든다.
struct NavTileChunk {
    NavTileChunk() noexcept : tiles(NavigationAllocator()) {
    }

    // 셀을 고르는 상자(cm, World 축)다. 묶음 칸의 XY를 안으로 줄이고 Z는 tile 범위를 넓힌다.
    Box<double> placement;
    // 든 tile을 모두 덮는 상자(cm)다. 칸 경계의 tile은 칸 밖으로 나오므로 placement보다 넓을 수
    // 있다.
    Box<double> content;
    // (agent, tile) 순이고 비지 않는다.
    Array<NavChunkTile> tiles;
};

} // namespace rocks
