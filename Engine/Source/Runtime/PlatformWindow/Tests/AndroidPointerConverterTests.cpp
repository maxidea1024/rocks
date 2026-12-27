#include "../Private/Common/AndroidPointerConverter.h"

#include "../Private/Common/AndroidInputCodes.h"

#include <TestSupport/Test.h>

using namespace rocks;
namespace android_pointer_converter_tests_file {

using input::InputEvent;
using input::InputEventType;
using input::MouseButton;
using platform::android::AndroidPointerConverter;
using platform::android::MotionInput;
using platform::android::MotionPointer;
using platform::android::PointerEvents;
namespace android = platform::android;

// 연속 누름으로 세는 시간과 거리의 경계다(TouchInput 4.2절).
constexpr int64 ClickGap = 300;
constexpr float ClickSlop = 16.0f;

template <usize Count>
MotionInput Touch(int32 action, const MotionPointer (&pointers)[Count], uint32 actionPointer) {
    MotionInput motion;
    motion.action = action;
    motion.actionPointer = actionPointer;
    motion.hasForce = true;
    motion.pointers = Span<const MotionPointer>(pointers, Count);
    return motion;
}

MotionInput Mouse(int32 action, const MotionPointer& pointer, int32 buttons, int64 time) {
    MotionInput motion;
    motion.action = action;
    motion.pointers = Span<const MotionPointer>(&pointer, 1);
    motion.buttonState = buttons;
    motion.timeMilliseconds = time;
    return motion;
}

bool IsTouch(const InputEvent& event, InputEventType type, uint8 index, float x, float y) {
    return event.type == type && event.touchIndex == index && event.x == x && event.y == y;
}

bool IsButton(const InputEvent& event, InputEventType type, MouseButton button, float x, float y) {
    return event.type == type && event.mouseButton == button && event.hasPointerPosition &&
           event.x == x && event.y == y;
}

// 두 손가락의 시작·이동·끝이다. 번호는 OS 포인터 ID가 아니라 배정 순서이고, 압력은 0–1로 자른다.
TEST(AndroidPointerConverter_TouchesKeepTheirIndex) {
    AndroidPointerConverter converter;
    PointerEvents out;

    const MotionPointer first[] = {{7, 10.0f, 20.0f, 0.5f}};
    converter.ConvertTouch(Touch(android::ActionDown, first, 0), out);
    REQUIRE(out.count == 1);
    CHECK(IsTouch(out.items[0], InputEventType::TouchBegan, 0, 10.0f, 20.0f));
    CHECK(out.items[0].force == 0.5f && out.items[0].hasForce);

    const MotionPointer both[] = {{7, 10.0f, 20.0f, 0.5f}, {3, 30.0f, 40.0f, 4.0f}};
    converter.ConvertTouch(Touch(android::ActionPointerDown, both, 1), out);
    REQUIRE(out.count == 1);
    CHECK(IsTouch(out.items[0], InputEventType::TouchBegan, 1, 30.0f, 40.0f));
    CHECK(out.items[0].force == 1.0f);

    // 이동 하나에 든 포인터마다 이벤트가 하나다. 순서는 이벤트의 순서다.
    const MotionPointer moved[] = {{3, 31.0f, 41.0f, 0.1f}, {7, 11.0f, 21.0f, 0.2f}};
    converter.ConvertTouch(Touch(android::ActionMove, moved, 0), out);
    REQUIRE(out.count == 2);
    CHECK(IsTouch(out.items[0], InputEventType::TouchMoved, 1, 31.0f, 41.0f));
    CHECK(IsTouch(out.items[1], InputEventType::TouchMoved, 0, 11.0f, 21.0f));

    converter.ConvertTouch(Touch(android::ActionPointerUp, moved, 1), out);
    REQUIRE(out.count == 1);
    CHECK(IsTouch(out.items[0], InputEventType::TouchEnded, 0, 11.0f, 21.0f));
    CHECK(!out.items[0].cancelled);

    const MotionPointer last[] = {{3, 32.0f, 42.0f, 0.1f}};
    converter.ConvertTouch(Touch(android::ActionUp, last, 0), out);
    REQUIRE(out.count == 1);
    CHECK(IsTouch(out.items[0], InputEventType::TouchEnded, 1, 32.0f, 42.0f));
}

// 끝난 번호는 프레임 경계까지 다시 쓰지 않는다.
TEST(AndroidPointerConverter_EndedIndexReturnsAfterTheFrame) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer pointer[] = {{0, 1.0f, 2.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionDown, pointer, 0), out);
    converter.ConvertTouch(Touch(android::ActionUp, pointer, 0), out);
    converter.ConvertTouch(Touch(android::ActionDown, pointer, 0), out);
    REQUIRE(out.count == 1);
    CHECK(out.items[0].touchIndex == 1);
    converter.ConvertTouch(Touch(android::ActionUp, pointer, 0), out);

    converter.EndFrame();
    converter.ConvertTouch(Touch(android::ActionDown, pointer, 0), out);
    REQUIRE(out.count == 1);
    CHECK(out.items[0].touchIndex == 0);
}

// OS 취소는 손가락마다 자기 자리의 취소 끝이다. 이벤트에 없는 손가락은 마지막으로 보낸 자리다.
TEST(AndroidPointerConverter_CancelEndsEveryFingerAtItsOwnPosition) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer both[] = {{0, 10.0f, 11.0f, 1.0f}, {1, 20.0f, 21.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionDown, both, 0), out);
    converter.ConvertTouch(Touch(android::ActionPointerDown, both, 1), out);
    const MotionPointer moved[] = {{0, 12.0f, 13.0f, 1.0f}, {1, 22.0f, 23.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionMove, moved, 0), out);

    const MotionPointer onlySecond[] = {{1, 24.0f, 25.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionCancel, onlySecond, 0), out);
    REQUIRE(out.count == 2);
    CHECK(IsTouch(out.items[0], InputEventType::TouchEnded, 1, 24.0f, 25.0f));
    CHECK(IsTouch(out.items[1], InputEventType::TouchEnded, 0, 12.0f, 13.0f));
    CHECK(out.items[0].cancelled && out.items[1].cancelled);

    // 모두 끝났으므로 다시 취소해도 만들 것이 없다.
    converter.ConvertTouch(Touch(android::ActionCancel, moved, 0), out);
    CHECK(out.count == 0);
}

// 손바닥으로 판정된 손가락의 뗌은 취소다.
TEST(AndroidPointerConverter_CanceledFlagEndsAsCancelled) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer pointer[] = {{0, 1.0f, 2.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionDown, pointer, 0), out);
    MotionInput up = Touch(android::ActionUp, pointer, 0);
    up.flags = android::MotionFlagCanceled;
    converter.ConvertTouch(up, out);
    REQUIRE(out.count == 1);
    CHECK(out.items[0].type == InputEventType::TouchEnded && out.items[0].cancelled);
}

// 끝을 받지 못한 손가락이 남은 채 새 첫 손가락이 오면, 남은 것을 먼저 취소로 끝낸다.
TEST(AndroidPointerConverter_NewGestureCancelsStaleFingers) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer stale[] = {{4, 5.0f, 6.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionDown, stale, 0), out);
    const MotionPointer fresh[] = {{0, 7.0f, 8.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionDown, fresh, 0), out);
    REQUIRE(out.count == 2);
    CHECK(IsTouch(out.items[0], InputEventType::TouchEnded, 0, 5.0f, 6.0f));
    CHECK(out.items[0].cancelled);
    CHECK(IsTouch(out.items[1], InputEventType::TouchBegan, 1, 7.0f, 8.0f));
}

// 열한 번째 손가락은 번호가 없다. 시작도 이동도 끝도 만들지 않는다.
TEST(AndroidPointerConverter_ExtraFingerIsIgnored) {
    constexpr uint32 PointerCount = input::MaxTouches + 1;
    AndroidPointerConverter converter;
    PointerEvents out;
    MotionPointer pointers[PointerCount];
    for (uint32 index = 0; index < PointerCount; ++index) {
        pointers[index] = {static_cast<int32>(index), static_cast<float>(index), 0.0f, 1.0f};
        converter.ConvertTouch(
            Touch(index == 0 ? android::ActionDown : android::ActionPointerDown, pointers, index),
            out);
        CHECK(out.count == (index < input::MaxTouches ? 1u : 0u));
    }

    converter.ConvertTouch(Touch(android::ActionMove, pointers, 0), out);
    CHECK(out.count == input::MaxTouches);
    converter.ConvertTouch(Touch(android::ActionPointerUp, pointers, input::MaxTouches), out);
    CHECK(out.count == 0);
    converter.ConvertTouch(Touch(android::ActionCancel, pointers, 0), out);
    CHECK(out.count == input::MaxTouches);
}

// 만들 것이 없는 이벤트다: 시작 없는 이동·끝, OUTSIDE, hover, 포인터 없음, 잘못된 포인터 자리.
TEST(AndroidPointerConverter_TouchEventsWithoutAStartMakeNothing) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer pointer[] = {{0, 1.0f, 2.0f, 1.0f}};
    const int32 actions[] = {
        android::ActionMove,      android::ActionUp,         android::ActionPointerUp,
        android::ActionOutside,   android::ActionHoverEnter, android::ActionHoverMove,
        android::ActionHoverExit, android::ActionScroll,     android::ActionCancel,
    };
    for (const int32 action : actions) {
        converter.ConvertTouch(Touch(action, pointer, 0), out);
        CHECK(out.count == 0);
    }

    converter.ConvertTouch(Touch(android::ActionPointerDown, pointer, 1), out);
    CHECK(out.count == 0);
    converter.ConvertTouch(MotionInput{}, out);
    CHECK(out.count == 0);
    converter.ConvertMouse(MotionInput{}, out);
    CHECK(out.count == 0);
}

// 포커스를 잃으면 손가락과 버튼을 잊는다. 뒤늦은 끝·뗌은 아무것도 만들지 않는다.
TEST(AndroidPointerConverter_ResetForgetsFingersAndButtons) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer pointer[] = {{0, 1.0f, 2.0f, 1.0f}};
    converter.ConvertTouch(Touch(android::ActionDown, pointer, 0), out);
    converter.ConvertMouse(Mouse(android::ActionDown, pointer[0], android::ButtonPrimary, 0), out);
    converter.Reset();

    converter.ConvertTouch(Touch(android::ActionUp, pointer, 0), out);
    CHECK(out.count == 0);
    // 자리도 잊었으므로 이동은 다시 만든다.
    converter.ConvertMouse(Mouse(android::ActionUp, pointer[0], 0, 0), out);
    REQUIRE(out.count == 1);
    CHECK(out.items[0].type == InputEventType::MouseMove);
}

// 왼쪽을 누른 채 오른쪽을 눌렀다 뗀다. Android는 두 번째 버튼을 BUTTON_PRESS로만 알린다.
TEST(AndroidPointerConverter_MouseButtonsComeFromTheStateDifference) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer at = {0, 5.0f, 6.0f, 1.0f};

    converter.ConvertMouse(Mouse(android::ActionDown, at, android::ButtonPrimary, 0), out);
    REQUIRE(out.count == 2);
    CHECK(out.items[0].type == InputEventType::MouseMove);
    CHECK(out.items[0].x == 5.0f && out.items[0].y == 6.0f);
    CHECK(IsButton(out.items[1], InputEventType::MouseDown, MouseButton::Left, 5.0f, 6.0f));

    // 같은 상태를 다시 알리는 BUTTON_PRESS는 아무것도 만들지 않는다.
    converter.ConvertMouse(Mouse(android::ActionButtonPress, at, android::ButtonPrimary, 0), out);
    CHECK(out.count == 0);

    const int32 both = android::ButtonPrimary | android::ButtonSecondary;
    converter.ConvertMouse(Mouse(android::ActionButtonPress, at, both, 0), out);
    REQUIRE(out.count == 1);
    CHECK(IsButton(out.items[0], InputEventType::MouseDown, MouseButton::Right, 5.0f, 6.0f));

    converter.ConvertMouse(Mouse(android::ActionButtonRelease, at, android::ButtonPrimary, 0), out);
    REQUIRE(out.count == 1);
    CHECK(IsButton(out.items[0], InputEventType::MouseUp, MouseButton::Right, 5.0f, 6.0f));

    converter.ConvertMouse(Mouse(android::ActionUp, at, 0, 0), out);
    REQUIRE(out.count == 1);
    CHECK(IsButton(out.items[0], InputEventType::MouseUp, MouseButton::Left, 5.0f, 6.0f));
}

// 버튼 비트마다 맞는 버튼이다. 한 이벤트에 모두 바뀌어도 순서대로 다 만든다.
TEST(AndroidPointerConverter_EveryMouseButtonMaps) {
    struct Case {
        int32 bit;
        MouseButton button;
    };

    const Case cases[] = {
        {android::ButtonPrimary, MouseButton::Left},
        {android::ButtonSecondary, MouseButton::Right},
        {android::ButtonTertiary, MouseButton::Middle},
        {android::ButtonBack, MouseButton::X1},
        {android::ButtonForward, MouseButton::X2},
    };
    constexpr uint32 ButtonKinds = sizeof(cases) / sizeof(cases[0]);
    static_assert(ButtonKinds == input::MouseButtonCount);

    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer at = {0, 1.0f, 1.0f, 1.0f};
    converter.ConvertMouse(Mouse(android::ActionHoverMove, at, 0, 0), out);
    int32 all = 0;
    for (const Case& entry : cases) {
        all |= entry.bit;
        converter.ConvertMouse(Mouse(android::ActionButtonPress, at, entry.bit, 0), out);
        REQUIRE(out.count == 1);
        CHECK(IsButton(out.items[0], InputEventType::MouseDown, entry.button, 1.0f, 1.0f));
        converter.ConvertMouse(Mouse(android::ActionButtonRelease, at, 0, 0), out);
        REQUIRE(out.count == 1);
        CHECK(IsButton(out.items[0], InputEventType::MouseUp, entry.button, 1.0f, 1.0f));
    }

    // 이동·버튼 다섯·휠이 한 이벤트에 들어도 넘치지 않는다.
    const MotionPointer moved = {0, 2.0f, 2.0f, 1.0f};
    MotionInput scroll = Mouse(android::ActionScroll, moved, all, 0);
    scroll.scroll = 1.0f;
    converter.ConvertMouse(scroll, out);
    REQUIRE(out.count == ButtonKinds + 2);
    CHECK(out.items[0].type == InputEventType::MouseMove);
    for (uint32 index = 0; index < ButtonKinds; ++index) {
        CHECK(out.items[index + 1].mouseButton == cases[index].button);
    }

    CHECK(out.items[ButtonKinds + 1].type == InputEventType::MouseWheel);
}

// 버튼을 보고하지 않는 장치의 DOWN은 왼쪽 버튼이고, CANCEL은 눌린 버튼을 모두 뗀다.
TEST(AndroidPointerConverter_MouseWithoutButtonStateAndCancel) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer at = {0, 0.0f, 0.0f, 1.0f};
    converter.ConvertMouse(Mouse(android::ActionDown, at, 0, 0), out);
    REQUIRE(out.count == 2);
    CHECK(IsButton(out.items[1], InputEventType::MouseDown, MouseButton::Left, 0.0f, 0.0f));
    converter.ConvertMouse(Mouse(android::ActionUp, at, 0, 0), out);
    REQUIRE(out.count == 1);
    CHECK(IsButton(out.items[0], InputEventType::MouseUp, MouseButton::Left, 0.0f, 0.0f));

    const int32 both = android::ButtonPrimary | android::ButtonTertiary;
    converter.ConvertMouse(Mouse(android::ActionDown, at, both, 0), out);
    // 취소가 버튼 상태를 그대로 들고 와도 뗀다.
    converter.ConvertMouse(Mouse(android::ActionCancel, at, both, 0), out);
    REQUIRE(out.count == 2);
    CHECK(IsButton(out.items[0], InputEventType::MouseUp, MouseButton::Left, 0.0f, 0.0f));
    CHECK(IsButton(out.items[1], InputEventType::MouseUp, MouseButton::Middle, 0.0f, 0.0f));
}

// 자리가 그대로면 이동을 만들지 않는다. 휠은 0이 아닌 SCROLL만이다.
TEST(AndroidPointerConverter_MouseMovesAndWheel) {
    AndroidPointerConverter converter;
    PointerEvents out;
    const MotionPointer at = {0, 3.0f, 4.0f, 1.0f};
    converter.ConvertMouse(Mouse(android::ActionHoverMove, at, 0, 0), out);
    REQUIRE(out.count == 1);
    CHECK(out.items[0].type == InputEventType::MouseMove && !out.items[0].relative);
    converter.ConvertMouse(Mouse(android::ActionHoverMove, at, 0, 0), out);
    CHECK(out.count == 0);

    MotionInput scroll = Mouse(android::ActionScroll, at, 0, 0);
    scroll.scroll = -2.0f;
    converter.ConvertMouse(scroll, out);
    REQUIRE(out.count == 1);
    CHECK(out.items[0].type == InputEventType::MouseWheel && out.items[0].wheel == -2.0f);
    CHECK(out.items[0].hasPointerPosition && out.items[0].x == 3.0f && out.items[0].y == 4.0f);

    scroll.scroll = 0.0f;
    converter.ConvertMouse(scroll, out);
    CHECK(out.count == 0);
    MotionInput move = Mouse(android::ActionMove, at, 0, 0);
    move.scroll = 1.0f;
    converter.ConvertMouse(move, out);
    CHECK(out.count == 0);
}

// 누르고 뗀 뒤 누름의 연속 횟수를 돌려준다.
uint32 PressAndRelease(AndroidPointerConverter& converter, float x, float y, int32 button,
                       int64 time) {
    PointerEvents out;
    const MotionPointer at = {0, x, y, 1.0f};
    converter.ConvertMouse(Mouse(android::ActionDown, at, button, time), out);
    const uint32 clicks = out.count != 0 ? out.items[out.count - 1].clickCount : 0u;
    converter.ConvertMouse(Mouse(android::ActionUp, at, 0, time), out);
    return clicks;
}

// 시간과 거리의 경계 안이면 횟수가 늘고, 하나라도 벗어나거나 버튼이 바뀌면 1부터다.
TEST(AndroidPointerConverter_CountsRepeatedPresses) {
    const int32 left = android::ButtonPrimary;
    AndroidPointerConverter converter;
    CHECK(PressAndRelease(converter, 100.0f, 100.0f, left, 1000) == 1);
    CHECK(PressAndRelease(converter, 100.0f, 100.0f, left, 1000 + ClickGap) == 2);
    CHECK(PressAndRelease(converter, 100.0f + ClickSlop, 100.0f - ClickSlop, left,
                          1000 + 2 * ClickGap) == 3);
    // 시간이 지났다.
    CHECK(PressAndRelease(converter, 100.0f, 100.0f, left, 1001 + 3 * ClickGap) == 1);
    // 멀다(가로, 세로).
    CHECK(PressAndRelease(converter, 101.0f + ClickSlop, 100.0f, left, 1001 + 3 * ClickGap) == 1);
    CHECK(PressAndRelease(converter, 101.0f + ClickSlop, 101.0f + ClickSlop, left,
                          1001 + 3 * ClickGap) == 1);
    // 버튼이 바뀌었다.
    CHECK(PressAndRelease(converter, 101.0f + ClickSlop, 101.0f + ClickSlop,
                          android::ButtonSecondary, 1001 + 3 * ClickGap) == 1);
    // 시각이 거꾸로 갔다.
    CHECK(PressAndRelease(converter, 101.0f + ClickSlop, 101.0f + ClickSlop,
                          android::ButtonSecondary, 1000) == 1);
}

// 횟수는 넘치지 않고 최대에서 멈춘다.
TEST(AndroidPointerConverter_ClickCountSaturates) {
    constexpr uint32 MaxClicks = 255;
    AndroidPointerConverter converter;
    uint32 clicks = 0;
    for (uint32 index = 0; index < MaxClicks + 2; ++index) {
        clicks = PressAndRelease(converter, 0.0f, 0.0f, android::ButtonPrimary, 0);
    }

    CHECK(clicks == MaxClicks);
}

} // namespace android_pointer_converter_tests_file
