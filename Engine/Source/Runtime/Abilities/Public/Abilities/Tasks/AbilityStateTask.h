#pragma once

#include <Abilities/AbilityStateEnd.h>
#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 능력 안의 이름 붙은 한 구간이다(UE UAbilityTask_StartAbilityState — Docs/Design/Abilities 7.2절).
// 구간이 어떻게 끝나든 함수를 한 번 부르므로 그 구간에 한 일을 되돌리는 자리다. 능력이 끝날 때는
// OnEnd보다 먼저 부르고, 그 안에서는 새 task를 시작하지 못한다. 돌려받은 task의 EndTask를 직접
// 부르면 함수를 부르지 않고 그만둔다.
//
// 사용 예(조준하는 동안만 느리게 걷는다):
//   SlowDown();
//   (void)AbilityStateTask::Start(*this, {.name = aiming},
//                                 [this](AbilityStateEnd) noexcept { WalkNormally(); });
//   ...
//   (void)EndState(aiming);
class ROCKS_ABILITIES_API AbilityStateTask final : public AbilityTask {
public:
    using Callback = Function<void(AbilityStateEnd)>;

    struct Options {
        Name name{};
        // 이 능력의 앞의 상태를 모두 끝내고 시작한다. 앞의 상태의 함수가 또 상태를 시작하면 그것이
        // 이 상태를 끝낸다. 그때 Start가 돌려주는 task는 이미 끝난 것이다.
        bool endCurrent = true;
    };

    // 오류: 빈 이름이면 InvalidArgument, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<AbilityStateTask>> Start(Ability& ability, const Options& options,
                                                     Call&& function) noexcept {
        return StartNew<AbilityStateTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    AbilityStateTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "AbilityStateTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void Activate() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    void Finish() noexcept;

    Callback callback_;
    Options options_;
    AbilityWatchHandle watch_;
    // 함수를 불렀거나 부르고 있다.
    bool told_ = false;
};

} // namespace rocks
