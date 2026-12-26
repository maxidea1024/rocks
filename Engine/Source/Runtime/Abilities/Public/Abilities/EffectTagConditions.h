#pragma once

#include <Abilities/EffectRule.h>
#include <Tags/TagRequirements.h>

namespace rocks {

// 대상의 태그가 효과를 받고, 켜고, 지우는 조건이다(UE UTargetTagRequirementsGameplayEffectComponent
// — Docs/Design/Abilities 5.2절). 빈 조건은 보지 않는다.
//
// 예: 물에 젖은 동안에는 타지 않고(ongoing.ignored = State.Wet), 얼면 꺼지는(removal.required =
// State.Frozen) 화상.
ROCKS_CLASS(DisplayName = "Target Tag Conditions")
class ROCKS_ABILITIES_API EffectTagConditions final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectTagConditions(Allocator& allocator) noexcept
        : EffectRule(allocator), application(allocator), ongoing(allocator), removal(allocator) {
    }

    // 적용할 때 맞아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagRequirements application;
    // 붙어 있는 동안 맞지 않으면 효과가 준 것을 거두어 둔다. 기간은 흐른다. 즉시 효과에는 쓰지
    // 못한다.
    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagRequirements ongoing;
    // 맞으면 효과를 지운다. 적용할 때 이미 맞으면 받지 않는다. 즉시 효과에는 쓰지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagRequirements removal;
};

} // namespace rocks
