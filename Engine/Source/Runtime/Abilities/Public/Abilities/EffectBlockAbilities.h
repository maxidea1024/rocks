#pragma once

#include <Abilities/EffectRule.h>
#include <Tags/Tag.h>

namespace rocks {

// 효과가 붙어 있는 동안 이 태그의 능력을 시작하지 못하게 한다(UE
// UBlockAbilityTagsGameplayEffectComponent — Docs/Design/Abilities 5.9절). 도는 능력은 그대로다.
// 그것까지 멈추려면 EffectCancelAbilities를 함께 쓴다. 억제된 동안에는 막지 않는다. 즉시 효과에는
// 쓰지 못한다.
//
// 예: 침묵은 tags = [Ability.Spell]이다.
ROCKS_CLASS(DisplayName = "Block Abilities")
class ROCKS_ABILITIES_API EffectBlockAbilities final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectBlockAbilities(Allocator& allocator) noexcept
        : EffectRule(allocator), tags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagSet tags;
};

} // namespace rocks
