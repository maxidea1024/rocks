#pragma once

#include <Collision/ConstraintBreakSettings.h>
#include <Collision/ConstraintDrives.h>
#include <Collision/ConstraintLimits.h>
#include <Meta/Annotations.h>

namespace rocks {

// physics asset constraint 한 벌의 값이다(UE FConstraintProfileProperties 가운데 Rocks constraint가
// 쓰는 값 — Docs/Design/PhysicsModule 9.3절, 쓰지 않는 값은 PMD26). 값 범위는 물리 장면
// CreateConstraint와 같다(Collision/ConstraintValidation.h).
ROCKS_STRUCT()
struct ConstraintProfileValues {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Constraint") ConstraintLimits limits;
    ROCKS_PROPERTY(Edit, Category = "Constraint") ConstraintDrives drives;
    ROCKS_PROPERTY(Edit, Category = "Constraint") ConstraintBreakSettings breaking;
    // 두 body 사이 충돌을 끄는지다(UE bDisableCollision).
    ROCKS_PROPERTY(Edit, Category = "Constraint",
                   Help = "Disable collision between the two constrained bodies.")
    bool disableCollision = false;
};

} // namespace rocks
