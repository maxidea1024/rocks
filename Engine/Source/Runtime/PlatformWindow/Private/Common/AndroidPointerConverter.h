#pragma once

#include <Core/Containers/Span.h>
#include <Input/InputEvent.h>
#include <Input/TouchIndexAllocator.h>

// Android 모션 이벤트를 터치·마우스 이벤트로 바꾼다(Docs/Design/TouchInput.ko.md 4.2절). NDK 헤더
// 없이 값만 받아 모든 플랫폼에서 시험한다.
//
// 사용 예(Android 창, 창 잠금 아래):
//   AndroidPointerConverter pointers;
//   PointerEvents events;
//   pointers.ConvertTouch(motion, events);   // 또는 ConvertMouse
//   for (uint32 index = 0; index < events.count; ++index) { Push(events.items[index]); }
//   pointers.EndFrame();                     // 게임 스레드가 이벤트를 옮긴 뒤
//   pointers.Reset();                        // 포커스를 잃음(FocusLost를 따로 보낸다)
//
// 스레드: 동기화하지 않는다. 창이 입력 스레드와 게임 스레드 사이를 자기 잠금으로 지킨다.
namespace rocks::platform::android {

// 이벤트에 든 포인터 하나다(AMotionEvent_getPointerId·getX·getY·getPressure).
struct MotionPointer {
    int32 id = 0;
    float x = 0.0f;
    float y = 0.0f;
    float pressure = 0.0f;
};

// AMotionEvent에서 꺼낸 값이다.
struct MotionInput {
    // 입력 장치 번호다(AInputEvent_getDeviceId). 포인터 번호는 장치마다 0부터라 함께 본다.
    int32 deviceId = 0;
    // 포인터 번호 비트를 뺀 동작이다(AndroidInputCodes.h의 Action*).
    int32 action = 0;
    // ActionPointerDown·ActionPointerUp이 가리키는 pointers의 자리다. 그 밖의 동작은 0이다.
    uint32 actionPointer = 0;
    int32 flags = 0;
    // 장치가 압력을 보고하는지다.
    bool hasForce = false;
    Span<const MotionPointer> pointers;
    // 마우스 버튼 상태 비트다(AMotionEvent_getButtonState).
    int32 buttonState = 0;
    // ActionScroll의 AXIS_VSCROLL이다(칸 단위, 위로 +).
    float scroll = 0.0f;
    // 이벤트가 일어난 시각이다(두 번 누르기를 센다).
    int64 timeMilliseconds = 0;
};

// 모션 하나가 만드는 이벤트의 상한이다. 터치는 남은 손가락의 취소와 새 시작, 마우스는 이동, 버튼
// 다섯, 휠이다.
inline constexpr uint32 MaxPointerEvents = input::MaxTouches + 1;

struct PointerEvents {
    input::InputEvent items[MaxPointerEvents];
    uint32 count = 0;
};

class ROCKS_PLATFORMWINDOW_API AndroidPointerConverter {
public:
    // 터치 화면·펜의 모션이다. out의 이전 내용은 버린다. 포인터가 없는 이벤트와 모르는 동작은
    // 아무것도 만들지 않는다.
    void ConvertTouch(const MotionInput& motion, PointerEvents& out) noexcept;

    // 마우스의 모션이다. 버튼은 지난 상태와 견주어 바뀐 것마다 만든다. 버튼 없이 시작한 누름은 OS가
    // 터치 패드 제스처로 만든 가상 손가락이므로 버튼 대신 휠로 바꾼다(TD46). out의 이전 내용은
    // 버린다.
    void ConvertMouse(const MotionInput& motion, PointerEvents& out) noexcept;

    // 프레임 경계다. 끝난 손가락 번호를 돌려받는다(TouchIndexAllocator::EndFrame).
    void EndFrame() noexcept;

    // 포커스를 잃었다. 닿아 있던 손가락과 눌린 버튼을 잊는다. 끝 이벤트는 FocusLost가 대신한다.
    // 그때 눌려 있던 버튼은 한 번 떼기 전에는 다시 누름으로 보지 않는다.
    void Reset() noexcept;

    // 보낸 이동을 받는 쪽이 놓쳤다(큐 넘침). 다음 마우스 이벤트가 자리를 다시 보낸다.
    void ForgetMousePosition() noexcept;

private:
    // 닿아 있는 손가락 하나다(손가락 번호 자리).
    struct Finger {
        int64 key = 0;
        int32 deviceId = 0;
        float x = 0.0f;
        float y = 0.0f;
        bool active = false;
    };

    // 두 번 누르기를 기다리는 왼쪽 버튼의 앞 누름이다.
    struct Press {
        bool waiting = false;
        bool released = false;
        float x = 0.0f;
        float y = 0.0f;
        int64 releaseMilliseconds = 0;
    };

    void Began(const MotionInput& motion, const MotionPointer& pointer,
               PointerEvents& out) noexcept;
    void EndPointer(const MotionInput& motion, const MotionPointer& pointer, bool cancelled,
                    PointerEvents& out) noexcept;
    // 그 장치의 닿아 있는 손가락을 모두 마지막 자리의 취소로 끝낸다.
    void CancelRemaining(int32 deviceId, PointerEvents& out) noexcept;
    // 가상 손가락의 이벤트면 처리하고 true다.
    bool ConvertGesture(const MotionInput& motion, PointerEvents& out) noexcept;
    void ConvertButtons(int32 state, const MotionInput& motion, PointerEvents& out) noexcept;
    uint8 CountClicks(input::MouseButton button, const MotionInput& motion) noexcept;

    input::TouchIndexAllocator touches_;
    Finger fingers_[input::MaxTouches];
    // 누름을 보낸 버튼과, 떼는 것을 볼 때까지 무시하는 버튼이다(Button* 비트).
    int32 buttons_ = 0;
    int32 ignoredButtons_ = 0;
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    bool mouseKnown_ = false;
    // 가상 손가락이 닿아 있는지와 그 마지막 세로 자리다.
    bool gesture_ = false;
    float gestureY_ = 0.0f;
    Press press_;
};

} // namespace rocks::platform::android
