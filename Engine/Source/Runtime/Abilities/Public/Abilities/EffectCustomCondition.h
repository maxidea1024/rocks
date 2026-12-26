#pragma once

#include <Abilities/EffectCondition.h>
#include <Abilities/EffectRule.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// 직접 짠 조건들이다(UE UCustomCanApplyGameplayEffectComponent — Docs/Design/Abilities 5.2절). 모두
// 참이어야 적용한다.
ROCKS_CLASS(DisplayName = "Custom Conditions")
class ROCKS_ABILITIES_API EffectCustomCondition final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectCustomCondition(Allocator& allocator) noexcept
        : EffectRule(allocator), conditions(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Rule") ObjectRefArray<EffectCondition> conditions;
};

} // namespace rocks
