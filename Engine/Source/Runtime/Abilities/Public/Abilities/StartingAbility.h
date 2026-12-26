#pragma once

#include <Abilities/AbilityDefinition.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Tags/Tag.h>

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
    // 능력이 듣는 입력이다(6.7절). 비면 입력을 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Ability") tags::Tag inputTag;
};

} // namespace rocks
