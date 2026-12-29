#include "../Private/InputKeyListener.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 듣기 판정 시험이다(Docs/Design/InputActions 9.5절 — IA6c3): 키보드, 마우스, 휠, 패드 버튼, 축의
// 임계와 기준, 나중에 연결한 패드.
using namespace rocks;
using editor::InputKeyListener;
using input::GamepadAxis;
using input::GamepadAxisKey;
using input::GamepadButton;
using input::InputEvent;
using input::InputKey;

namespace input_key_listener_tests_file {

namespace {

// 패드 하나의 상태를 프레임마다 넣는다.
struct PadBench {
    InputKeyListener listener;
    input::InputState state;
    InputEvent events[input::MaxGamepads];

    PadBench() noexcept {
        for (uint32 index = 0; index < input::MaxGamepads; ++index) {
            events[index].type = input::InputEventType::GamepadState;
            events[index].gamepadIndex = static_cast<uint8>(index);
        }

        listener.Start();
    }

    void Connect(uint32 pad, bool connected) noexcept {
        events[pad].gamepad = {.connected = connected};
    }

    void Hold(uint32 pad, GamepadButton button, bool held) noexcept {
        const uint32 bit = 1u << static_cast<uint32>(button);
        uint32& buttons = events[pad].gamepad.buttons;
        buttons = held ? buttons | bit : buttons & ~bit;
    }

    void Tilt(uint32 pad, GamepadAxis axis, float value) noexcept {
        events[pad].gamepad.axes[static_cast<uint32>(axis)] = value;
    }

    Optional<InputKey> Frame() noexcept {
        state.BeginFrame(Span<const InputEvent>(events, input::MaxGamepads));
        return listener.HearGamepads(state);
    }
};

bool Is(const Optional<InputKey>& heard, InputKey key) noexcept {
    return heard.HasValue() && heard.Value() == key;
}

} // namespace

TEST(InputKeyListener_HearsKeyPresses) {
    const InputKeyListener listener;
    CHECK(
        Is(listener.HearKey(InputEvent::KeyDown(input::Key::W)), InputKey::FromKey(input::Key::W)));
    // 그만두는 키는 없다. Escape와 수정 키도 묶을 수 있다.
    CHECK(Is(listener.HearKey(InputEvent::KeyDown(input::Key::Escape)),
             InputKey::FromKey(input::Key::Escape)));
    CHECK(Is(listener.HearKey(InputEvent::KeyDown(input::Key::LeftShift)),
             InputKey::FromKey(input::Key::LeftShift)));
    CHECK(!listener.HearKey(InputEvent::KeyDown(input::Key::W, true)).HasValue());
    CHECK(!listener.HearKey(InputEvent::KeyUp(input::Key::W)).HasValue());
    CHECK(!listener.HearKey(InputEvent::KeyDown(input::Key::None)).HasValue());
    CHECK(!listener.HearKey(InputEvent::Text('w')).HasValue());
}

TEST(InputKeyListener_HearsMouseButtonsAndWheel) {
    const InputKeyListener listener;
    for (uint32 index = 0; index < input::MouseButtonCount; ++index) {
        const auto button = static_cast<input::MouseButton>(index);
        ui::PointerEvent event{.type = ui::PointerEventType::Down, .position = {}};
        event.button = button;
        CHECK(Is(listener.HearPointer(event), InputKey::FromMouseButton(button)));
        event.type = ui::PointerEventType::Up;
        CHECK(!listener.HearPointer(event).HasValue());
    }

    const InputKey wheelKey = InputKey::FromMouseAxis(input::MouseAxisKey::MouseWheel);
    ui::PointerEvent wheel{.type = ui::PointerEventType::Wheel, .position = {}};
    CHECK(!listener.HearPointer(wheel).HasValue());
    for (const float turned : {1.0f, -1.0f}) {
        wheel.wheel = turned;
        CHECK(Is(listener.HearPointer(wheel), wheelKey));
    }

    CHECK(!listener.HearPointer({.type = ui::PointerEventType::Move, .position = {}}).HasValue());
    ui::PointerEvent touch{.type = ui::PointerEventType::Down, .position = {}};
    touch.source = ui::PointerSource::Touch;
    CHECK(!listener.HearPointer(touch).HasValue());
}

TEST(InputKeyListener_HearsEveryGamepadButton) {
    for (uint32 index = 0; index < input::GamepadButtonCount; ++index) {
        const auto button = static_cast<GamepadButton>(index);
        const uint32 pad = index % input::MaxGamepads;
        PadBench bench;
        bench.Connect(pad, true);
        CHECK(!bench.Frame().HasValue());
        bench.Hold(pad, button, true);
        CHECK(Is(bench.Frame(), InputKey::FromGamepadButton(button)));
        // 누르고 있는 동안 되풀이하지 않는다.
        CHECK(!bench.Frame().HasValue());
    }
}

// 듣기 시작할 때 눌려 있거나 기울어 있던 것은 한 번 돌아온 뒤에만 받는다.
TEST(InputKeyListener_IgnoresWhatWasHeldAtStart) {
    PadBench bench;
    bench.Connect(0, true);
    bench.Hold(0, GamepadButton::South, true);
    bench.Tilt(0, GamepadAxis::LeftTrigger, 1.0f);
    CHECK(!bench.Frame().HasValue());
    CHECK(!bench.Frame().HasValue());
    bench.Hold(0, GamepadButton::South, false);
    bench.Tilt(0, GamepadAxis::LeftTrigger, 0.0f);
    CHECK(!bench.Frame().HasValue());
    bench.Tilt(0, GamepadAxis::LeftTrigger, 0.75f);
    CHECK(Is(bench.Frame(), InputKey::FromGamepadAxis(GamepadAxisKey::LeftTrigger)));
    bench.Hold(0, GamepadButton::South, true);
    CHECK(Is(bench.Frame(), InputKey::FromGamepadButton(GamepadButton::South)));

    // 다시 시작하면 지금 상태가 새 기준이다.
    bench.listener.Start();
    CHECK(!bench.Frame().HasValue());
    CHECK(!bench.Frame().HasValue());
}

TEST(InputKeyListener_AxisNeedsMoreThanTheThreshold) {
    for (uint32 index = 0; index < input::GamepadAxisCount; ++index) {
        const auto axis = static_cast<GamepadAxis>(index);
        const bool trigger = axis == GamepadAxis::LeftTrigger || axis == GamepadAxis::RightTrigger;
        PadBench bench;
        bench.Connect(1, true);
        CHECK(!bench.Frame().HasValue());
        bench.Tilt(1, axis, editor::InputKeyAxisThreshold);
        CHECK(!bench.Frame().HasValue());
        bench.Tilt(1, axis, trigger ? 0.6f : -0.6f);
        CHECK(Is(bench.Frame(), InputKey::FromGamepadAxis(static_cast<GamepadAxisKey>(index))));
    }
}

TEST(InputKeyListener_FurthestAxisWinsAndButtonsGoFirst) {
    PadBench bench;
    bench.Connect(0, true);
    bench.Connect(2, true);
    CHECK(!bench.Frame().HasValue());
    bench.Tilt(0, GamepadAxis::LeftX, 0.6f);
    bench.Tilt(2, GamepadAxis::RightY, -0.9f);
    CHECK(Is(bench.Frame(), InputKey::FromGamepadAxis(GamepadAxisKey::RightY)));
    bench.Hold(2, GamepadButton::Start, true);
    CHECK(Is(bench.Frame(), InputKey::FromGamepadButton(GamepadButton::Start)));
}

// 듣는 동안 연결한 패드는 처음 본 상태가 기준이다. 끊었다 이으면 다시 그렇다.
TEST(InputKeyListener_TakesABaselineFromANewGamepad) {
    PadBench bench;
    CHECK(!bench.Frame().HasValue());
    for (uint32 round = 0; round < 2; ++round) {
        bench.Connect(3, true);
        bench.Hold(3, GamepadButton::Start, true);
        bench.Tilt(3, GamepadAxis::RightX, 1.0f);
        CHECK(!bench.Frame().HasValue());
        bench.Hold(3, GamepadButton::East, true);
        CHECK(Is(bench.Frame(), InputKey::FromGamepadButton(GamepadButton::East)));
        bench.Connect(3, false);
        CHECK(!bench.Frame().HasValue());
    }
}

} // namespace input_key_listener_tests_file
