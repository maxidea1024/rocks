#pragma once

#include <Abilities/AbilityDefinition.h>
#include <Abilities/EffectAbilityRemoval.h>
#include <Abilities/LeveledValue.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Tags/Tag.h>

namespace rocks {

// 효과가 주는 능력 하나다(UE FGameplayAbilitySpecConfig — Docs/Design/Abilities 5.9절).
// EffectGrantAbilities의 하위 객체다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API EffectAbilityGrant final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectAbilityGrant(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Edit, Category = "Ability") ObjectRef<AbilityDefinition> ability;
    // 줄 때의 효과 레벨로 셈한다. 준 뒤에는 효과의 레벨이 바뀌어도 그대로다.
    ROCKS_PROPERTY(Edit, Category = "Ability") LeveledValue level { 1.0f };
    ROCKS_PROPERTY(Edit, Category = "Ability")
    EffectAbilityRemoval removal = EffectAbilityRemoval::Cancel;
    // 능력이 듣는 입력이다(6.7절). 비면 입력을 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Ability") tags::Tag inputTag;
};

} // namespace rocks
