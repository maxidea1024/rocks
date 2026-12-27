#pragma once

#include <Object/ObjectHandle.h>
#include <UiCore/Element.h>
#include <UiWorld/WorldWidgetFocus.h>
#include <Input/InputEvent.h>
#include <World/World.h>

namespace rocks::ui {

// 월드 위젯을 가리키고 누르는 포인터 하나의 상태다. 무엇을 가리키는지는 부르는 쪽이 광선으로 정한다
// (상호작용 컴포넌트는 World 질의, 플레이어 마우스는 화면 시점). 누름을 잡은(capture) 위젯이 있으면
// 놓을 때까지 그 위젯이 사건을 받는다.
//
// 사용 예:
//   pointer.SetRay(origin, direction);
//   pointer.SetHovered(world, user, hitComponent);
//   auto pressed = pointer.Press(world, user, focus, input::MouseButton::Left);
//
// 스레드: World의 게임 lane 전용이다. 부르는 쪽이 World 접근 범위(ObjectAccessScope)를 연다.
class ROCKS_UIWORLD_API WorldWidgetPointer {
public:
    explicit WorldWidgetPointer(PointerSource source = PointerSource::Mouse,
                                uint32 index = 0) noexcept
        : source_(source), index_(index) {
    }

    PointerSource Source() const noexcept {
        return source_;
    }

    uint32 Index() const noexcept {
        return index_;
    }

    // 가리키는 위젯이다(없으면 null).
    ObjectHandle Hovered() const noexcept {
        return hovered_;
    }

    // 다음 사건이 쓸 광선이다.
    void SetRay(const Vec3d& origin, const Vec3d& direction) noexcept;
    // 가리키는 위젯을 바꾸고 옛 위젯에서 이 포인터의 hover를 지운다. 바뀌었으면 참이다.
    bool SetHovered(World& world, uint32 user, ObjectHandle component) noexcept;
    // 누름을 잡은 위젯이 있는지다.
    bool HasCapture(World& world, uint32 user) noexcept;
    // 사건 하나를 받을 위젯에 보낸다(position은 광선이 정한다). 받을 위젯이 없으면 거짓이다.
    Result<bool> Route(World& world, uint32 user, PointerEvent event) noexcept;
    // 누름을 보내고 capture와 focus를 정리한다. 초점을 받는 것이 없는 자리를 누르면 focus가
    // 없어진다.
    Result<bool> Press(World& world, uint32 user, WorldWidgetFocus& focus,
                       input::MouseButton button, uint8 clickCount = 1) noexcept;
    Result<bool> Release(World& world, uint32 user, input::MouseButton button) noexcept;
    // 누름을 취소하고 hover를 지운다.
    void Reset(World& world, uint32 user) noexcept;

private:
    // component에서 이 포인터의 hover를 지운다(없는 위젯이면 아무 일도 없다).
    void Leave(World& world, uint32 user, ObjectHandle component) noexcept;
    ObjectHandle Target(World& world, uint32 user) noexcept;

    PointerSource source_;
    uint32 index_;
    Vec3d origin_{};
    Vec3d direction_{};
    ObjectHandle hovered_{};
    ObjectHandle captured_{};
};

} // namespace rocks::ui
