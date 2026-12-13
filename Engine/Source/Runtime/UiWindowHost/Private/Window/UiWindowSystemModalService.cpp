#include "UiWindowSystemModalService.h"

#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::ui {

UiWindowSystemModalService::UiWindowSystemModalService(UiWindowSet& windows,
                                                       UiWindow& owner) noexcept
    : windows_(&windows), owner_(&owner) {
}

Result<void> UiWindowSystemModalService::Post(SystemModalTask&& task,
                                              SystemModalDone&& then) noexcept {
    if (!windows_ || !owner_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return windows_->PostSystemModal(*owner_, Move(task), Move(then));
}

void UiWindowSystemModalService::Detach() noexcept {
    windows_ = nullptr;
    owner_ = nullptr;
}

} // namespace rocks::ui
