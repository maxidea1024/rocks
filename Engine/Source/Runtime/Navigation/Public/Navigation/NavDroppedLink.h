#pragma once

#include <Base/Types.h>
#include <Navigation/NavTileCoord.h>

namespace rocks {

// 빌드가 시작 tile에 저장하지 못한 off-mesh link다(Docs/Design/Navigation 6.2절 ND26 — Detour가
// 조용히 버린다). 시작점이 그 tile의 navmesh 높이 범위(detail 높이 ± maxStepHeight) 밖이거나, 시작
// tile에 다각형이 없거나, 시작점이 navmesh 경계 tile 밖이다. owner는 NavOffMeshLink::owner, tile은
// 시작점의 tile 좌표다.
struct NavDroppedLink {
    uint32 owner = 0;
    NavTileCoord tile{};
};

} // namespace rocks
