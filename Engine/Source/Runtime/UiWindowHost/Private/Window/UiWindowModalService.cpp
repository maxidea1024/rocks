#include "UiWindowModalService.h"

#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::ui {

UiWindowModalService::UiWindowModalService(UiWindowSet& windows, UiWindow& owner) noexcept
    : windows_(&windows), owner_(&owner) {
}

Result<ModalWindowId> UiWindowModalService::OpenModal(ModalWindowRequest&& request,
                                                      const SharedPtr<Element>& content) noexcept {
    if (!windows_ || !owner_) {
        return Result<ModalWindowId>::Failure(ErrorCode::NotFound);
    }

    return windows_->AddModalWindow(Move(request), content, *owner_);
}

Result<void> UiWindowModalService::CloseModal(ModalWindowId id) noexcept {
    return windows_ ? windows_->CloseModalWindow(id) : Result<void>::Failure(ErrorCode::NotFound);
}

void UiWindowModalService::Detach() noexcept {
    windows_ = nullptr;
    owner_ = nullptr;
}

} // namespace rocks::ui
