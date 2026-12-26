#pragma once

#include <Abilities/AbilityTask.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 정한 시간이 지나면 함수를 한 번 부르고 끝난다(UE UAbilityTask_WaitDelay — Docs/Design/Abilities
// 7.2절). 시간은 World의 게임 시간이라 멈추면 함께 멈춘다.
//
// 사용 예(0.5초 모았다가 쏜다):
//   (void)WaitDelayTask::Start(*this, 0.5f, [this]() noexcept { Fire(); });
class ROCKS_ABILITIES_API WaitDelayTask final : public AbilityTask {
public:
    using Callback = Function<void()>;

    // 0초면 다음 프레임이다. 오류: 음수나 유한하지 않은 seconds면 InvalidArgument, 나머지는
    // AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitDelayTask>> Start(Ability& ability, float seconds,
                                                  Call&& function) noexcept {
        return StartNew<WaitDelayTask>(ability, Forward<Call>(function), seconds);
    }

    // Start만 부른다.
    WaitDelayTask(Allocator& allocator, Callback&& function, float seconds) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitDelayTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnTimer() noexcept override;

    Callback callback_;
    float seconds_;
};

} // namespace rocks
