#pragma once

#include "InputGamepadLink.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Input/InputEvent.h>
#include <PlatformWindow/Window.h>

namespace rocks::editor {

// platform::GamepadBackend로 읽는 InputGamepadLink다. 여는 동안만 backend를 가진다.
//
// 사용 예:
//   auto link = SharedPtr<PlatformGamepadLink>::TryMake(allocator, allocator);
class PlatformGamepadLink final : public InputGamepadLink {
public:
    explicit PlatformGamepadLink(Allocator& allocator) noexcept;

    Result<void> Open() noexcept override;
    void Close() noexcept override;
    const input::InputState& Poll() noexcept override;
    Result<void> SetMotors(uint32 index, const input::MotorValues& values) noexcept override;

private:
    Allocator& allocator_;
    UniquePtr<platform::GamepadBackend> backend_;
    input::InputQueue queue_;
    input::InputState state_;
};

} // namespace rocks::editor
