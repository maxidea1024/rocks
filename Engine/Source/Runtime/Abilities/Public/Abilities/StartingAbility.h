#pragma once

#include <Abilities/AbilityDefinition.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// AbilitySystemComponent가 시작할 때 받는 능력 하나다(Docs/Design/Abilities 6.3절). 예: 뛰기, 기본
// 공격.
ROCKS_STRUCT()
struct StartingAbility {
    ROCKS_GENERATED_BODY()

    explicit StartingAbility(Allocator& allocator) noexcept : ability(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Ability") SoftObjectRef<AbilityDefinition> ability;
    ROCKS_PROPERTY(Edit, Category = "Ability") float level = 1.0f;
};

} // namespace rocks
