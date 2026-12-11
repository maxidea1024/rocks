#pragma once

#include <Base/Types.h>

namespace rocks {

// navmesh tile 좌표다(Docs/Design/Navigation 4.10절 NV4a2 — Recast tile 번호: x는 −(X − 원점 X),
// y는 −(Y − 원점 Y)를 tile 폭으로 나눈 내림값).
//
// 사용 예:
//   Array<NavTileCoord> tiles(allocator);
//   (void)NavMeshBuilder::AppendBoundsTiles(navMesh, tiles);
struct NavTileCoord {
    int32 x = 0;
    int32 y = 0;

    bool operator==(const NavTileCoord&) const noexcept = default;
};

} // namespace rocks
