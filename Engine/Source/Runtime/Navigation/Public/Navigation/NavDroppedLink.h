#pragma once

#include <Base/Types.h>
#include <Navigation/NavDroppedLinkReason.h>
#include <Navigation/NavTileCoord.h>

namespace rocks {

// 빌드가 쓸 수 없게 된 off-mesh link다(Docs/Design/Navigation 6.2절 ND26 — Detour는 조용히
// 버린다). owner는 NavOffMeshLink::owner, tile은 시작점의 tile 좌표, reason은 까닭이다.
struct NavDroppedLink {
    uint32 owner = 0;
    NavTileCoord tile{};
    NavDroppedLinkReason reason = NavDroppedLinkReason::StartOffNavmesh;
};

} // namespace rocks
