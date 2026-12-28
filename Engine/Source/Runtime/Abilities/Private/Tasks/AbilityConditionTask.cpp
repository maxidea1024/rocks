#include <Abilities/Tasks/AbilityConditionTask.h>
#include <Core/Move.h>

namespace rocks {

AbilityConditionTask::AbilityConditionTask(Allocator& allocator, Callback&& function,
                                           bool once) noexcept
    : AbilityTask(allocator), callback_(Move(function)), once_(once) {
}

AbilityConditionTask::~AbilityConditionTask() noexcept = default;

void AbilityConditionTask::Activate() noexcept {
    AbilityTask::Activate();
    Review();
}

void AbilityConditionTask::Review() noexcept {
    // 한 번만 듣는 것은 함수가 상태를 되풀이해 바꿔도 다시 부르지 않는다.
    if (IsFinished() || (once_ && met_)) {
        return;
    }

    const bool holds = Holds();
    if (holds == met_) {
        return;
    }

    met_ = holds;
    if (!holds) {
        return;
    }

    const SharedPtr<GameplayTask> hold = SharedFromThis();
    (void)Notify([this]() noexcept { callback_(); });
    if (once_) {
        EndTask();
    }
}

} // namespace rocks
