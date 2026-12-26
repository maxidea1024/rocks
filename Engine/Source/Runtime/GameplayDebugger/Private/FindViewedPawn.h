#pragma once

#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

struct ViewedPawnQuery {
    Vec3d location;
    // 길이가 1이다.
    Vec3d direction;
    double maxDistance = 0.0;
    double maxAngleDegrees = 0.0;
    // 보는 사람의 Pawn이다. 고르지 않는다.
    ObjectHandle ownPawn;
};

// 보고 있는 Pawn이다(Docs/Design/GameplayDebugger 3.3절). 시선과 가장 가까운 각도의 Pawn이고,
// 각도가 같으면 가까운 것이다. 관전 Pawn, 숨긴 것, 충돌을 끈 것은 뺀다. 없으면 null이다.
ObjectHandle FindViewedPawn(World& world, const ViewedPawnQuery& query) noexcept;

} // namespace detail
} // namespace rocks
