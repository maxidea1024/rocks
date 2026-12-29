#include <UiWindowHost/Services/WindowTextInput.h>

namespace rocks::ui {

WindowTextInput::WindowTextInput(platform::Window& window) noexcept : window_(&window) {
}

WindowTextInput::~WindowTextInput() noexcept {
    Detach();
}

void WindowTextInput::Detach() noexcept {
    if (window_ && client_.context) {
        window_->DeactivateTextInput(client_);
    }

    client_.context = nullptr;
    pending_ = nullptr;
    window_ = nullptr;
}

void WindowTextInput::Activate(TextInputContext& context) noexcept {
    if (!window_) {
        return;
    }

    // 플랫폼 문맥 객체는 하나다. 다른 UI 문맥으로 바꿀 때는 먼저 끄고(앞 문맥의 조합을 확정한다)
    // 새로 켠다. 같은 문맥이면 다시 켜기 — IME 허용 여부를 다시 읽는다.
    pending_ = &context;
    if (client_.context && client_.context != &context) {
        const uint32 activation = activations_;
        window_->DeactivateTextInput(client_);
        if (activations_ == activation) {
            client_.context = nullptr;
        }

        // 확정의 처리기가 초점을 또 옮겼으면 나중 것을 따른다.
        if (pending_ != &context || !window_) {
            return;
        }
    }

    pending_ = nullptr;
    client_.context = &context;
    ++activations_;
    window_->ActivateTextInput(client_);
}

void WindowTextInput::Deactivate(TextInputContext& context) noexcept {
    if (pending_ == &context) {
        pending_ = nullptr;
    }

    if (client_.context != &context) {
        return;
    }

    const uint32 activation = activations_;
    if (window_) {
        window_->DeactivateTextInput(client_);
    }

    // 확정의 처리기가 다른 문맥을 켰으면 그대로 둔다.
    if (activations_ == activation) {
        client_.context = nullptr;
    }
}

void WindowTextInput::CancelComposition(TextInputContext& context) noexcept {
    if (window_ && client_.context == &context) {
        window_->CancelTextComposition(client_);
    }
}

void WindowTextInput::NotifyLayoutChanged(TextInputContext& context) noexcept {
    if (window_ && client_.context == &context) {
        window_->NotifyTextInputLayoutChanged(client_);
    }
}

void WindowTextInput::Process(uint32 record) noexcept {
    if (window_) {
        window_->ProcessTextInput(record);
    }
}

} // namespace rocks::ui
