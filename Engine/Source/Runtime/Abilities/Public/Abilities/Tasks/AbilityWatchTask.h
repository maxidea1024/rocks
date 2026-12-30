#pragma once

#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>

namespace rocks {

// 능력 체계의 알림 Event를 듣는 task의 기반이다(Docs/Design/Abilities 7.2절). 파생은 Prepare에서
// watch_에 등록을 넣고, 들을 알림이 오면 Hear를 부른다. WaitEventTask와 같은 것들이 쓴다.
//
// 사용 예:
//   Result<void> WaitShieldTask::Prepare() noexcept { ... watch_ = Move(watch.Value()); ... }
//   void WaitShieldTask::OnEffect(const AbilityEffectEvent& event) noexcept {
//       if (IsShield(event)) { Hear(event); }
//   }
template <class Event>
class AbilityWatchTask : public AbilityTask {
public:
    // 알림은 부르는 동안만 유효하다.
    using Callback = Function<void(const Event&)>;

protected:
    // once면 한 번 듣고 끝난다.
    AbilityWatchTask(Allocator& allocator, Callback&& function, bool once) noexcept
        : AbilityTask(allocator), callback_(Move(function)), once_(once) {
    }

    // 게임의 함수를 부른다. 한 번만 듣는 task면 끝낸다.
    void Hear(const Event& event) noexcept {
        const SharedPtr<GameplayTask> hold = SharedFromThis();
        if (once_) {
            // 함수가 같은 알림을 또 일으켜도 한 번만 듣는다.
            watch_.Reset();
        }

        (void)Notify([&]() noexcept { callback_(event); });
        if (once_) {
            EndTask();
        }
    }

    // 재정의는 기반을 먼저 부른다.
    void OnDestroy(bool ownerFinished) noexcept override {
        AbilityTask::OnDestroy(ownerFinished);
        watch_.Reset();
    }

    AbilityWatchHandle watch_;

private:
    Callback callback_;
    bool once_;
};

} // namespace rocks
