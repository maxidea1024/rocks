#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// constraint 자유도 하나(선형 X·Y·Z, Swing1·Swing2·Twist)의 운동 방식이다(UE
// ELinearConstraintMotion· EAngularConstraintMotion — Docs/Design/PhysicsModule 8.2절). Free는 구속
// 없음, Limited는 한계 안에서 자유, Locked는 고정이다.
ROCKS_ENUM()
enum class ConstraintMotion : uint8 {
    Free,
    Limited,
    Locked
};

} // namespace rocks
