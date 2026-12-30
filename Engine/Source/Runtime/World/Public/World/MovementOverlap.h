#pragma once

#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

// 이동이 시작할 겹침 하나다(UE FOverlapInfo — Docs/Design/PhysicsModule 7.1.14절·11.3.1절):
// 상대 컴포넌트와 그 hit(sweep이 지나며 만났으면 sweep hit, 아니면 상대 컴포넌트·Actor만 채운
// hit). MoveComponent가 끝 자리 overlap 갱신에 시작 후보로 넘기고, 묶은 이동 갱신
// (ScopedMovementUpdate) 안에서는 범위 끝까지 컴포넌트에 쌓인다.
struct MovementOverlap {
    ObjectHandle component;
    // sweep이 지나며 만난 겹침인지다(UE bFromSweep).
    bool fromSweep = false;
    HitResult hit;
};

} // namespace rocks
