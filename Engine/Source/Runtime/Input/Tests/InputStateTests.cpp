#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <Input/InputState.h>
#include <Input/TextInputMarker.h>
#include <Input/TouchIndexAllocator.h>
#include <TestSupport/Test.h>
#include <string.h>

using namespace rocks;
namespace input_state_tests_file {

using namespace rocks::input;

namespace {

bool Near(float actual, float expected) noexcept {
    const float difference = actual - expected;
    return difference < 1.0e-4f && difference > -1.0e-4f;
}

template <usize Count>
void Frame(InputState& state, const InputEvent (&events)[Count]) noexcept {
    state.BeginFrame(Span<const InputEvent>(events, Count));
}

void Frame(InputState& state) noexcept {
    state.BeginFrame({});
}

} // namespace

TEST(Input_KeyEdgesLastOneFrameAndRepeatDoesNotPress) {
    InputState state;
    Frame(state, {InputEvent::KeyDown(Key::W)});
    CHECK(state.IsDown(Key::W) && state.WasPressed(Key::W) && !state.WasReleased(Key::W));

    // 자동 반복 down은 눌림을 유지하되 edge를 다시 만들지 않는다.
    Frame(state, {InputEvent::KeyDown(Key::W, true)});
    CHECK(state.IsDown(Key::W) && !state.WasPressed(Key::W));

    Frame(state);
    CHECK(state.IsDown(Key::W) && !state.WasPressed(Key::W));

    Frame(state, {InputEvent::KeyUp(Key::W)});
    CHECK(!state.IsDown(Key::W) && state.WasReleased(Key::W));
    Frame(state);
    CHECK(!state.WasReleased(Key::W));
}

TEST(Input_PressAndReleaseInSameFrameReportsBothEdges) {
    InputState state;
    Frame(state,
          {InputEvent::KeyDown(Key::Space), InputEvent::KeyUp(Key::Space),
           InputEvent::MouseDown(MouseButton::Left), InputEvent::MouseUp(MouseButton::Left)});
    CHECK(state.WasPressed(Key::Space) && state.WasReleased(Key::Space) &&
          !state.IsDown(Key::Space));
    CHECK(state.WasPressed(MouseButton::Left) && state.WasReleased(MouseButton::Left));
    CHECK(!state.IsDown(MouseButton::Left));
}

TEST(Input_UnconsumedEdgesAreNotReplayedAfterIdleFrames) {
    // pause 중에도 BeginFrame은 계속 호출된다. 그 사이에 생긴 edge는 해당 프레임에서 사라진다.
    InputState state;
    Frame(state, {InputEvent::KeyDown(Key::Enter)});
    for (int frame = 0; frame < 5; ++frame) {
        Frame(state);
    }
    CHECK(!state.WasPressed(Key::Enter) && state.IsDown(Key::Enter));
}

TEST(Input_MouseDeltaWheelAndFirstPositionIgnored) {
    InputState state;
    CHECK(!state.HasMousePosition());
    Frame(state, {InputEvent::MouseMove(100.0f, 50.0f)});
    CHECK(state.HasMousePosition() && state.MouseX() == 100.0f && state.MouseY() == 50.0f);
    CHECK(state.MouseDeltaX() == 0.0f && state.MouseDeltaY() == 0.0f);

    Frame(state, {InputEvent::MouseMove(110.0f, 40.0f), InputEvent::MouseMove(115.0f, 45.0f),
                  InputEvent::MouseWheel(1.0f), InputEvent::MouseWheel(-0.5f)});
    CHECK(Near(state.MouseDeltaX(), 15.0f) && Near(state.MouseDeltaY(), -5.0f));
    CHECK(Near(state.MouseWheel(), 0.5f));

    Frame(state);
    CHECK(state.MouseDeltaX() == 0.0f && state.MouseWheel() == 0.0f && state.MouseX() == 115.0f);
}

// 커서 잠금 중 상대 이동은 창이 잰 이동량을 더하고 위치는 잠금 자리다(Docs/Design/UiToolkit
// 51.6절 — UE high precision 마우스). 잠금을 풀면 그 자리에서 위치 차이로 돌아간다.
TEST(Input_RelativeMouseMoveAddsWindowDelta) {
    InputState state;
    Frame(state, {InputEvent::MouseMove(100.0f, 50.0f)});
    Frame(state, {InputEvent::MouseMoveRelative(100.0f, 50.0f, 3.0f, -2.0f),
                  InputEvent::MouseMoveRelative(100.0f, 50.0f, 4.0f, 1.0f)});
    CHECK(Near(state.MouseDeltaX(), 7.0f) && Near(state.MouseDeltaY(), -1.0f));
    CHECK(state.MouseX() == 100.0f && state.MouseY() == 50.0f);
    // 잠금 전 위치를 모르는 첫 상대 이동도 이동량은 준다.
    InputState fresh;
    Frame(fresh, {InputEvent::MouseMoveRelative(10.0f, 10.0f, 2.0f, 5.0f)});
    CHECK(Near(fresh.MouseDeltaX(), 2.0f) && Near(fresh.MouseDeltaY(), 5.0f));
    Frame(state, {InputEvent::MouseMove(120.0f, 60.0f)});
    CHECK(Near(state.MouseDeltaX(), 20.0f) && Near(state.MouseDeltaY(), 10.0f));
}

TEST(Input_FocusLostReleasesEverythingAndResetsMouseDelta) {
    InputState state;
    Frame(state, {InputEvent::KeyDown(Key::A), InputEvent::KeyDown(Key::LeftShift),
                  InputEvent::MouseDown(MouseButton::Right), InputEvent::MouseMove(10.0f, 10.0f)});
    Frame(state, {InputEvent::FocusLost()});
    CHECK(!state.IsDown(Key::A) && state.WasReleased(Key::A));
    CHECK(!state.IsDown(Key::LeftShift) && state.WasReleased(Key::LeftShift));
    CHECK(!state.IsDown(MouseButton::Right) && state.WasReleased(MouseButton::Right));

    // 포커스를 되찾은 뒤 첫 위치는 이동량을 만들지 않는다.
    Frame(state, {InputEvent::MouseMove(500.0f, 500.0f)});
    CHECK(state.MouseDeltaX() == 0.0f && state.MouseX() == 500.0f);
}

// 커서가 창을 나가면 자리를 모른다. 위치 값은 남고, 다시 들어오면 안다.
TEST(Input_MouseLeaveForgetsTheCursorPosition) {
    InputState state;
    InputEvent leave;
    leave.type = InputEventType::MouseLeave;
    Frame(state, {InputEvent::MouseMove(30.0f, 40.0f)});
    Frame(state, {leave});
    CHECK(!state.HasMousePosition() && state.MouseX() == 30.0f && state.MouseY() == 40.0f);
    Frame(state);
    CHECK(!state.HasMousePosition());
    Frame(state, {leave, InputEvent::MouseMove(31.0f, 40.0f)});
    CHECK(state.HasMousePosition() && state.MouseX() == 31.0f);
}

// 사람이 뗀 놓임과 끊긴 놓임을 가린다: 뗌, FocusLost, capture 상실, 이벤트 유실.
TEST(Input_CancelledReleases) {
    InputState state;
    const auto press = [&]() noexcept {
        Frame(state, {InputEvent::KeyDown(Key::A), InputEvent::MouseDown(MouseButton::Left)});
        CHECK(!state.WasCancelled(Key::A) && !state.WasCancelled(MouseButton::Left));
    };
    press();
    Frame(state, {InputEvent::KeyUp(Key::A), InputEvent::MouseUp(MouseButton::Left)});
    CHECK(state.WasReleased(Key::A) && !state.WasCancelled(Key::A));
    CHECK(state.WasReleased(MouseButton::Left) && !state.WasCancelled(MouseButton::Left));

    press();
    Frame(state, {InputEvent::FocusLost()});
    CHECK(state.WasReleased(Key::A) && state.WasCancelled(Key::A));
    CHECK(state.WasReleased(MouseButton::Left) && state.WasCancelled(MouseButton::Left));
    CHECK(!state.WasCancelled(Key::B) && !state.WasCancelled(MouseButton::Right));
    Frame(state);
    CHECK(!state.WasCancelled(Key::A) && !state.WasCancelled(MouseButton::Left));

    // capture 상실은 마우스만 놓는다.
    press();
    Frame(state, {InputEvent::CaptureLost()});
    CHECK(state.IsDown(Key::A) && !state.WasCancelled(Key::A));
    CHECK(state.WasCancelled(MouseButton::Left));
    Frame(state, {InputEvent::MouseDown(MouseButton::Left)});
    state.BeginFrame(Span<const InputEvent>(), true);
    CHECK(state.WasCancelled(Key::A) && state.WasCancelled(MouseButton::Left));
}

TEST(Input_TextIsCollectedPerFrameWithLimit) {
    InputState state;
    InputEvent events[InputState::MaxTextPerFrame + 3];
    for (uint32 index = 0; index < InputState::MaxTextPerFrame + 3; ++index) {
        events[index] = InputEvent::Text(0xAC00 + index);
    }
    Frame(state, events);
    CHECK(state.Text().Size() == InputState::MaxTextPerFrame);
    CHECK(state.Text()[0] == 0xAC00);
    Frame(state);
    CHECK(state.Text().Size() == 0);
}

TEST(Input_GamepadButtonsEdgesDeadZoneAndDisconnect) {
    InputState state;
    GamepadSnapshot pad;
    pad.connected = true;
    pad.buttons = 1u << static_cast<uint32>(GamepadButton::South);
    pad.axes[static_cast<uint32>(GamepadAxis::LeftX)] = 0.1f; // 데드존 안
    pad.axes[static_cast<uint32>(GamepadAxis::RightX)] = 1.0f;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftTrigger)] = 1.0f;
    Frame(state, {InputEvent::Gamepad(1, pad)});
    CHECK(state.IsGamepadConnected(1) && !state.IsGamepadConnected(0));
    CHECK(state.WasPressed(1, GamepadButton::South) && state.IsDown(1, GamepadButton::South));
    CHECK(state.GamepadAxisValue(1, GamepadAxis::LeftX) == 0.0f);
    CHECK(Near(state.GamepadAxisValue(1, GamepadAxis::RightX), 1.0f));
    CHECK(Near(state.GamepadAxisValue(1, GamepadAxis::LeftTrigger), 1.0f));

    // 데드존 경계 밖은 [0, 1]로 다시 늘린다: 반지름 (1 + d) / 2는 0.5가 된다.
    const float half = (1.0f + GamepadDeadZone{}.leftStick) * 0.5f;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftX)] = half;
    Frame(state, {InputEvent::Gamepad(1, pad)});
    CHECK(Near(state.GamepadAxisValue(1, GamepadAxis::LeftX), 0.5f));
    CHECK(!state.WasPressed(1, GamepadButton::South));

    GamepadSnapshot disconnected;
    Frame(state, {InputEvent::Gamepad(1, disconnected)});
    CHECK(!state.IsGamepadConnected(1));
    CHECK(state.WasReleased(1, GamepadButton::South));
    CHECK(state.GamepadAxisValue(1, GamepadAxis::RightX) == 0.0f);

    // 범위 밖 index는 무시한다.
    Frame(state, {InputEvent::Gamepad(MaxGamepads, pad)});
    CHECK(!state.IsGamepadConnected(MaxGamepads));
}

TEST(Input_QueueHasFixedCapacityAndCountsDrops) {
    SystemAllocator allocator;
    InputQueue queue(allocator);
    CHECK(!queue.Push(InputEvent::KeyDown(Key::A)));
    CHECK(queue.TryInitialize(0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(queue.TryInitialize(2));
    CHECK(queue.Push(InputEvent::KeyDown(Key::A)));
    CHECK(queue.Push(InputEvent::KeyUp(Key::A)));
    CHECK(!queue.Push(InputEvent::KeyDown(Key::B)));
    CHECK(queue.Events().Size() == 2 && queue.DroppedCount() == 2);
    queue.Clear();
    CHECK(queue.Events().Size() == 0 && queue.Push(InputEvent::KeyDown(Key::B)));
}

// 대상 큐가 차도 IME 마커는 잃지 않는다. 넣지 못한 것 가운데 가장 나중 번호 하나가 남아 다음에
// 넘어간다. 다른 이벤트의 유실은 그대로 센다.
TEST(Input_QueueDrainKeepsTheNewestTextInputMarker) {
    SystemAllocator allocator;
    InputQueue source(allocator);
    InputQueue target(allocator);
    REQUIRE(source.TryInitialize(8));
    REQUIRE(target.TryInitialize(2));
    CHECK(source.Push(InputEvent::KeyDown(Key::A)));
    CHECK(source.Push(InputEvent::TextInputMethod(3)));
    CHECK(source.Push(InputEvent::TextInputMethod(5)));
    CHECK(source.Push(InputEvent::KeyUp(Key::A)));
    // 뒤늦게 넣은 앞 번호의 마커다.
    CHECK(source.Push(InputEvent::TextInputMethod(4)));
    source.DrainTo(target);
    REQUIRE(target.Events().Size() == 2);
    CHECK(target.Events()[1].textInputRecord == 3);
    CHECK(target.DroppedCount() == 1);
    REQUIRE(source.Events().Size() == 1);
    CHECK(source.Events()[0].type == InputEventType::TextInputMethod);
    CHECK(source.Events()[0].textInputRecord == 5);

    // 다음 이벤트보다 먼저 넘어가고, 넘긴 뒤에는 남지 않는다.
    target.Clear();
    CHECK(source.Push(InputEvent::KeyDown(Key::B)));
    source.DrainTo(target);
    REQUIRE(target.Events().Size() == 2);
    CHECK(target.Events()[0].textInputRecord == 5);
    CHECK(target.Events()[1].key == Key::B);
    CHECK(target.DroppedCount() == 1 && source.Events().Size() == 0);
}

// 가장 나중 번호는 배치 안의 순서가 아니라 번호로 고르고, 번호가 한 바퀴 돌아도 맞다.
TEST(Input_NewestTextInputRecordComparesRecordNumbers) {
    CHECK(!NewestTextInputRecord({}));
    const InputEvent keys[] = {InputEvent::KeyDown(Key::A)};
    CHECK(!NewestTextInputRecord(keys));
    const InputEvent late[] = {InputEvent::TextInputMethod(7), InputEvent::KeyDown(Key::A),
                               InputEvent::TextInputMethod(6)};
    const auto newest = NewestTextInputRecord(late);
    REQUIRE(newest);
    CHECK(*newest == 7);
    const InputEvent wrapped[] = {InputEvent::TextInputMethod(1),
                                  InputEvent::TextInputMethod(0xFFFFFFFFu)};
    const auto afterWrap = NewestTextInputRecord(wrapped);
    REQUIRE(afterWrap);
    CHECK(*afterWrap == 1);
    CHECK(IsTextInputRecordAtOrBefore(4, 4) && !IsTextInputRecordAtOrBefore(5, 4));
}

TEST(Input_KeyNamesCoverEveryKey) {
    CHECK(strcmp(KeyName(Key::W), "W") == 0);
    CHECK(strcmp(KeyName(Key::NumpadEnter), "NumpadEnter") == 0);
    CHECK(strcmp(KeyName(Key::Count), "Unknown") == 0);
}

TEST(Input_RepeatDownForReleasedKeyCountsAsPress) {
    // 키를 누른 채 포커스를 되찾으면 OS의 첫 down이 반복 표시로 온다. 눌림·뗌 edge가 짝을 이뤄야
    // 한다.
    InputState state;
    Frame(state, {InputEvent::KeyDown(Key::W, true)});
    CHECK(state.IsDown(Key::W) && state.WasPressed(Key::W));
    Frame(state, {InputEvent::KeyUp(Key::W)});
    CHECK(state.WasReleased(Key::W));
}

// 화면 터치 조작의 패드 값(TouchInput 5.3절 TD20)은 실제 패드 상태에 겹친다: 버튼은 합집합이고
// 고른 축만 대신한다. 어느 쪽이 먼저 놓아도 다른 쪽이 누르는 동안은 눌림이 이어진다.
TEST(Input_VirtualGamepadOverlaysDevice) {
    constexpr uint8 Pad = 1;
    constexpr uint32 South = 1u << static_cast<uint32>(GamepadButton::South);
    constexpr uint32 East = 1u << static_cast<uint32>(GamepadButton::East);
    constexpr uint32 LeftX = static_cast<uint32>(GamepadAxis::LeftX);
    constexpr uint32 RightX = static_cast<uint32>(GamepadAxis::RightX);
    InputState state;
    GamepadSnapshot device;
    device.connected = true;
    device.buttons = South;
    device.axes[LeftX] = -1.0f;
    device.axes[RightX] = 1.0f;
    GamepadSnapshot overlay;
    overlay.connected = true;
    overlay.buttons = South | East;
    overlay.axes[LeftX] = 1.0f;
    // 고르지 않은 축의 값은 쓰지 않는다.
    overlay.axes[RightX] = -1.0f;
    Frame(state, {InputEvent::Gamepad(Pad, device),
                  InputEvent::VirtualGamepad(Pad, overlay, 1u << LeftX)});
    CHECK(state.WasPressed(Pad, GamepadButton::South) &&
          state.WasPressed(Pad, GamepadButton::East));
    CHECK(Near(state.GamepadAxisRawValue(Pad, GamepadAxis::LeftX), 1.0f));
    CHECK(Near(state.GamepadAxisValue(Pad, GamepadAxis::RightX), 1.0f));
    CHECK(!state.IsGamepadConnected(0));

    // 실제 패드 폴링은 겹친 값을 지우지 않는다. 실제 단추를 놓아도 화면 단추가 눌려 있다.
    device.buttons = 0;
    Frame(state, {InputEvent::Gamepad(Pad, device)});
    CHECK(state.IsDown(Pad, GamepadButton::South) && !state.WasReleased(Pad, GamepadButton::South));
    CHECK(Near(state.GamepadAxisRawValue(Pad, GamepadAxis::LeftX), 1.0f));

    // 겹치기를 끝내면 버튼이 놓이고 축은 실제 값으로 돌아간다.
    Frame(state, {InputEvent::VirtualGamepad(Pad, GamepadSnapshot{}, 0)});
    CHECK(state.WasReleased(Pad, GamepadButton::South) &&
          state.WasReleased(Pad, GamepadButton::East));
    CHECK(Near(state.GamepadAxisRawValue(Pad, GamepadAxis::LeftX), -1.0f));
    CHECK(state.IsGamepadConnected(Pad));
}

// 실제 패드가 없어도 화면 조작이 값을 내는 동안은 연결된 패드다. 포커스를 잃으면 화면 조작만 놓고
// 실제 패드는 그대로 둔다(폴링이 다시 알린다).
TEST(Input_VirtualGamepadWithoutDevice) {
    constexpr uint8 Alone = 0;
    constexpr uint8 Both = 2;
    constexpr uint32 South = 1u << static_cast<uint32>(GamepadButton::South);
    constexpr uint32 East = 1u << static_cast<uint32>(GamepadButton::East);
    constexpr uint32 LeftY = static_cast<uint32>(GamepadAxis::LeftY);
    InputState state;
    GamepadSnapshot overlay;
    overlay.connected = true;
    overlay.buttons = South;
    overlay.axes[LeftY] = 1.0f;
    GamepadSnapshot device;
    device.connected = true;
    device.buttons = East;
    Frame(state, {InputEvent::VirtualGamepad(Alone, overlay, 1u << LeftY),
                  InputEvent::Gamepad(Both, device),
                  InputEvent::VirtualGamepad(Both, overlay, 1u << LeftY)});
    CHECK(state.IsGamepadConnected(Alone) && state.IsDown(Alone, GamepadButton::South));
    CHECK(Near(state.GamepadAxisRawValue(Alone, GamepadAxis::LeftY), 1.0f));

    // 연결이 끊긴 실제 패드의 알림은 화면 조작을 끊지 않는다.
    Frame(state, {InputEvent::Gamepad(Alone, GamepadSnapshot{})});
    CHECK(state.IsGamepadConnected(Alone) && state.IsDown(Alone, GamepadButton::South));

    Frame(state, {InputEvent::FocusLost()});
    CHECK(!state.IsGamepadConnected(Alone) && state.WasReleased(Alone, GamepadButton::South));
    CHECK(state.GamepadAxisRawValue(Alone, GamepadAxis::LeftY) == 0.0f);
    CHECK(state.WasReleased(Both, GamepadButton::South));
    CHECK(state.IsDown(Both, GamepadButton::East) && state.IsGamepadConnected(Both));

    // 사건을 잃었을 때도 같다.
    Frame(state, {InputEvent::VirtualGamepad(Alone, overlay, 0)});
    REQUIRE(state.IsDown(Alone, GamepadButton::South));
    state.BeginFrame(Span<const InputEvent>(), true);
    CHECK(state.WasReleased(Alone, GamepadButton::South));

    // 같은 묶음에서 포커스를 잃은 뒤에 온 화면 조작은 새 누름이다.
    Frame(state, {InputEvent::VirtualGamepad(Alone, overlay, 0)});
    Frame(state, {InputEvent::FocusLost(), InputEvent::VirtualGamepad(Alone, overlay, 0)});
    CHECK(state.IsDown(Alone, GamepadButton::South) &&
          state.WasReleased(Alone, GamepadButton::South));
    // 사건을 잃은 묶음은 남은 사건을 먼저 넣고 마지막에 모두 놓는다.
    const InputEvent late[] = {InputEvent::VirtualGamepad(Alone, overlay, 0)};
    state.BeginFrame(Span<const InputEvent>(late, 1), true);
    CHECK(!state.IsDown(Alone, GamepadButton::South) && !state.IsGamepadConnected(Alone));

    // 범위 밖 번호는 무시한다.
    Frame(state, {InputEvent::VirtualGamepad(MaxGamepads, overlay, 0)});
    CHECK(!state.IsGamepadConnected(MaxGamepads));
}

// 원시 축은 dead zone 전 값이다. 비유한 값은 0, 연결 해제·범위 밖 패드·축은 0이다.
TEST(Input_GamepadRawAxesBeforeDeadZone) {
    InputState state;
    const float zero = 0.0f;
    GamepadSnapshot pad;
    pad.connected = true;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftX)] = 0.1f;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftY)] = zero / zero;
    pad.axes[static_cast<uint32>(GamepadAxis::RightTrigger)] = 1.0f / zero;
    Frame(state, {InputEvent::Gamepad(2, pad)});
    CHECK(state.GamepadAxisValue(2, GamepadAxis::LeftX) == 0.0f);
    CHECK(state.GamepadAxisRawValue(2, GamepadAxis::LeftX) == 0.1f);
    CHECK(state.GamepadAxisRawValue(2, GamepadAxis::LeftY) == 0.0f);
    CHECK(state.GamepadAxisRawValue(2, GamepadAxis::RightTrigger) == 0.0f);
    CHECK(state.GamepadAxisRawValue(MaxGamepads, GamepadAxis::LeftX) == 0.0f);
    CHECK(state.GamepadAxisRawValue(2, GamepadAxis::Count) == 0.0f);
    CHECK(state.GamepadAxisRawValue(1, GamepadAxis::LeftX) == 0.0f);
    GamepadSnapshot disconnected;
    Frame(state, {InputEvent::Gamepad(2, disconnected)});
    CHECK(state.GamepadAxisRawValue(2, GamepadAxis::LeftX) == 0.0f);
}

TEST(Input_DeadZoneRejectsOutOfRangeValues) {
    InputState state;
    const float zero = 0.0f;
    GamepadDeadZone bad;
    bad.leftStick = -0.1f;
    CHECK(state.SetGamepadDeadZone(bad).Error() == ErrorCode::InvalidArgument);
    bad = {};
    bad.trigger = 1.0f;
    CHECK(state.SetGamepadDeadZone(bad).Error() == ErrorCode::InvalidArgument);
    bad = {};
    bad.rightStick = zero / zero;
    CHECK(state.SetGamepadDeadZone(bad).Error() == ErrorCode::InvalidArgument);
    GamepadDeadZone none{0.0f, 0.0f, 0.0f};
    REQUIRE(state.SetGamepadDeadZone(none));
    GamepadSnapshot pad;
    pad.connected = true;
    pad.axes[static_cast<uint32>(GamepadAxis::LeftX)] = 0.05f;
    Frame(state, {InputEvent::Gamepad(0, pad)});
    CHECK(Near(state.GamepadAxisValue(0, GamepadAxis::LeftX), 0.05f));
}
} // namespace input_state_tests_file

namespace input_touch_tests_file {

using namespace rocks::input;

namespace {

template <usize Count>
void Frame(InputState& state, const InputEvent (&events)[Count], bool lost = false) noexcept {
    state.BeginFrame(Span<const InputEvent>(events, Count), lost);
}

void Frame(InputState& state, bool lost = false) noexcept {
    state.BeginFrame({}, lost);
}

} // namespace

// 터치 edge는 한 프레임만 참이고, 위치·시작 위치·이동량·압력을
// 기록한다(Docs/Design/TouchInput.ko.md 3.3절).
TEST(Input_TouchBeganMovedEndedEdges) {
    InputState state;
    Frame(state, {InputEvent::TouchBegan(2, 10.0f, 20.0f, 0.5f, true)});
    CHECK(state.IsTouchDown(2) && state.WasTouchBegan(2) && !state.WasTouchEnded(2));
    CHECK(state.TouchX(2) == 10.0f && state.TouchY(2) == 20.0f && state.TouchStartX(2) == 10.0f);
    CHECK(state.TouchForce(2) == 0.5f && state.TouchHasForce(2) && state.TouchCount() == 1);
    Frame(state,
          {InputEvent::TouchMoved(2, 15.0f, 18.0f), InputEvent::TouchMoved(2, 17.0f, 25.0f)});
    CHECK(!state.WasTouchBegan(2) && state.TouchDeltaX(2) == 7.0f && state.TouchDeltaY(2) == 5.0f);
    CHECK(state.TouchStartX(2) == 10.0f && state.TouchStartY(2) == 20.0f);
    // 압력을 모르는 이동이면 1.0이고 지원 표지가 꺼진다.
    CHECK(state.TouchForce(2) == 1.0f && !state.TouchHasForce(2));
    Frame(state, {InputEvent::TouchEnded(2, 18.0f, 25.0f)});
    CHECK(!state.IsTouchDown(2) && state.WasTouchEnded(2) && !state.WasTouchCancelled(2));
    CHECK(state.TouchX(2) == 18.0f && state.TouchCount() == 0);
    Frame(state);
    CHECK(!state.WasTouchEnded(2) && state.TouchDeltaX(2) == 0.0f);
}

// 한 프레임에 시작과 끝이 모두 오면 둘 다 참이고 끝난 상태다. 범위 밖 번호·NaN 위치는 무시한다.
TEST(Input_TouchBeganAndEndedInOneFrameAndInvalidEvents) {
    InputState state;
    Frame(state, {InputEvent::TouchBegan(0, 1.0f, 1.0f), InputEvent::TouchEnded(0, 2.0f, 1.0f)});
    CHECK(state.WasTouchBegan(0) && state.WasTouchEnded(0) && !state.IsTouchDown(0));
    volatile float zero = 0.0f;
    const float notANumber = zero / zero;
    Frame(state, {InputEvent::TouchBegan(static_cast<uint8>(MaxTouches), 1.0f, 1.0f),
                  InputEvent::TouchBegan(1, notANumber, 1.0f)});
    CHECK(state.TouchCount() == 0 && !state.WasTouchBegan(1));
    CHECK(!state.IsTouchDown(MaxTouches) && !state.WasTouchBegan(MaxTouches + 5));
}

// 시작 없이 오는 이동·끝은 무시한다(require-release).
TEST(Input_TouchWithoutBeganIsIgnored) {
    InputState state;
    Frame(state, {InputEvent::TouchMoved(3, 5.0f, 5.0f), InputEvent::TouchEnded(3, 6.0f, 6.0f)});
    CHECK(!state.IsTouchDown(3) && !state.WasTouchEnded(3) && state.TouchX(3) == 0.0f);
}

// 포커스 상실과 큐 손실은 닿아 있는 손가락을 모두 취소된 끝으로 만들고, 그 뒤의 이동·끝은 무시한다.
TEST(Input_TouchFocusLostAndQueueLossCancel) {
    InputState state;
    Frame(state, {InputEvent::TouchBegan(0, 1.0f, 1.0f), InputEvent::TouchBegan(1, 2.0f, 2.0f)});
    Frame(state, {InputEvent::FocusLost()});
    CHECK(state.WasTouchEnded(0) && state.WasTouchCancelled(0) && state.WasTouchCancelled(1));
    CHECK(state.TouchCount() == 0);

    Frame(state, {InputEvent::TouchBegan(4, 1.0f, 1.0f), InputEvent::KeyDown(Key::W)});
    Frame(state, true);
    CHECK(state.WasTouchEnded(4) && state.WasTouchCancelled(4) && !state.IsTouchDown(4));
    CHECK(!state.IsDown(Key::W) && state.WasReleased(Key::W));
    // 버려진 뗌 뒤에 OS가 보낸 이동·끝은 시작이 없으므로 무시한다.
    Frame(state, {InputEvent::TouchMoved(4, 9.0f, 9.0f), InputEvent::TouchEnded(4, 9.0f, 9.0f)});
    CHECK(!state.WasTouchEnded(4) && state.TouchX(4) == 1.0f);
    Frame(state, {InputEvent::TouchBegan(4, 3.0f, 3.0f)});
    CHECK(state.WasTouchBegan(4) && state.IsTouchDown(4));
}

// 마우스로 터치 흉내: 왼쪽 버튼이 손가락 0이 되고 그 버튼의 마우스 edge는 없다. 다른 버튼은
// 그대로다.
TEST(Input_MouseTouchEmulation) {
    InputState state;
    state.SetMouseTouchEmulation(true);
    Frame(state, {InputEvent::MouseMove(30.0f, 40.0f), InputEvent::MouseDown(MouseButton::Left)});
    CHECK(state.WasTouchBegan(0) && state.TouchX(0) == 30.0f && state.TouchY(0) == 40.0f);
    CHECK(!state.WasPressed(MouseButton::Left) && !state.IsDown(MouseButton::Left));
    Frame(state, {InputEvent::MouseMove(35.0f, 40.0f), InputEvent::MouseDown(MouseButton::Right)});
    CHECK(state.TouchDeltaX(0) == 5.0f && state.WasPressed(MouseButton::Right));
    CHECK(state.MouseX() == 35.0f);
    Frame(state, {InputEvent::MouseUp(MouseButton::Left)});
    CHECK(state.WasTouchEnded(0) && !state.WasTouchCancelled(0) &&
          !state.WasReleased(MouseButton::Left));

    // 흉내를 끄면 흉내 중이던 터치는 다음 프레임에 취소로 끝나고, 왼쪽 버튼은 다시 마우스다.
    Frame(state, {InputEvent::MouseDown(MouseButton::Left)});
    state.SetMouseTouchEmulation(false);
    Frame(state, {InputEvent::MouseDown(MouseButton::Left)});
    CHECK(state.WasTouchEnded(0) && state.WasTouchCancelled(0) &&
          state.WasPressed(MouseButton::Left));
}

// 숨긴 키는 눌림도 edge도 없고 다른 키는 그대로다. 원본은 바뀌지 않는다.
TEST(Input_HideKey) {
    InputState state;
    Frame(state, {InputEvent::KeyDown(Key::A), InputEvent::KeyDown(Key::B)});
    InputState copy = state;
    copy.Hide(Key::A);
    CHECK(!copy.IsDown(Key::A) && !copy.WasPressed(Key::A));
    CHECK(copy.IsDown(Key::B) && copy.WasPressed(Key::B));
    CHECK(state.IsDown(Key::A) && state.WasPressed(Key::A));
    Frame(state, {InputEvent::KeyUp(Key::A)});
    copy = state;
    copy.Hide(Key::A);
    CHECK(!copy.WasReleased(Key::A) && state.WasReleased(Key::A));
    copy.Hide(static_cast<Key>(255));
    CHECK(copy.IsDown(Key::B));
}

// 가로채기 시작하는 프레임이다. 누르고 있던 것은 떼이고, 이번에 처음 누른 것은 없던 일이 된다.
TEST(Input_ReleaseHeld) {
    InputState state;
    GamepadSnapshot pad;
    pad.connected = true;
    pad.buttons = 1u << static_cast<uint32>(GamepadButton::South);
    pad.axes[static_cast<uint32>(GamepadAxis::LeftX)] = 1.0f;
    Frame(state, {InputEvent::KeyDown(Key::W), InputEvent::KeyDown(Key::A),
                  InputEvent::KeyDown(Key::D), InputEvent::MouseDown(MouseButton::Left),
                  InputEvent::Gamepad(0, pad), InputEvent::TouchBegan(0, 1.0f, 1.0f),
                  InputEvent::TouchBegan(1, 2.0f, 2.0f), InputEvent::MouseMove(10.0f, 20.0f)});
    pad.buttons |= 1u << static_cast<uint32>(GamepadButton::North);
    // W는 누른 채, A는 뗌, D는 뗐다가 다시 누름, S는 새로 누름, E는 눌렀다 뗌이다.
    Frame(state,
          {InputEvent::KeyUp(Key::A), InputEvent::KeyUp(Key::D), InputEvent::KeyDown(Key::D),
           InputEvent::KeyDown(Key::S), InputEvent::KeyDown(Key::E), InputEvent::KeyUp(Key::E),
           InputEvent::Gamepad(0, pad), InputEvent::TouchEnded(1, 2.0f, 2.0f),
           InputEvent::TouchBegan(2, 3.0f, 3.0f), InputEvent::MouseMove(15.0f, 20.0f),
           InputEvent::MouseWheel(1.0f), InputEvent::Text('s')});
    state.ReleaseHeld();
    CHECK(state.WasReleased(Key::W) && state.WasReleased(Key::A) && state.WasReleased(Key::D));
    CHECK(!state.WasReleased(Key::S) && !state.WasReleased(Key::E));
    for (const Key key : {Key::W, Key::A, Key::D, Key::S, Key::E}) {
        CHECK(!state.IsDown(key) && !state.WasPressed(key));
    }

    CHECK(state.WasReleased(MouseButton::Left) && !state.IsDown(MouseButton::Left));
    CHECK(state.WasReleased(0, GamepadButton::South));
    CHECK(!state.IsDown(0, GamepadButton::South) && !state.IsDown(0, GamepadButton::North));
    CHECK(!state.WasPressed(0, GamepadButton::North) &&
          !state.WasReleased(0, GamepadButton::North));
    CHECK(state.IsGamepadConnected(0) && state.GamepadAxisValue(0, GamepadAxis::LeftX) == 0.0f);
    CHECK(state.GamepadAxisRawValue(0, GamepadAxis::LeftX) == 0.0f);
    CHECK(state.WasTouchEnded(0) && state.WasTouchCancelled(0));
    CHECK(state.WasTouchEnded(1) && !state.WasTouchCancelled(1));
    CHECK(!state.WasTouchBegan(2) && !state.WasTouchEnded(2) && state.TouchCount() == 0);
    CHECK(state.MouseX() == 15.0f && state.MouseDeltaX() == 0.0f && state.MouseWheel() == 0.0f);
    CHECK(state.Text().IsEmpty());
}

// 비운 사본에는 장치의 상태만 남는다. 원본은 다음 프레임에 이어진다.
TEST(Input_HideAll) {
    InputState state;
    GamepadSnapshot pad;
    pad.connected = true;
    pad.buttons = 1u << static_cast<uint32>(GamepadButton::South);
    Frame(state, {InputEvent::KeyDown(Key::W), InputEvent::MouseDown(MouseButton::Right),
                  InputEvent::Gamepad(1, pad), InputEvent::TouchBegan(0, 1.0f, 1.0f),
                  InputEvent::MouseMove(10.0f, 20.0f), InputEvent::Text('w')});
    InputState copy = state;
    copy.HideAll();
    CHECK(!copy.IsDown(Key::W) && !copy.WasPressed(Key::W) && !copy.WasReleased(Key::W));
    CHECK(!copy.IsDown(MouseButton::Right) && !copy.WasReleased(MouseButton::Right));
    CHECK(!copy.IsDown(1, GamepadButton::South) && copy.IsGamepadConnected(1));
    CHECK(!copy.WasTouchBegan(0) && !copy.WasTouchEnded(0) && copy.Text().IsEmpty());
    CHECK(copy.HasMousePosition() && copy.MouseY() == 20.0f);
    CHECK(state.IsDown(Key::W) && state.IsTouchDown(0));
}

// 끈 뒤에는 누르고 있던 것만 뗄 때까지 숨긴다.
TEST(Input_HideHeld) {
    InputState state;
    GamepadSnapshot pad;
    pad.connected = true;
    pad.buttons = 1u << static_cast<uint32>(GamepadButton::South);
    Frame(state,
          {InputEvent::KeyDown(Key::W), InputEvent::KeyDown(Key::A), InputEvent::KeyDown(Key::D),
           InputEvent::MouseDown(MouseButton::Left), InputEvent::Gamepad(0, pad),
           InputEvent::TouchBegan(0, 1.0f, 1.0f), InputEvent::TouchBegan(1, 1.0f, 1.0f)});
    InputState held = state;
    // A는 뗐다가 다시 누르고 D는 뗐다가 눌렀다 뗀다. S는 처음 누른다. 손가락 1은 다시 닿는다.
    Frame(state,
          {InputEvent::KeyUp(Key::A), InputEvent::KeyDown(Key::A), InputEvent::KeyUp(Key::D),
           InputEvent::KeyDown(Key::D), InputEvent::KeyUp(Key::D), InputEvent::KeyDown(Key::S),
           InputEvent::TouchEnded(1, 1.0f, 1.0f), InputEvent::TouchBegan(1, 5.0f, 5.0f)});
    InputState game = state;
    game.HideHeld(held);
    CHECK(!game.IsDown(Key::W) && !game.WasReleased(Key::W));
    CHECK(game.IsDown(Key::A) && game.WasPressed(Key::A) && !game.WasReleased(Key::A));
    CHECK(!game.IsDown(Key::D) && game.WasPressed(Key::D) && game.WasReleased(Key::D));
    CHECK(game.IsDown(Key::S) && game.WasPressed(Key::S));
    CHECK(!game.IsDown(MouseButton::Left) && !game.IsDown(0, GamepadButton::South));
    CHECK(!game.IsTouchDown(0) && !game.WasTouchEnded(0));
    CHECK(game.IsTouchDown(1) && game.WasTouchBegan(1) && !game.WasTouchEnded(1));

    // 떼는 프레임의 뗌도 숨긴다. A의 뗌은 게임이 본 눌림의 짝이므로 보인다.
    pad.buttons = 0;
    Frame(state, {InputEvent::KeyUp(Key::W), InputEvent::KeyUp(Key::A),
                  InputEvent::MouseUp(MouseButton::Left), InputEvent::Gamepad(0, pad),
                  InputEvent::TouchEnded(0, 1.0f, 1.0f)});
    game = state;
    game.HideHeld(held);
    CHECK(!game.WasReleased(Key::W) && game.WasReleased(Key::A));
    CHECK(!game.WasReleased(MouseButton::Left) && !game.WasReleased(0, GamepadButton::South));
    CHECK(!game.WasTouchEnded(0));

    Frame(state, {InputEvent::KeyDown(Key::W), InputEvent::MouseDown(MouseButton::Left)});
    game = state;
    game.HideHeld(held);
    CHECK(game.IsDown(Key::W) && game.WasPressed(Key::W) && game.WasPressed(MouseButton::Left));
}

// 손가락 번호 배정: 가장 작은 빈 번호, 끝난 번호는 EndFrame까지 잡아 둠, 11번째는 버림.
TEST(Input_TouchIndexAllocator) {
    TouchIndexAllocator allocator;
    CHECK(allocator.Acquire(1000) == 0 && allocator.Acquire(2000) == 1 &&
          allocator.Acquire(1000) == 0);
    CHECK(allocator.Release(1000) == 0 && allocator.Find(1000) == NoTouchIndex);
    // 끝난 0번은 프레임 경계 전에 다시 주지 않는다.
    CHECK(allocator.Acquire(3000) == 2);
    allocator.EndFrame();
    CHECK(allocator.Acquire(4000) == 0);
    for (int64 pointer = 5000; pointer < 5000 + static_cast<int64>(MaxTouches) - 3; ++pointer) {
        CHECK(allocator.Acquire(pointer) != NoTouchIndex);
    }

    CHECK(allocator.Acquire(9999) == NoTouchIndex && allocator.DroppedCount() == 1);
    CHECK(allocator.Find(9999) == NoTouchIndex && allocator.Release(9999) == NoTouchIndex);
    uint8 ended[MaxTouches];
    CHECK(allocator.ReleaseAll(ended) == MaxTouches && ended[0] == 0 &&
          ended[MaxTouches - 1] == MaxTouches - 1);
    CHECK(allocator.Find(2000) == NoTouchIndex && allocator.Acquire(1) == NoTouchIndex);
    allocator.EndFrame();
    CHECK(allocator.Acquire(1) == 0);
    CHECK(StringView(KeyName(Key::Back)) == StringView("Back"));
    CHECK(StringView(KeyName(Key::Pause)) == StringView("Pause"));
}

} // namespace input_touch_tests_file
