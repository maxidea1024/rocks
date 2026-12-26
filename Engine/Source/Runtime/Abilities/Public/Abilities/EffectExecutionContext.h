#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/EffectCalculationContext.h>

namespace rocks {

class RandomStream;

namespace detail {
class ActiveEffectList;
} // namespace detail

// 실행 계산이 보는 것이다(UE FGameplayEffectCustomExecutionParameters — Docs/Design/Abilities
// 5.6절). 항목의 captureModifiers가 고친 수치를 읽는다. 부르는 동안만 쓴다.
class ROCKS_ABILITIES_API EffectExecutionContext final : public EffectCalculationContext {
public:
    // 실행하는 주기 효과다. 즉시 효과면 비었다.
    AbilityEffectHandle Effect() const noexcept {
        return effect_;
    }

    // 0 이상 1 미만의 난수다. EffectRuleContext::RandomFloat과 같은 흐름이다.
    //
    // 사용 예(치명타):
    //   const bool critical = context.RandomFloat() < context.Read(chance_).ValueOr(0.0f);
    float RandomFloat() const noexcept;

private:
    friend class detail::ActiveEffectList;

    EffectExecutionContext(const detail::AbilitySystemState& target,
                           const detail::EffectSpecState& spec,
                           Span<const detail::CapturedAttribute> captured,
                           const AbilityEffectHandle& effect, RandomStream& random) noexcept
        : EffectCalculationContext(target, spec, captured), effect_(effect), random_(random) {
    }

    AbilityEffectHandle effect_;
    RandomStream& random_;
};

} // namespace rocks
