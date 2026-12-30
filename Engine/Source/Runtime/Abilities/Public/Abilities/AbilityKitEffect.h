#pragma once

#include <Abilities/AbilityEffect.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// AbilityKit이 거는 효과 하나다(Docs/Design/Abilities 11.2.1절). AbilityKit::effects의 원소로만
// 둔다.
ROCKS_STRUCT()
struct AbilityKitEffect {
    ROCKS_GENERATED_BODY()

    // 즉시 효과면 줄 때 한 번 실행된다. AbilityKit을 빼도 되돌리지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Effect") ObjectRef<AbilityEffect> effect;
    ROCKS_PROPERTY(Edit, Category = "Effect") float level = 1.0f;
};

} // namespace rocks
