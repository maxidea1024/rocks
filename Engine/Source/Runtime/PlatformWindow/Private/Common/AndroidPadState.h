#pragma once

#include <Input/InputEvent.h>

// Android 게임패드 하나의 상태다(Docs/Design/TouchInput.ko.md 4.2절). 입력 스레드가 키와 축을 넣고
// 게임 스레드의 폴링이 GamepadSnapshot으로 읽는다. NDK 헤더 없이 값만 받아 모든 플랫폼에서
// 시험한다.
//
// 사용 예(AndroidGamepadStore, 저장소 잠금 아래):
//   if (AndroidPadState::IsPadKey(code)) { pad.SetKey(code, down); }
//   pad.SetAxes(axes);
//   input::GamepadSnapshot pressed;
//   if (pad.PendingPress(pressed)) { Push(pressed); }   // 폴링 사이에 눌렀다 뗀 것
//   pad.ClearPending();
//   Push(pad.Snapshot());
//
// 스레드: 동기화하지 않는다.
namespace rocks::platform::android {

// AMotionEvent의 축 값 그대로다(스틱 Y는 아래가 +).
struct PadAxes {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float rz = 0.0f;
    float leftTrigger = 0.0f;
    float rightTrigger = 0.0f;
    float brake = 0.0f;
    float gas = 0.0f;
    float hatX = 0.0f;
    float hatY = 0.0f;
};

class ROCKS_PLATFORMWINDOW_API AndroidPadState {
public:
    // 패드가 받는 키코드인지다(UE AndroidGameControllerMapper 표준 배치 — L2·R2 포함).
    static bool IsPadKey(int32 code) noexcept;

    // 새로 앉은 패드로 되돌린다. 연결 상태와 빈 입력이다. triggerAxes는 장치에 트리거 축이 있는지다
    // (없으면 L2·R2 키가 트리거 축 1이 된다 — TD40).
    void Connect(bool triggerAxes) noexcept;

    // 끊긴 상태로 비운다.
    void Disconnect() noexcept;

    // 패드 키를 누르거나 뗀다. 패드가 받지 않는 키코드는 무시한다.
    void SetKey(int32 code, bool down) noexcept;

    // 스틱·트리거·HAT을 갱신한다. HAT은 0.5를 넘으면 방향 버튼이다. 키로 누른 방향은 건드리지
    // 않는다.
    void SetAxes(const PadAxes& axes) noexcept;

    // 지금 상태다.
    input::GamepadSnapshot Snapshot() const noexcept;

    // ClearPending 뒤로 눌렀다가 이미 뗀 버튼이나 디지털 트리거가 있으면, 그것이 눌린 상태를
    // pressed에 쓰고 true다.
    bool PendingPress(input::GamepadSnapshot& pressed) const noexcept;

    void ClearPending() noexcept;

private:
    input::GamepadSnapshot Compose(uint32 buttons, uint32 triggers) const noexcept;

    // 키로 눌린 버튼과 HAT으로 눌린 방향이다. 따로 들고 있다가 합친다.
    uint32 keyButtons_ = 0;
    uint32 hatButtons_ = 0;
    // L2·R2 키로 눌린 트리거다(LeftTriggerBit·RightTriggerBit).
    uint32 keyTriggers_ = 0;
    // 마지막 ClearPending 뒤에 눌린 적이 있는 것이다.
    uint32 latchedButtons_ = 0;
    uint32 latchedTriggers_ = 0;
    float axes_[input::GamepadAxisCount] = {};
    bool connected_ = false;
    bool triggerAxes_ = true;
};

} // namespace rocks::platform::android
