#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiScreens/VirtualJoystickImages.h>
#include <UiScreens/VirtualJoystickState.h>

namespace rocks::ui {

class Image;

// 화면 터치 조작(가상 스틱·버튼)을 그리고 손가락을 받는 Element다(UE SVirtualJoystick —
// Docs/Design/TouchInput.ko.md 5.3절). 화면을 채우게 놓는다. 컨트롤의 상호작용 상자만 맞고 그
// 밖은 아래 UI와 게임으로 지나간다. 마우스는 SetMouseActsAsTouch를 켰을 때만 받는다.
//
// 사용 예(게임은 PlayerTouchControls가 대신 한다):
//   (void)joystick->SetControls(controls.View(), images.View(), settings);
//   (void)overlay->TryAddChild(joystick);
//   // 프레임마다
//   joystick->Advance(deltaSeconds);
//   const VirtualJoystickOutput output = joystick->TakeOutput();
//
// 스레드: UI 스레드 전용이다.
class ROCKS_UISCREENS_API VirtualJoystickElement final : public Element {
    ROCKS_UI_ELEMENT(VirtualJoystickElement, Element)

public:
    explicit VirtualJoystickElement(Allocator& allocator) noexcept;
    ~VirtualJoystickElement() noexcept override;

    // 컨트롤과 그림을 바꾼다. 잡고 있던 것은 모두 놓는다. images는 controls와 순서가 같고, 모자란
    // 자리는 그림이 없는 것으로 본다. 오류: images가 더 많으면 InvalidArgument, 할당 실패. 실패하면
    // 앞 컨트롤이 그대로다.
    Result<void> SetControls(Span<const VirtualJoystickControl> controls,
                             Span<const VirtualJoystickImages> images,
                             const VirtualJoystickSettings& settings) noexcept;

    // 숨기거나 보인다. 숨기면 잡고 있던 것을 놓고 손가락을 받지 않는다. 다시 보이면 불투명도가
    // 목표값에서 시작한다. 기본은 보임이다.
    void SetShown(bool shown) noexcept;
    bool IsShown() const noexcept {
        return shown_;
    }

    // 마우스 왼쪽 단추를 손가락 하나로 받는다(input.use_mouse_for_touch가 켜진 동안 — TD28). 끄면
    // 마우스로 잡고 있던 것을 놓는다. 기본은 꺼짐이다.
    void SetMouseActsAsTouch(bool enabled) noexcept;

    // 시간을 흘린다. 자리가 바뀌었으면 다시 배치한다.
    void Advance(float seconds) noexcept;
    // 지금 보낼 값이다. 프레임마다 한 번만 부른다(VirtualJoystickState::TakeOutput).
    VirtualJoystickOutput TakeOutput() noexcept;

    const VirtualJoystickState& State() const noexcept {
        return state_;
    }

    // 자식은 SetControls만 만든다. 늘 Unsupported다.
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;

private:
    // 컨트롤 하나의 자식이다. 그림은 없을 수 있다.
    struct Part {
        SharedPtr<Image> background;
        SharedPtr<Image> thumb;
        // 상호작용 상자다. 보이지 않고 맞기만 한다.
        SharedPtr<Element> zone;
        // 마지막으로 배치한 자리다.
        VirtualJoystickShape arranged;
    };

    Result<void> MakePart(const VirtualJoystickImages& images, Part& part) noexcept;
    Result<void> AttachPart(const Part& part) noexcept;
    void DetachPart(const Part& part) noexcept;
    // 동작의 자리와 불투명도를 화면에 맞춘다.
    void SyncView() noexcept;

    Allocator& allocator_;
    VirtualJoystickState state_;
    Array<Part> parts_;
    bool shown_ = true;
    bool mouseActsAsTouch_ = false;
};

} // namespace rocks::ui
