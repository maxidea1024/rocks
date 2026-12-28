#pragma once

#include <Base/Types.h>

namespace rocks {

// 두 spline 점을 이을 수 없는 까닭이다(Docs/Design/Terrain 8.12.4절 —
// TerrainSplineEdit::CheckJoin).
enum class TerrainSplineJoinRefusal : uint8 {
    // 이을 수 있다.
    None,
    // 없는 점이다.
    MissingPoint,
    // 같은 점이다.
    SamePoint,
    // 이미 segment 하나가 두 점을 잇는다.
    AlreadyJoined
};

} // namespace rocks
