#pragma once

#include <Core/Math/Vector3.h>
#include <World/Navigation/NavPolyRef.h>
#include <World/Navigation/NavQueryResult.h>

namespace rocks {

// navmesh raycast 결과다(Docs/Design/Navigation 3.4절 — UE ARecastNavMesh::NavMeshRaycast).
// result가 Success일 때 hit이 참이면 hitLocation이 막힌 곳(시작점이 navmesh 밖이면 시작점),
// 거짓이면 끝점이다. hitPoly는 navmesh 위를 걸은 마지막 다각형이다(시작점이 navmesh 밖이면 없음).
struct NavRaycastResult {
    NavQueryResult result = NavQueryResult::Invalid;
    bool hit = false;
    Vec3d hitLocation{};
    NavPolyRef hitPoly = InvalidNavPolyRef;
    // 내려간 레벨 navigation tile(미상주 — Docs/Design/Navigation 5.7절)에 막혔다: 시작점이 미상주
    // tile에 있거나, 막힌 변 너머가 미상주 tile이다.
    bool needsStreaming = false;
    // 시작점을 품는 다각형이 없어 시간 0에 막혔다(Docs/Design/Navigation 3.7절 ND51 — hit 참,
    // hitLocation = 시작점). UE BatchRaycast처럼 이 경우를 hit 없음으로 볼 쪽(EQS)이 가른다.
    bool startNotNavigable = false;
};

} // namespace rocks
