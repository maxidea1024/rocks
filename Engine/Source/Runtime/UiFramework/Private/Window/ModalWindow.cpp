#include <UiFramework/Window/ModalWindow.h>

#include <UiCore/UiHostServices.h>

namespace rocks::ui {

namespace {

ModalWindowService* FindModalWindowService(const Element& element) noexcept {
    const UiHostServices* host = element.FindUiHostServices();
    return host ? host->ModalWindows().Get() : nullptr;
}

} // namespace

Result<ModalWindowId> OpenModalWindow(const Element& element, ModalWindowRequest&& request,
                                      const SharedPtr<Element>& content) noexcept {
    ModalWindowService* service = FindModalWindowService(element);
    return service ? service->OpenModal(Move(request), content)
                   : Result<ModalWindowId>::Failure(ErrorCode::NotReady);
}

Result<void> CloseModalWindow(const Element& element, ModalWindowId id) noexcept {
    ModalWindowService* service = FindModalWindowService(element);
    return service ? service->CloseModal(id) : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::ui
