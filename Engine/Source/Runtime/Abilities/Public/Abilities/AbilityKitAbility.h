#pragma once

#include <Abilities/AbilityDefinition.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Tags/Tag.h>

namespace rocks {

// AbilityKit이 주는 능력 하나다(Docs/Design/Abilities 11.2.1절). AbilityKit::abilities의 원소로만
// 둔다.
ROCKS_STRUCT()
struct AbilityKitAbility {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Ability") ObjectRef<AbilityDefinition> ability;
    ROCKS_PROPERTY(Edit, Category = "Ability") float level = 1.0f;
    // 능력이 듣는 입력이다(6.7절). 비면 입력을 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Ability") tags::Tag inputTag;
};

} // namespace rocks
