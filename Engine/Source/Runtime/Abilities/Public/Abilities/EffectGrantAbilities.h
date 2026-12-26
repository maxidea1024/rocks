#pragma once

#include <Abilities/EffectAbilityGrant.h>
#include <Abilities/EffectRule.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// 효과가 붙어 있는 동안 대상에게 주는 능력이다(UE UAbilitiesGameplayEffectComponent —
// Docs/Design/Abilities 5.9절). 억제되면 removal대로 거두고, 풀리면 다시 준다. 쌓여도 한 번만
// 준다. 능력의 SourceObject는 효과 문맥의 sourceObject다. 즉시 효과에는 쓰지 못한다. 게임 규칙을
// 정하는 쪽(서버나 혼자 하는 게임)만 준다. 주다 실패하면 Error를 남기고 효과는 붙는다. 다른 능력의
// 함수 안에서 적용하면 그 함수가 끝난 뒤에 준다.
//
// 예: 날개 장비의 효과는 grants = [{Ability.Glide, 1, Cancel}]이다. 벗으면 날던 것도 멈춘다.
ROCKS_CLASS(DisplayName = "Grant Abilities")
class ROCKS_ABILITIES_API EffectGrantAbilities final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectGrantAbilities(Allocator& allocator) noexcept
        : EffectRule(allocator), grants(allocator) {
    }

    // 같은 정의를 둘 넣지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Rule") ObjectRefArray<EffectAbilityGrant> grants;
};

} // namespace rocks
