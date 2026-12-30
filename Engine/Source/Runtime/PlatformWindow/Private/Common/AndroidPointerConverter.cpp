#include "AndroidPointerConverter.h"

#include "AndroidInputCodes.h"
#include "AndroidInputMapping.h"

namespace rocks::platform::android {

namespace {

// 두 번 누르기로 보는 간격이다. 앞 누름을 뗀 때부터 다음 누름까지다(Android
// ViewConfiguration.getDoubleTapTimeout과 같은 정의다).
constexpr int64 DoublePressMilliseconds = 300;

// 두 번 누르기로 보는 거리다(가로세로 각각, 픽셀).
constexpr float DoublePressPixels = 16.0f;

// 두 번째 누름의 연속 횟수다(다른 플랫폼 창과 같이 1과 2만 보낸다).
constexpr uint8 DoublePressCount = 2;

// 터치 패드 가상 손가락이 이만큼 움직이면 휠 한 칸이다(Android의 휠 한 칸 64dp와 같은 크기다).
constexpr float GesturePixelsPerNotch = 64.0f;

// 포인터 번호 앞에 장치 번호를 붙이는 자리다.
constexpr uint32 DeviceKeyShift = 32;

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

void AppendPointerEvent(PointerEvents& out, const input::InputEvent& event) noexcept {
    if (out.count < MaxPointerEvents) {
        out.items[out.count++] = event;
    }
}

bool IsNearPress(float left, float right) noexcept {
    const float distance = left - right;
    return distance <= DoublePressPixels && distance >= -DoublePressPixels;
}

// 장치마다 0부터인 포인터 번호를 장치 번호와 묶는다.
int64 FingerKey(int32 deviceId, int32 pointerId) noexcept {
    return static_cast<int64>(
        (static_cast<uint64>(static_cast<uint32>(deviceId)) << DeviceKeyShift) |
        static_cast<uint32>(pointerId));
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
        // 그 장치의 첫 손가락이다. 끝을 받지 못한 손가락이 남아 있으면 먼저 끝낸다.
        CancelRemaining(motion.deviceId, out);
        Began(motion, target, out);
        break;
    case ActionPointerDown:
        Began(motion, target, out);
        break;
    case ActionMove:
        // 이 이벤트의 모든 포인터 이동이다(history 샘플은 최신 값만 쓴다 — UE와 같다).
        for (const MotionPointer& pointer : motion.pointers) {
            const uint8 index = touches_.Find(FingerKey(motion.deviceId, pointer.id));
            if (index != input::NoTouchIndex) {
                fingers_[index].x = pointer.x;
                fingers_[index].y = pointer.y;
                AppendPointerEvent(out, input::InputEvent::TouchMoved(
                                            index, pointer.x, pointer.y,
                                            ClampPressure(pointer.pressure), motion.hasForce));
            }
        }

        break;
    case ActionUp:
    case ActionPointerUp:
        EndPointer(motion, target, (motion.flags & MotionFlagCanceled) != 0, out);
        break;
    case ActionCancel:
        // OS가 제스처를 가로챘다. 이벤트에 든 손가락은 그 자리에서, 나머지는 마지막 자리에서
        // 끝낸다.
        for (const MotionPointer& pointer : motion.pointers) {
            EndPointer(motion, pointer, true, out);
        }

        CancelRemaining(motion.deviceId, out);
        break;
    default:
        // ACTION_OUTSIDE는 시작이 없던 포인터라 무시한다(TouchInput TD15). hover도 만들지 않는다.
        break;
    }
}

void AndroidPointerConverter::ConvertMouse(const MotionInput& motion, PointerEvents& out) noexcept {
    out.count = 0;
    if (motion.pointers.Size() == 0 || ConvertGesture(motion, out)) {
        return;
    }

    if (motion.action == ActionCancel) {
        // OS가 끌기를 가로챘다. 뗌으로 보내면 누르던 UI가 눌린 것이 되므로 취소로 알린다. 아직
        // 눌려 있는 버튼은 떼는 것을 볼 때까지 무시한다.
        if (buttons_ != 0) {
            AppendPointerEvent(out, input::InputEvent::CaptureLost());
        }

        ignoredButtons_ |= buttons_ | motion.buttonState;
        buttons_ = 0;
        press_ = Press{};
        return;
    }

    // 커서가 나갈 때와 버튼을 누르기 바로 앞에 온다. 자리가 바뀐 것이 아니다.
    if (motion.action == ActionHoverExit) {
        return;
    }

    const MotionPointer& pointer = motion.pointers[0];
    if (!mouseKnown_ || mouseX_ != pointer.x || mouseY_ != pointer.y) {
        mouseKnown_ = true;
        mouseX_ = pointer.x;
        mouseY_ = pointer.y;
        AppendPointerEvent(out, input::InputEvent::MouseMove(pointer.x, pointer.y));
    }

    // DOWN은 첫 버튼의 누름이다. 앞의 버튼은 모두 떼어져 있었다(떼는 것을 보지 못했더라도).
    ignoredButtons_ = motion.action == ActionDown ? 0 : ignoredButtons_ & motion.buttonState;
    ConvertButtons(motion.buttonState & ~ignoredButtons_, motion, out);
    if (motion.action == ActionScroll && motion.scroll != 0.0f) {
        AppendPointerEvent(out, input::InputEvent::MouseWheel(motion.scroll, pointer.x, pointer.y));
    }
}

void AndroidPointerConverter::EndFrame() noexcept {
    touches_.EndFrame();
}

void AndroidPointerConverter::Reset() noexcept {
    uint8 ended[input::MaxTouches];
    (void)touches_.ReleaseAll(ended);
    for (Finger& finger : fingers_) {
        finger = Finger{};
    }

    // 포커스를 잃어도 OS는 누른 채인 마우스의 이동을 계속 보낸다.
    ignoredButtons_ |= buttons_;
    buttons_ = 0;
    mouseKnown_ = false;
    press_ = Press{};
}

void AndroidPointerConverter::ForgetMousePosition() noexcept {
    mouseKnown_ = false;
}

void AndroidPointerConverter::Began(const MotionInput& motion, const MotionPointer& pointer,
                                    PointerEvents& out) noexcept {
    const int64 key = FingerKey(motion.deviceId, pointer.id);
    const uint8 index = touches_.Acquire(key);
    if (index == input::NoTouchIndex) {
        return;
    }

    fingers_[index] = {key, motion.deviceId, pointer.x, pointer.y, true};
    AppendPointerEvent(out, input::InputEvent::TouchBegan(index, pointer.x, pointer.y,
                                                          ClampPressure(pointer.pressure),
                                                          motion.hasForce));
}

void AndroidPointerConverter::EndPointer(const MotionInput& motion, const MotionPointer& pointer,
                                         bool cancelled, PointerEvents& out) noexcept {
    const uint8 index = touches_.Release(FingerKey(motion.deviceId, pointer.id));
    if (index != input::NoTouchIndex) {
        fingers_[index].active = false;
        AppendPointerEvent(out,
                           input::InputEvent::TouchEnded(index, pointer.x, pointer.y, cancelled));
    }
}

void AndroidPointerConverter::CancelRemaining(int32 deviceId, PointerEvents& out) noexcept {
    for (uint32 index = 0; index < input::MaxTouches; ++index) {
        Finger& finger = fingers_[index];
        if (finger.active && finger.deviceId == deviceId) {
            (void)touches_.Release(finger.key);
            finger.active = false;
            AppendPointerEvent(out, input::InputEvent::TouchEnded(static_cast<uint8>(index),
                                                                  finger.x, finger.y, true));
        }
    }
}

bool AndroidPointerConverter::ConvertGesture(const MotionInput& motion,
                                             PointerEvents& out) noexcept {
    const MotionPointer& finger = motion.pointers[0];
    if (motion.action == ActionDown) {
        gesture_ = motion.buttonState == 0;
        gestureY_ = finger.y;
        return gesture_;
    }

    if (!gesture_) {
        return false;
    }

    switch (motion.action) {
    case ActionMove:
        if (motion.buttonState != 0) {
            // 진짜 버튼이 눌렸다.
            gesture_ = false;
            return false;
        }

        // 손가락 하나는 스크롤이다. 내용을 손가락으로 끄는 것과 같아서 아래로 가면 휠은 위(+)다.
        // 둘 이상(확대, 여러 손가락 쓸기)은 버린다.
        if (motion.pointers.Size() == 1 && finger.y != gestureY_) {
            const float x = mouseKnown_ ? mouseX_ : finger.x;
            const float y = mouseKnown_ ? mouseY_ : finger.y;
            AppendPointerEvent(out, input::InputEvent::MouseWheel(
                                        (finger.y - gestureY_) / GesturePixelsPerNotch, x, y));
        }

        gestureY_ = finger.y;
        return true;
    case ActionPointerDown:
    case ActionPointerUp:
        gestureY_ = finger.y;
        return true;
    case ActionUp:
    case ActionCancel:
        gesture_ = false;
        return true;
    default:
        // hover나 휠이 오면 가상 손가락은 끝난 것이다.
        gesture_ = false;
        return false;
    }
}

void AndroidPointerConverter::ConvertButtons(int32 state, const MotionInput& motion,
                                             PointerEvents& out) noexcept {
    const MotionPointer& pointer = motion.pointers[0];
    for (const AndroidButton& entry : AndroidButtons) {
        const bool wasDown = (buttons_ & entry.bit) != 0;
        const bool isDown = (state & entry.bit) != 0;
        if (isDown && !wasDown) {
            AppendPointerEvent(out,
                               input::InputEvent::MouseDown(entry.button, pointer.x, pointer.y,
                                                            CountClicks(entry.button, motion)));
        } else if (!isDown && wasDown) {
            if (entry.button == input::MouseButton::Left) {
                press_.released = true;
                press_.releaseMilliseconds = motion.timeMilliseconds;
            }

            AppendPointerEvent(out, input::InputEvent::MouseUp(entry.button, pointer.x, pointer.y));
        }
    }

    buttons_ = state;
}

uint8 AndroidPointerConverter::CountClicks(input::MouseButton button,
                                           const MotionInput& motion) noexcept {
    const MotionPointer& pointer = motion.pointers[0];
    const int64 elapsed = motion.timeMilliseconds - press_.releaseMilliseconds;
    const bool repeated = button == input::MouseButton::Left && press_.waiting && press_.released &&
                          elapsed >= 0 && elapsed <= DoublePressMilliseconds &&
                          IsNearPress(press_.x, pointer.x) && IsNearPress(press_.y, pointer.y);
    press_ = Press{};
    if (repeated) {
        return DoublePressCount;
    }

    if (button == input::MouseButton::Left) {
        press_.waiting = true;
        press_.x = pointer.x;
        press_.y = pointer.y;
    }

    return 1;
}

} // namespace rocks::platform::android
