#pragma once

#include "AttachedRules.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/EffectRuleContext.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::detail {

class AbilitySystemState;

// 효과의 게임 규칙을 부를 때 쓰는 것을 한데 쥔다. 부르는 동안 효과가 떨어지거나 쌓여 적용 값이
// 바뀌어도 남아 있다.
//
// 사용 예:
//   const EffectRuleCalls calls{owner, spec, attached, handle};
//   calls.ForEach([](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
//       rule.OnExecuted(context);
//       return true;
//   });
struct EffectRuleCalls {
    // 규칙마다 call(rule, context)를 부른다. 거짓을 돌려주면 멈춘다. 붙은 효과면 OnAttached를
    // 부르기 시작한 규칙만이고, 아니면 적용 값의 규칙 모두다.
    template <class Call>
    void ForEach(const Call& call) const noexcept {
        if (!effect.IsNull()) {
            ForEachEntry([&](const EffectRuntimeRule& rule, EffectRuleContext& context,
                             AttachedRules::Entry& entry) noexcept {
                return !entry.attached || call(rule, context);
            });
            return;
        }

        for (const UniquePtr<EffectRuntimeRule>& rule : spec->Effect().rules) {
            EffectRuleContext context(owner, *spec, effect, nullptr);
            if (!call(static_cast<const EffectRuntimeRule&>(*rule), context)) {
                return;
            }
        }
    }

    // 붙은 효과의 규칙마다 call(rule, context, entry)를 부른다. 거짓을 돌려주면 멈춘다.
    template <class Call>
    void ForEachEntry(const Call& call) const noexcept {
        const usize count = attached ? attached->entries.Size() : 0;
        for (usize index = 0; index < count; ++index) {
            AttachedRules::Entry& entry = attached->entries[index];
            EffectRuleContext context(owner, *spec, effect, entry.state.Get(), restored);
            if (!call(attached->Rule(index), context, entry)) {
                return;
            }
        }
    }

    // 적용 값의 직접 짠 조건마다 call(condition, context)를 부른다. 거짓을 돌려주면 멈춘다.
    template <class Call>
    void ForEachCondition(const Call& call) const noexcept {
        for (const UniquePtr<EffectRuntimeCondition>& condition : spec->Effect().conditions) {
            EffectRuleContext context(owner, *spec, effect, nullptr);
            if (!call(static_cast<const EffectRuntimeCondition&>(*condition), context)) {
                return;
            }
        }
    }

    AbilitySystemState& owner;
    SharedPtr<EffectSpecState> spec;
    // 즉시 효과이거나 아직 붙기 전이거나 게임 규칙 없이 붙었으면 null이다.
    SharedPtr<AttachedRules> attached;
    // 즉시 효과이거나 아직 붙기 전이면 비었다.
    AbilityEffectHandle effect{};
    // 저장한 상태에서 돌아온 효과를 붙이는 가운데다.
    bool restored = false;
};

} // namespace rocks::detail
