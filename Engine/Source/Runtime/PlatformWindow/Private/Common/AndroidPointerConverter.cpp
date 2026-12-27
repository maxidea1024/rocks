#include "AndroidPointerConverter.h"

#include "AndroidInputCodes.h"
#include "AndroidInputMapping.h"

namespace rocks::platform::android {

namespace {

// 연속 누름으로 세는 간격이다(Android ViewConfiguration.getDoubleTapTimeout).
constexpr int64 MultiPressMilliseconds = 300;

// 연속 누름으로 세는 거리다(가로세로 각각, 픽셀).
constexpr float MultiPressPixels = 16.0f;

constexpr uint8 MaxClickCount = 255;

struct AndroidButton {
    int32 bit;
    input::MouseButton button;
};

constexpr AndroidButton AndroidButtons[] = {
    {ButtonPrimary, input::MouseButton::Left},    {ButtonSecondary, input::MouseButton::Right},
    {ButtonTertiary, input::MouseButton::Middle}, {ButtonBack, input::MouseButton::X1},
    {ButtonForward, input::MouseButton::X2},
};

// 마우스 이벤트의 상한(이동, 버튼, 휠)도 버퍼에 든다.
static_assert(sizeof(AndroidButtons) / sizeof(AndroidButtons[0]) + 2 <= MaxPointerEvents);

void Append(PointerEvents& out, const input::InputEvent& event) noexcept {
    if (out.count < MaxPointerEvents) {
        out.items[out.count++] = event;
    }
}

bool IsNear(float left, float right) noexcept {
    const float distance = left - right;
    return distance <= MultiPressPixels && distance >= -MultiPressPixels;
}

} // namespace

void AndroidPointerConverter::ConvertTouch(const MotionInput& motion, PointerEvents& out) noexcept {
    out.count = 0;
    if (motion.actionPointer >= motion.pointers.Size()) {
        return;
    }

    const MotionPointer& target = motion.pointers[motion.actionPointer];
    switch (motion.action) {
    case ActionDown:
        // 첫 손가락이다. 끝을 받지 못한 손가락이 남아 있으면(다른 장치로 옮김) 먼저 끝낸다.
        CancelRemaining(out);
        Began(motion, target, out);
        break;
    case ActionPointerDown:
        Began(motion, target, out);
        break;
    case ActionMove:
        // 이 이벤트의 모든 포인터 이동이다(history 샘플은 최신 값만 쓴다 — UE와 같다).
        for (const MotionPointer& pointer : motion.pointers) {
            const uint8 index = touches_.Find(pointer.id);
            if (index != input::NoTouchIndex) {
                positions_[index] = {pointer.x, pointer.y};
                Append(out, input::InputEvent::TouchMoved(index, pointer.x, pointer.y,
                                                          ClampPressure(pointer.pressure),
                                                          motion.hasForce));
            }
        }

        break;
    case ActionUp:
    case ActionPointerUp:
        EndPointer(target, (motion.flags & MotionFlagCanceled) != 0, out);
        break;
    case ActionCancel:
        // OS가 제스처를 가로챘다. 이벤트에 든 손가락은 그 자리에서, 나머지는 마지막 자리에서
        // 끝낸다.
        for (const MotionPointer& pointer : motion.pointers) {
            EndPointer(pointer, true, out);
        }

        CancelRemaining(out);
        break;
    default:
        // ACTION_OUTSIDE는 시작이 없던 포인터라 무시한다(TouchInput TD15). hover도 만들지 않는다.
        break;
    }
}

void AndroidPointerConverter::ConvertMouse(const MotionInput& motion, PointerEvents& out) noexcept {
    out.count = 0;
    if (motion.pointers.Size() == 0) {
        return;
    }

    const MotionPointer& pointer = motion.pointers[0];
    if (!mouseKnown_ || mouse_.x != pointer.x || mouse_.y != pointer.y) {
        mouseKnown_ = true;
        mouse_ = {pointer.x, pointer.y};
        Append(out, input::InputEvent::MouseMove(pointer.x, pointer.y));
    }

    int32 state = motion.buttonState;
    if (motion.action == ActionCancel) {
        state = 0;
    } else if (motion.action == ActionDown && state == 0) {
        // 버튼을 보고하지 않는 장치다.
        state = ButtonPrimary;
    }

    for (const AndroidButton& entry : AndroidButtons) {
        const bool wasDown = (buttons_ & entry.bit) != 0;
        const bool isDown = (state & entry.bit) != 0;
        if (isDown && !wasDown) {
            Append(out, input::InputEvent::MouseDown(entry.button, pointer.x, pointer.y,
                                                     CountClicks(entry.button, motion, pointer)));
        } else if (!isDown && wasDown) {
            Append(out, input::InputEvent::MouseUp(entry.button, pointer.x, pointer.y));
        }
    }

    buttons_ = state;
    if (motion.action == ActionScroll && motion.scroll != 0.0f) {
        Append(out, input::InputEvent::MouseWheel(motion.scroll, pointer.x, pointer.y));
    }
}

void AndroidPointerConverter::EndFrame() noexcept {
    touches_.EndFrame();
}

void AndroidPointerConverter::Reset() noexcept {
    uint8 ended[input::MaxTouches];
    (void)touches_.ReleaseAll(ended);
    buttons_ = 0;
    mouseKnown_ = false;
    press_ = Press{};
}

void AndroidPointerConverter::Began(const MotionInput& motion, const MotionPointer& pointer,
                                    PointerEvents& out) noexcept {
    const uint8 index = touches_.Acquire(pointer.id);
    if (index == input::NoTouchIndex) {
        return;
    }

    positions_[index] = {pointer.x, pointer.y};
    Append(out, input::InputEvent::TouchBegan(index, pointer.x, pointer.y,
                                              ClampPressure(pointer.pressure), motion.hasForce));
}

void AndroidPointerConverter::EndPointer(const MotionPointer& pointer, bool cancelled,
                                         PointerEvents& out) noexcept {
    const uint8 index = touches_.Release(pointer.id);
    if (index != input::NoTouchIndex) {
        Append(out, input::InputEvent::TouchEnded(index, pointer.x, pointer.y, cancelled));
    }
}

void AndroidPointerConverter::CancelRemaining(PointerEvents& out) noexcept {
    uint8 ended[input::MaxTouches];
    const uint32 count = touches_.ReleaseAll(ended);
    for (uint32 item = 0; item < count; ++item) {
        const TouchPosition& last = positions_[ended[item]];
        Append(out, input::InputEvent::TouchEnded(ended[item], last.x, last.y, true));
    }
}

uint8 AndroidPointerConverter::CountClicks(input::MouseButton button, const MotionInput& motion,
                                           const MotionPointer& pointer) noexcept {
    const int64 elapsed = motion.timeMilliseconds - press_.timeMilliseconds;
    const bool continues = press_.clicks != 0 && press_.button == button && elapsed >= 0 &&
                           elapsed <= MultiPressMilliseconds && IsNear(press_.x, pointer.x) &&
                           IsNear(press_.y, pointer.y);
    uint8 clicks = 1;
    if (continues) {
        clicks =
            press_.clicks < MaxClickCount ? static_cast<uint8>(press_.clicks + 1) : MaxClickCount;
    }

    press_ = {button, clicks, pointer.x, pointer.y, motion.timeMilliseconds};
    return clicks;
}

} // namespace rocks::platform::android
