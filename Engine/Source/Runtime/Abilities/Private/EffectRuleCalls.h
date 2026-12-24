#pragma once

#include "EffectRuleStates.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/EffectRuleContext.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::detail {

class AbilitySystemState;

// 효과의 게임 규칙을 부를 때 쓰는 것을 한데 쥔다. 부르는 동안 효과가 떨어지거나 쌓여 적용 값이
// 바뀌어도 규칙과 상태의 짝이 그대로다.
//
// 사용 예:
//   const EffectRuleCalls calls{owner, spec, states, handle};
//   calls.ForEach([](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
//       rule.OnExecuted(context);
//       return true;
//   });
struct EffectRuleCalls {
    bool IsEmpty() const noexcept {
        return spec->Effect().rules.IsEmpty();
    }

    // 규칙마다 call(rule, context)를 부른다. 거짓을 돌려주면 멈춘다.
    template <class Call>
    void ForEach(const Call& call) const noexcept {
        const Array<UniquePtr<EffectRuntimeRule>>& rules = spec->Effect().rules;
        for (usize index = 0; index < rules.Size(); ++index) {
            EffectRuleContext context(owner, *spec, effect,
                                      states ? states->states[index].Get() : nullptr);
            if (!call(static_cast<const EffectRuntimeRule&>(*rules[index]), context)) {
                return;
            }
        }
    }

    // 직접 짠 조건이 모두 참인지다. 하나라도 거짓이면 나머지는 보지 않는다.
    bool MeetsConditions() const noexcept {
        for (const UniquePtr<EffectRuntimeCondition>& condition : spec->Effect().conditions) {
            EffectRuleContext context(owner, *spec, effect, nullptr);
            if (!condition->IsMet(context)) {
                return false;
            }
        }

        return true;
    }

    AbilitySystemState& owner;
    SharedPtr<EffectSpecState> spec;
    // 즉시 효과이거나 게임 규칙이 없으면 null이다.
    SharedPtr<EffectRuleStates> states;
    // 즉시 효과이거나 아직 붙기 전이면 비었다.
    AbilityEffectHandle effect{};
};

} // namespace rocks::detail
