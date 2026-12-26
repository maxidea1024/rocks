#pragma once

#include <Abilities/EffectCancelWhen.h>
#include <Abilities/EffectRule.h>
#include <Tags/Tag.h>

namespace rocks {

// 대상의 도는 능력을 취소한다(UE UCancelAbilityTagsGameplayEffectComponent —
// Docs/Design/Abilities 5.9절). 즉시 효과에도 쓴다. 능력이 SetCancelable(false)를 불렀으면
// 그대로다. 같은 효과가 주는 능력도 맞으면 취소한다. 아직 받기를 기다리는 능력이면 받아도 스스로
// 시작하지 않는다.
//
// 예: 기절은 with = [Ability], without = [Ability.Passive]다. 늘 도는 능력만 남는다.
ROCKS_CLASS(DisplayName = "Cancel Abilities")
class ROCKS_ABILITIES_API EffectCancelAbilities final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectCancelAbilities(Allocator& allocator) noexcept
        : EffectRule(allocator), with(allocator), without(allocator) {
    }

    // 이 가운데 하나라도 가진 능력을 취소한다. 비면 태그를 보지 않는다. without까지 비면 데이터의
    // 잘못이다.
    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagSet with;
    // 이 가운데 하나라도 가진 능력은 그대로 둔다.
    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagSet without;
    ROCKS_PROPERTY(Edit, Category = "Rule") EffectCancelWhen when = EffectCancelWhen::Applied;
};

} // namespace rocks
