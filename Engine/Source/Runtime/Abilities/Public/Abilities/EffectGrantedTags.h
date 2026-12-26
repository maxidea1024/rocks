#pragma once

#include <Abilities/EffectRule.h>
#include <Tags/Tag.h>

namespace rocks {

// 효과가 붙어 있는 동안 대상에게 주는 태그다(UE UTargetTagsGameplayEffectComponent —
// Docs/Design/Abilities 5.2절). 억제된 동안에는 거둔다. 즉시 효과에는 쓰지 못한다. 예:
// State.Stunned.
ROCKS_CLASS(DisplayName = "Granted Tags")
class ROCKS_ABILITIES_API EffectGrantedTags final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectGrantedTags(Allocator& allocator) noexcept
        : EffectRule(allocator), tags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagSet tags;
};

} // namespace rocks
