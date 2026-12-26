#include <Abilities/Tasks/WaitDelayTask.h>

namespace rocks {

WaitDelayTask::WaitDelayTask(Allocator& allocator, Callback&& function, float seconds) noexcept
    : AbilityTask(allocator), callback_(Move(function)), seconds_(seconds) {
}

Result<void> WaitDelayTask::Prepare() noexcept {
    return SetTimer(seconds_);
}

void WaitDelayTask::OnTimer() noexcept {
    (void)Notify([this]() noexcept { callback_(); });
    EndTask();
}

} // namespace rocks
