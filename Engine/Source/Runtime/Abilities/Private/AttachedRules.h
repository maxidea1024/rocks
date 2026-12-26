#pragma once

#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/EffectRuleState.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>

namespace rocks::detail {

// 붙은 효과 하나의 게임 규칙들이다(Docs/Design/Abilities 5.1절). 붙을 때의 사본에 있던 규칙과 그
// 상태를 효과가 떨어질 때까지 쓴다. 에셋을 고쳐 다시 읽은 효과가 쌓여도 바뀌지 않는다. 규칙을
// 부르는 동안 효과가 떨어질 수 있어 부르는 쪽이 함께 쥔다.
struct AttachedRules {
    struct Entry {
        // 상태가 없는 규칙이면 비었다.
        UniquePtr<EffectRuleState> state;
        // OnAttached를 부르기 시작했다. 그 전의 규칙은 다른 함수도 부르지 않는다.
        bool attached = false;
        // 이 규칙이 아는 억제다. 억제된 채 붙는다.
        bool toldInhibited = true;
    };

    AttachedRules(SharedPtr<const AbilityTemplateSet> set, uint32 effectIndex,
                  Allocator& allocator) noexcept
        : effects(Move(set)), index(effectIndex), entries(allocator) {
    }

    // set의 effectIndex번째 효과의 규칙마다 상태를 만든다. 게임 규칙이 없으면 null이다. 오류: 할당
    // 실패, 규칙이 낸 오류.
    static Result<SharedPtr<AttachedRules>> TryMake(const SharedPtr<const AbilityTemplateSet>& set,
                                                    uint32 effectIndex,
                                                    Allocator& allocator) noexcept {
        using Made = Result<SharedPtr<AttachedRules>>;
        const Array<UniquePtr<EffectRuntimeRule>>& rules = set->Effect(effectIndex).rules;
        if (rules.IsEmpty()) {
            return Made::Success(SharedPtr<AttachedRules>{});
        }

        auto made = SharedPtr<AttachedRules>::TryMake(allocator, set, effectIndex, allocator);
        if (!made) {
            return made;
        }

        for (const UniquePtr<EffectRuntimeRule>& rule : rules) {
            auto state = rule->CreateState(allocator);
            if (!state) {
                return Made::Failure(state.Error());
            }

            Entry entry;
            entry.state = Move(state.Value());
            if (auto added = made.Value()->entries.TryPushBack(Move(entry)); !added) {
                return Made::Failure(added.Error());
            }
        }

        return made;
    }

    const EffectRuntimeRule& Rule(usize entry) const noexcept {
        return *effects->Effect(index).rules[entry];
    }

    SharedPtr<const AbilityTemplateSet> effects;
    uint32 index = 0;
    // AbilityEffectTemplate::rules와 짝이 맞는다.
    Array<Entry> entries;
};

} // namespace rocks::detail
