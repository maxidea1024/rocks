#pragma once

#include <Abilities/ConfirmAnswer.h>
#include <Abilities/Tasks/AbilityWatchTask.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 플레이어의 확인이나 취소를 기다린다(UE UAbilityTask_WaitConfirmCancel, …WaitCancel —
// Docs/Design/Abilities 7.2절). 능력을 가진 컴포넌트의 Confirm과 CancelTargeting이 답한다. 한 번
// 부르고 끝난다.
//
// 사용 예(놓을 자리를 확인받는다):
//   (void)WaitConfirmTask::Start(*this, {}, [this](ConfirmAnswer answer) noexcept {
//       if (answer == ConfirmAnswer::Confirmed) { Place(); }
//       (void)End();
//   });
class ROCKS_ABILITIES_API WaitConfirmTask final : public AbilityWatchTask<ConfirmAnswer> {
public:
    struct Options {
        // 참이면 취소만 듣는다. 확인은 이 task가 없는 것처럼 지나간다.
        bool cancelOnly = false;
    };

    // 오류는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitConfirmTask>> Start(Ability& ability, const Options& options,
                                                    Call&& function) noexcept {
        return StartNew<WaitConfirmTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitConfirmTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitConfirmTask";
    }

private:
    Result<void> Prepare() noexcept override;

    Options options_;
};

} // namespace rocks
