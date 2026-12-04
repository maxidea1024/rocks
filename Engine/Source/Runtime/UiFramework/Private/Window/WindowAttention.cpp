#include <UiFramework/Window/WindowAttention.h>

namespace rocks::ui {

namespace {

WindowAttentionService* FindWindowAttention(const Element& element) noexcept {
    const UiHostServices* host = element.FindUiHostServices();
    return host ? host->WindowAttention().Get() : nullptr;
}

} // namespace

Result<void> FlashWindow(const Element& element) noexcept {
    WindowAttentionService* service = FindWindowAttention(element);
    return service ? service->FlashTitleBar() : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> DrawWindowAttention(const Element& element, WindowAttentionRequest request) noexcept {
    WindowAttentionService* service = FindWindowAttention(element);
    return service ? service->DrawAttention(request) : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace rocks::ui
