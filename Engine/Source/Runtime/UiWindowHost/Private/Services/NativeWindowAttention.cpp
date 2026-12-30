#include <UiWindowHost/Services/NativeWindowAttention.h>

namespace rocks::ui {

NativeWindowAttention::NativeWindowAttention(platform::Window& window) noexcept : window_(&window) {
}

void NativeWindowAttention::SetTitleBar(const SharedPtr<WindowTitleBar>& bar) noexcept {
    titleBar_ = WeakPtr<WindowTitleBar>(bar);
}

void NativeWindowAttention::Detach() noexcept {
    window_ = nullptr;
    titleBar_ = {};
}

Result<void> NativeWindowAttention::FlashTitleBar() noexcept {
    if (!window_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto bar = titleBar_.Lock();
    return bar ? bar->Flash() : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> NativeWindowAttention::DrawAttention(WindowAttentionRequest request) noexcept {
    if (!window_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    switch (request) {
    case WindowAttentionRequest::UntilActivated:
        return window_->DrawAttention(platform::WindowAttention::UntilActivated);
    case WindowAttentionRequest::Stop:
        return window_->DrawAttention(platform::WindowAttention::Stop);
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
