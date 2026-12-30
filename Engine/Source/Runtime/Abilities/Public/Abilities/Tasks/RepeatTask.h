#pragma once

#include <Abilities/AbilityTask.h>
#include <Abilities/Tasks/RepeatStep.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 간격마다 함수를 부르고, 정한 수를 채우면 끝난다(UE UAbilityTask_Repeat — Docs/Design/Abilities
// 7.2절). 첫 번은 Start 안에서 바로 부른다. n번째의 때는 시작에 n × interval을 더한 것이라 오차가
// 쌓이지 않고, 프레임이 느려도 수가 줄지 않는다.
//
// 사용 예(0.1초마다 세 발을 쏘고 끝난다):
//   (void)RepeatTask::Start(*this, {.interval = 0.1f, .count = 3},
//                           [this](const RepeatStep& step) noexcept {
//                               Fire();
//                               if (step.isLast) { (void)End(); }
//                           });
class ROCKS_ABILITIES_API RepeatTask final : public AbilityTask {
public:
    using Callback = Function<void(const RepeatStep&)>;

    struct Options {
        // 초다.
        float interval = 0.0f;
        // 첫 번까지 모두 부르는 수다.
        uint32 count = 0;
    };

    // 오류: count가 0이거나 interval이 AbilityMinimumSeconds보다 짧거나 유한하지 않으면
    // InvalidArgument, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<RepeatTask>> Start(Ability& ability, const Options& options,
                                               Call&& function) noexcept {
        return StartNew<RepeatTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    RepeatTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "RepeatTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void Activate() noexcept override;
    void OnTimer() noexcept override;
    void Step() noexcept;

    Callback callback_;
    Options options_;
    double start_ = 0.0;
    // 부른 수다.
    uint32 done_ = 0;
};

} // namespace rocks
