#pragma once

#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 능력 자신의 입력을 기다린다(UE UAbilityTask_WaitInputPress, …WaitInputRelease —
// Docs/Design/Abilities 7.2절). 한 번 부르고 끝난다. 능력의 OnInputPressed와 OnInputReleased가
// 먼저다. 그 안에서 시작한 Pressed는 이번 누름을 듣지 않는다.
//
// 사용 예(누르고 있던 만큼 세게 쏜다):
//   (void)WaitInputTask::Start(*this, WaitInputTask::Until::Released,
//                              [this](double seconds) noexcept { Fire(seconds); });
class ROCKS_ABILITIES_API WaitInputTask final : public AbilityTask {
public:
    enum class Until : uint8 {
        // 새로 누르기를 기다린다. 이미 누르고 있으면 뗐다가 다시 눌러야 한다.
        Pressed,
        // 누르고 있기를 기다린다. 이미 누르고 있으면 Start 안에서 부른다.
        Held,
        // 떼기를 기다린다. 누르고 있지 않으면 Start 안에서 부른다. 입력 태그가 없는 능력도 그렇다.
        Released,
    };

    // 기다린 게임 시간(초)이다.
    using Callback = Function<void(double)>;

    // 오류는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitInputTask>> Start(Ability& ability, Until until,
                                                  Call&& function) noexcept {
        return StartNew<WaitInputTask>(ability, Forward<Call>(function), until);
    }

    // Start만 부른다.
    WaitInputTask(Allocator& allocator, Callback&& function, Until until) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitInputTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void Activate() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    // 기다리던 상태면 부르고 끝난다. Pressed면 누른 때에만 부른다.
    void Review() noexcept;

    Callback callback_;
    Until until_;
    double start_ = 0.0;
    AbilityWatchHandle watch_;
};

} // namespace rocks
