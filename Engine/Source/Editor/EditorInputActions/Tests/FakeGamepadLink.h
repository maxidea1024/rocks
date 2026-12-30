#pragma once

#include "../Private/InputGamepadLink.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Input/InputEvent.h>
#include <Input/InputTypes.h>
#include <Input/MotorValues.h>
#include <TestSupport/Test.h>

// 시험이 상태를 정하고 쓴 모터 값을 적어 두는 패드 접점이다(Docs/Design/InputActions 9.10절).
namespace rocks::input_edit_test {

class FakeGamepadLink final : public editor::InputGamepadLink {
public:
    struct MotorWrite {
        uint32 index = 0;
        input::MotorValues values{};
    };

    explicit FakeGamepadLink(Allocator& allocator) noexcept : writes(allocator) {
    }

    Result<void> Open() noexcept override {
        ++opens;
        if (openError.HasValue()) {
            return Result<void>::Failure(openError.Value());
        }

        if (open) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        open = true;
        state = input::InputState();
        return Result<void>::Success();
    }

    void Close() noexcept override {
        CHECK(open);
        open = false;
    }

    const input::InputState& Poll() noexcept override {
        CHECK(open);
        input::InputEvent events[input::MaxGamepads];
        for (uint32 index = 0; index < input::MaxGamepads; ++index) {
            events[index].type = input::InputEventType::GamepadState;
            events[index].gamepadIndex = static_cast<uint8>(index);
            events[index].gamepad = pads[index];
        }

        state.BeginFrame(Span<const input::InputEvent>(events, input::MaxGamepads));
        return state;
    }

    Result<void> SetMotors(uint32 index, const input::MotorValues& values) noexcept override {
        CHECK(open && index < input::MaxGamepads);
        if (motorError.HasValue()) {
            return Result<void>::Failure(motorError.Value());
        }

        if (!pads[index].connected) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        CHECK(writes.TryPushBack({index, values}));
        return Result<void>::Success();
    }

    input::GamepadSnapshot pads[input::MaxGamepads];
    input::InputState state;
    Array<MotorWrite> writes;
    Optional<ErrorCode> openError;
    Optional<ErrorCode> motorError;
    uint32 opens = 0;
    bool open = false;
};

} // namespace rocks::input_edit_test
