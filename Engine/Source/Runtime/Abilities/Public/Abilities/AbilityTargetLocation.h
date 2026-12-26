#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// AbilityTargetData의 항목이다. Actor가 아니라 자리를 골랐다(UE
// FGameplayAbilityTargetData_LocationInfo — Docs/Design/Abilities 7.3절). 예: 순간이동할 곳.
ROCKS_STRUCT()
struct AbilityTargetLocation {
    ROCKS_GENERATED_BODY()

    // 고르기 시작한 곳과 고른 곳이다(cm).
    ROCKS_PROPERTY() Vec3d origin;
    ROCKS_PROPERTY() Vec3d location;
};

} // namespace rocks
