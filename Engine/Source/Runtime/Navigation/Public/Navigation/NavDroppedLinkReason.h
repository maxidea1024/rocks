#pragma once

#include <Base/Types.h>

namespace rocks {

// off-mesh link가 navmesh에서 빠진 까닭이다(Docs/Design/Navigation 6.3.1절 — ND26).
// - StartOffNavmesh: 시작 tile이 연결을 담지 않았다(시작점 높이가 그 tile의 detail 높이 ±
//   maxStepHeight 밖, 시작 tile에 다각형 없음, 시작점이 navmesh 경계 tile 밖).
// - SpansTiles: 끝점 tile이 시작점 tile과 같지도 이웃(8방향)이지도 않다(어느 tile에도 넣지 않는다).
// - NoPolygonAtStart: 연결은 담겼지만 시작점 snap 반경·높이 안에 다각형이 없어 이어지지 않았다.
enum class NavDroppedLinkReason : uint8 {
    StartOffNavmesh,
    SpansTiles,
    NoPolygonAtStart
};

} // namespace rocks
