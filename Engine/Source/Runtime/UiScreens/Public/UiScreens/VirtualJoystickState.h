#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Input/InputTypes.h>
#include <UiScreens/VirtualJoystickControl.h>
#include <UiScreens/VirtualJoystickOutput.h>
#include <UiScreens/VirtualJoystickSettings.h>
#include <UiScreens/VirtualJoystickShape.h>

namespace rocks::ui {

// 화면 터치 조작(가상 스틱·버튼)의 동작이다(UE SVirtualJoystick에서 그리기와 Slate를 뺀 것 —
// Docs/Design/TouchInput.ko.md 5.3절). 입력은 화면 크기·손가락 사건·흐른 시간이고, 출력은 그릴
// 자리와 보낼 키 값이다. VirtualJoystickElement가 쓴다.
//
// 사용 예(프레임마다):
//   joystick.SetSize(geometry.size);
//   if (joystick.TouchBegan(finger, position)) { ... 이 손가락은 게임으로 보내지 않는다 ... }
//   joystick.Advance(deltaSeconds);
//   const VirtualJoystickOutput output = joystick.TakeOutput();
//
// 좌표는 왼쪽 위가 원점이고 아래가 +인 화면 단위다. 스레드: 동기화하지 않는다(UI 스레드 전용).
class ROCKS_UISCREENS_API VirtualJoystickState {
public:
    // 마우스를 손가락으로 쓸 때의 번호다(TD28). 손가락 번호는 0부터 이 값까지다.
    static constexpr uint32 MouseFinger = input::MousePointerIndex;

    explicit VirtualJoystickState(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 컨트롤과 설정을 바꾼다. 잡고 있던 것은 모두 놓는다. 컨트롤이 있던 동안의 교체는 불투명도를
    // 이어 간다(시작 지연이 있으면 처음부터 다시 나타난다). 오류: 할당 실패면
    // OutOfMemory이고 이전 컨트롤이 그대로다.
    Result<void> SetControls(Span<const VirtualJoystickControl> controls,
                             const VirtualJoystickSettings& settings) noexcept;

    // 화면 크기를 정한다. 크기가 바뀌면 모든 컨트롤을 제자리에 다시 배치한다. 잡혀 있는 컨트롤의
    // 보내는 값은 그대로다. 유한하지 않거나 0 이하인 크기는 (0, 0)으로 보고 아무 데도 닿지 않는다.
    void SetSize(Vec2 size) noexcept;

    // 손가락이 닿았다·움직였다·떨어졌다. 컨트롤이 그 사건을 가졌으면 참이고, 거짓이면 아래 UI나
    // 게임의 것이다. 시작 지연 중인 손가락은 컨트롤이 기억하지만 사건은 갖지 않는다.
    bool TouchBegan(uint32 finger, Vec2 position) noexcept;
    bool TouchMoved(uint32 finger, Vec2 position) noexcept;
    bool TouchEnded(uint32 finger) noexcept;
    // OS가 취소했거나 capture를 잃었다. 뗀 것과 같지만 아직 보내지 않은 짧은 누름은 버린다.
    bool TouchCancelled(uint32 finger) noexcept;
    // 모든 손가락을 취소한다(숨기기·끄기).
    void ReleaseAll() noexcept;

    // 컨트롤이 이 손가락을 기억하는지다. 시작 지연 중도 참이다.
    bool IsHolding(uint32 finger) const noexcept;

    // 시간을 흘린다(시작 지연·불투명도·제자리 돌아가기). 음수와 유한하지 않은 시간은 0이다.
    void Advance(float seconds) noexcept;

    // 불투명도를 목표값으로 바로 맞춘다(다시 보일 때 — UE SetJoystickVisibility의 bInFade 거짓).
    void SnapOpacity() noexcept;

    // 지금 보낼 값이다. 지난 호출 뒤에 눌렀다 뗀 버튼도 한 번은 눌림으로 들어간다. 그래서
    // 프레임마다 한 번만 부른다.
    VirtualJoystickOutput TakeOutput() noexcept;

    float Opacity() const noexcept {
        return opacity_;
    }

    usize ControlCount() const noexcept {
        return entries_.Size();
    }

    // 컨트롤 하나를 그릴 자리다. 범위 밖 번호는 빈 값이다.
    VirtualJoystickShape Shape(usize control) const noexcept;

private:
    static constexpr uint32 NoFinger = MouseFinger + 1;

    // 불투명도와 제자리 돌아가기의 단계다(UE EVirtualJoystickState).
    enum class Phase : uint8 {
        Active,
        CountingDownToInactive,
        CountingDownToReset,
        Inactive,
        WaitingForStart,
        CountingDownToStart
    };

    struct Entry {
        VirtualJoystickControl control;
        // 화면 크기로 푼 자리다.
        Vec2 center;
        Vec2 visualSize;
        Vec2 thumbSize;
        Vec2 interactionSize;
        // 지금 그리는 중심과 그 중심에서 엄지까지의 거리다.
        Vec2 visualCenter;
        Vec2 thumb;
        uint32 finger = NoFinger;
        // 시작 지연이 끝나 조작 중인지다.
        bool engaged = false;
        // 조작이 시작된 뒤 아직 TakeOutput이 읽지 않았다.
        bool pulse = false;
        // 놓였지만 놓음을 아직 보내지 않았다. 놓일 때 같은 키를 누르는 다른 버튼이 없었다.
        bool lifted = false;
        float waitedSeconds = 0.0f;
        Vec2 pendingCenter;
        // 조작 중인 손가락의 마지막 자리다.
        Vec2 touch;
    };

    float TargetOpacity() const noexcept;
    void Place(Entry& entry) const noexcept;
    void Engage(Entry& entry, Vec2 position) noexcept;
    void MoveThumb(Entry& entry, Vec2 position) const noexcept;
    bool Release(uint32 finger, bool cancelled) noexcept;
    // released 말고 같은 키를 누르고 있는 버튼이 있는지다.
    bool IsHeldElsewhere(const Entry& released) const noexcept;
    void AdvancePhase(bool held, float seconds) noexcept;

    Array<Entry> entries_;
    VirtualJoystickSettings settings_;
    Vec2 size_;
    Phase phase_ = Phase::Inactive;
    float countdownSeconds_ = 0.0f;
    // 지난 TakeOutput이 눌림으로 보낸 버튼과 키다.
    uint32 sentButtons_ = 0;
    uint64 sentKeys_[VirtualJoystickOutput::KeyWords] = {};
    float opacity_ = 0.0f;
};

} // namespace rocks::ui
