#pragma once

#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/EffectRuleState.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>

namespace rocks::detail {

// 붙은 효과 하나에서 게임 규칙들이 갖는 상태다(Docs/Design/Abilities 5.1절). 규칙을 부르는 동안
// 효과가 떨어지거나 다른 사본으로 바뀔 수 있어 부르는 쪽이 함께 쥔다.
struct EffectRuleStates {
    explicit EffectRuleStates(Allocator& allocator) noexcept : states(allocator) {
    }

    // data의 규칙마다 상태를 만든다. 게임 규칙이 없으면 null이다. 오류: 할당 실패, 규칙이 낸 오류.
    static Result<SharedPtr<EffectRuleStates>> TryMake(const AbilityEffectTemplate& data,
                                                       Allocator& allocator) noexcept {
        using Made = Result<SharedPtr<EffectRuleStates>>;
        if (data.rules.IsEmpty()) {
            return Made::Success(SharedPtr<EffectRuleStates>{});
        }

        auto made = SharedPtr<EffectRuleStates>::TryMake(allocator, allocator);
        if (!made) {
            return made;
        }

        for (const UniquePtr<EffectRuntimeRule>& rule : data.rules) {
            auto state = rule->CreateState(allocator);
            if (!state) {
                return Made::Failure(state.Error());
            }

            if (auto added = made.Value()->states.TryPushBack(Move(state.Value())); !added) {
                return Made::Failure(added.Error());
            }
        }

        return made;
    }

    // AbilityEffectTemplate::rules와 짝이 맞는다. 상태가 없는 규칙은 빈 포인터다.
    Array<UniquePtr<EffectRuleState>> states;
};

} // namespace rocks::detail
