#pragma once

#include <Abilities/AbilityEffect.h>
#include <Abilities/EffectLink.h>
#include <Abilities/EffectRule.h>
#include <Object/ObjectRefArray.h>

namespace rocks {

// 이 효과에 이어서 같은 대상에 적용하는 효과다(UE UAdditionalEffectsGameplayEffectComponent —
// Docs/Design/Abilities 5.8절).
//
// 예: 얼음 화살은 맞을 때 느려짐을 함께 걸고(onApplied), 다 녹으면 5초 동안 다시 얼지 않게
// 한다(onExpired).
ROCKS_CLASS(DisplayName = "Additional Effects")
class ROCKS_ABILITIES_API EffectAdditional final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectAdditional(Allocator& allocator) noexcept
        : EffectRule(allocator), onApplied(allocator), onCompleteAlways(allocator),
          onExpired(allocator), onRemovedEarly(allocator) {
    }

    // 적용할 때마다 이어서 적용한다. 쌓을 때와 즉시 효과도 같다.
    ROCKS_PROPERTY(Edit, Category = "Rule") ObjectRefArray<EffectLink> onApplied;
    // onApplied의 효과에 쓰는 쪽이 넣은 값과 처음 쏜 때의 원본 태그를 넘긴다. 끄면 원본의 태그를
    // 다시 잡고 넣은 값은 없다. 떨어질 때 적용하는 효과에는 늘 넘긴다.
    ROCKS_PROPERTY(Edit, Category = "Rule") bool copyCallerData = false;

    // 아래 셋은 즉시 효과에 쓰지 못한다. 컴포넌트가 World를 떠날 때는 적용하지 않는다.

    // 어떻게 떨어지든 적용한다. 아래의 것 다음이다.
    ROCKS_PROPERTY(Edit, Category = "Rule") ObjectRefArray<AbilityEffect> onCompleteAlways;
    // 기간이 끝나 떨어지면 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Rule") ObjectRefArray<AbilityEffect> onExpired;
    // 기간이 끝나기 전에 떨어지면 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Rule") ObjectRefArray<AbilityEffect> onRemovedEarly;
};

} // namespace rocks
