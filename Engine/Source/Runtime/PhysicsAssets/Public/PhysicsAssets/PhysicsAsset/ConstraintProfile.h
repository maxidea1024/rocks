#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PhysicsAssets/PhysicsAsset/ConstraintProfileValues.h>

namespace rocks {

// constraint 하나의 이름 붙은 값이다(UE FPhysicsConstraintProfileHandle). 컴포넌트가 프로필
// 이름으로 constraint들의 값을 한꺼번에 바꾼다(UE SetConstraintProfile — 9.5절).
ROCKS_STRUCT()
struct ConstraintProfile {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name profileName;
    ROCKS_PROPERTY(Edit, Category = "Constraint") ConstraintProfileValues values;
};

} // namespace rocks
