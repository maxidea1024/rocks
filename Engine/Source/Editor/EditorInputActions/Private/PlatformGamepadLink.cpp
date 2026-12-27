#include "PlatformGamepadLink.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

// 한 번의 Poll은 패드마다 이벤트를 많아야 하나 만든다.
constexpr usize GamepadLinkQueueCapacity = input::MaxGamepads;

} // namespace

PlatformGamepadLink::PlatformGamepadLink(Allocator& allocator) noexcept
    : allocator_(allocator), queue_(allocator) {
}

Result<void> PlatformGamepadLink::Open() noexcept {
    if (backend_) {
        return Result<void>::Success();
    }

    auto backend = platform::GamepadBackend::Create(allocator_);
    if (!backend) {
        return Result<void>::Failure(backend.Error());
    }

    if (auto ready = queue_.TryInitialize(GamepadLinkQueueCapacity); !ready) {
        return ready;
    }

    state_ = input::InputState();
    backend_ = Move(backend.Value());
    return Result<void>::Success();
}

void PlatformGamepadLink::Close() noexcept {
    backend_.Reset();
    queue_.Clear();
    state_ = input::InputState();
}

const input::InputState& PlatformGamepadLink::Poll() noexcept {
    if (backend_) {
        queue_.Clear();
        backend_->Poll(queue_);
        state_.BeginFrame(queue_.Events());
    }

    return state_;
}

} // namespace rocks::editor
