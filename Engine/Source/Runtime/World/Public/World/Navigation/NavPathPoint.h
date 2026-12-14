#pragma once

#include <Core/Math/Vector3.h>
#include <World/Navigation/NavLinkId.h>
#include <World/Navigation/NavPolyRef.h>

namespace rocks {

// 경로 점 표지 bit다(Docs/Design/Navigation 3.2절 — Detour DT_STRAIGHTPATH_*).
// - Start: 경로 첫 점. End: 경로 끝 점(부분 경로면 닿은 끝). OffMeshLink: off-mesh link 시작(NV6).
inline constexpr uint8 NavPathPointStart = 1u << 0;
inline constexpr uint8 NavPathPointEnd = 1u << 1;
inline constexpr uint8 NavPathPointOffMeshLink = 1u << 2;

// 경로의 꺾이는 점 하나다(Docs/Design/Navigation 3.2절 — UE FNavPathPoint). location은 Rocks 월드
// 좌표(cm), polyRef는 그 점에서 들어가는 다각형, flags는 NavPathPoint* bit다. customLinkId는
// off-mesh link 시작 점에서 그 연결의 userId다(UE FNavPathPoint::CustomNavLinkId — 0이면 smart
// link가 아니다, Docs/Design/Navigation 6.11절 ND50).
struct NavPathPoint {
    Vec3d location{};
    NavPolyRef polyRef = InvalidNavPolyRef;
    uint8 flags = 0;
    NavLinkId customLinkId{};
};

} // namespace rocks
