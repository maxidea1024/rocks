#pragma once

#include <Abilities/EffectRule.h>
#include <Abilities/LeveledValue.h>

namespace rocks {

// 적용될 확률이다(UE UChanceToApplyGameplayEffectComponent — Docs/Design/Abilities 5.2절). 1
// 이상이면 늘 적용하고, 0 이하면 결코 적용하지 않는다. 난수는 World::Seed에서 정해진다.
ROCKS_CLASS(DisplayName = "Chance To Apply")
class ROCKS_ABILITIES_API EffectChance final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectChance(Allocator& allocator) noexcept : EffectRule(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Rule") LeveledValue chance { 1.0f };
};

} // namespace rocks
