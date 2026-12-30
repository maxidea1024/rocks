#pragma once

#include <Abilities/EffectQuery.h>
#include <Abilities/EffectRule.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 붙어 있는 동안 다른 효과를 받지 않는다(UE UImmunityGameplayEffectComponent —
// Docs/Design/Abilities 5.2절). 막힌 적용은 AbilityEffectRefusal::Immune이고, 막은 쪽에
// AbilityEffectEventKind::Blocked로 알린다. 억제된 동안에는 막지 않는다. 이미 붙어 있는 효과는
// 그대로다. 즉시 효과에는 쓰지 못한다.
//
// 예: queries = [assetTags.required = Element.Fire]면 화염 면역이다.
ROCKS_CLASS(DisplayName = "Immunity")
class ROCKS_ABILITIES_API EffectImmunity final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectImmunity(Allocator& allocator) noexcept
        : EffectRule(allocator), queries(allocator) {
    }

    // 하나라도 맞으면 막는다.
    ROCKS_PROPERTY(Edit, Category = "Rule") Array<EffectQuery> queries;
};

} // namespace rocks
