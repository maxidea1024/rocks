#include "UiWindowChildService.h"

#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::ui {

UiWindowChildService::UiWindowChildService(UiWindowSet& windows, UiWindow& owner) noexcept
    : windows_(&windows), owner_(&owner) {
}

Result<ChildWindowId> UiWindowChildService::OpenChild(ChildWindowRequest&& request,
                                                      const SharedPtr<Element>& content) noexcept {
    if (windows_ == nullptr || owner_ == nullptr) {
        return Result<ChildWindowId>::Failure(ErrorCode::NotFound);
    }

    return windows_->AddChildWindow(Move(request), content, *owner_);
}

Result<void> UiWindowChildService::CloseChild(ChildWindowId id) noexcept {
    return windows_ != nullptr ? windows_->CloseChildWindow(id)
                               : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> UiWindowChildService::RevealChild(ChildWindowId id) noexcept {
    return windows_ != nullptr ? windows_->RevealChildWindow(id)
                               : Result<void>::Failure(ErrorCode::NotFound);
}

void UiWindowChildService::Detach() noexcept {
    windows_ = nullptr;
    owner_ = nullptr;
}

} // namespace rocks::ui
