#pragma once

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/Tasks/AbilityWatchTask.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 붙은 효과 하나의 쌓인 수가 바뀔 때마다 부른다(UE UAbilityTask_WaitGameplayEffectStackChange —
// Docs/Design/Abilities 7.2절). 효과가 사라지면 부르지 않고 끝난다. 사라진 것을 들으려면
// WaitEffectRemovedTask를 쓴다.
//
// 사용 예(표식이 셋이 되면 터뜨린다):
//   (void)WaitEffectStacksTask::Start(*this, mark_,
//                                     [this](const AbilityEffectEvent& event) noexcept {
//                                         if (event.stacks >= 3) { Detonate(); }
//                                     });
class ROCKS_ABILITIES_API WaitEffectStacksTask final : public AbilityWatchTask<AbilityEffectEvent> {
public:
    // 알림의 oldStacks가 앞의 수고 stacks가 지금 수다. 오류: 없는 효과면 NotFound, 나머지는
    // AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitEffectStacksTask>>
    Start(Ability& ability, const AbilityEffectHandle& effect, Call&& function) noexcept {
        return StartNew<WaitEffectStacksTask>(ability, Forward<Call>(function), effect);
    }

    // Start만 부른다.
    WaitEffectStacksTask(Allocator& allocator, Callback&& function,
                         const AbilityEffectHandle& effect) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitEffectStacksTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnEffect(const AbilityEffectEvent& event) noexcept;

    AbilityEffectHandle effect_;
};

} // namespace rocks
