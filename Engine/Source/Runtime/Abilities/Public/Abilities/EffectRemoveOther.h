#pragma once

#include <Abilities/EffectQuery.h>
#include <Abilities/EffectRule.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 적용할 때마다 대상에 붙어 있는 다른 효과를 지운다(UE URemoveOtherGameplayEffectComponent —
// Docs/Design/Abilities 5.2절). 같은 에셋의 효과는 지우지 않는다. 주기 효과에는 쓰지 못한다.
//
// 예: 해독제는 queries = [assetTags.required = Debuff.Poison]인 즉시 효과다.
ROCKS_CLASS(DisplayName = "Remove Other Effects")
class ROCKS_ABILITIES_API EffectRemoveOther final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectRemoveOther(Allocator& allocator) noexcept
        : EffectRule(allocator), queries(allocator) {
    }

    // 하나라도 맞으면 지운다.
    ROCKS_PROPERTY(Edit, Category = "Rule") Array<EffectQuery> queries;
};

} // namespace rocks
