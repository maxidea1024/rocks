#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectRemoval.h>
#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 붙은 효과 하나가 사라지기를 기다린다(UE UAbilityTask_WaitGameplayEffectRemoved —
// Docs/Design/Abilities 7.2절). 한 번 부르고 끝난다. 이미 없으면 Start 안에서 None으로 부른다.
//
// 사용 예(보호막이 깨지면 끝낸다):
//   (void)WaitEffectRemovedTask::Start(*this, shield_,
//                                      [this](AbilityEffectRemoval) noexcept { (void)End(); });
class ROCKS_ABILITIES_API WaitEffectRemovedTask final : public AbilityTask {
public:
    // 사라진 이유다. 시작할 때 이미 없었으면 None이다.
    using Callback = Function<void(AbilityEffectRemoval)>;

    // effect는 다른 컴포넌트에 붙은 것이어도 된다. 오류: 빈 handle이면 InvalidArgument(즉시 효과는
    // 붙지 않는다), 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitEffectRemovedTask>>
    Start(Ability& ability, const AbilityEffectHandle& effect, Call&& function) noexcept {
        return StartNew<WaitEffectRemovedTask>(ability, Forward<Call>(function), effect);
    }

    // Start만 부른다.
    WaitEffectRemovedTask(Allocator& allocator, Callback&& function,
                          const AbilityEffectHandle& effect) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitEffectRemovedTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void Activate() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    void Finish(AbilityEffectRemoval removal) noexcept;

    Callback callback_;
    AbilityEffectHandle effect_;
    // 시작할 때 이미 없었으면 비었다.
    AbilityWatchHandle watch_;
};

} // namespace rocks
