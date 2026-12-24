#pragma once

#include <Input/InputEvent.h>
#include <Input/InputTypes.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks::ui {

// 월드 위젯들 사이를 옮겨 다니는 UI 사용자 하나의 키보드 focus다. 월드 위젯은 저마다 자기
// Application을 가지므로, 사용자의 focus가 한 위젯에만 있도록 옮길 때 옛 위젯의 focus를 지운다
// (Docs/Design/UiToolkit 53.11.5절).
class ROCKS_UIWORLD_API WorldWidgetFocus {
public:
    ObjectHandle Component() const noexcept {
        return component_;
    }

    // focus가 component의 창으로 옮겨 갔다(null이면 없음). 옛 위젯의 focus와 패드 누름을 지우고, 새
    // 위젯에는 지금 패드 상태를 알려 이미 눌린 단추가 새 누름이 되지 않게 한다. 옛 위젯의 focus
    // 잃음 처리기(글자 확정 등)가 돈다.
    void MoveTo(World& world, uint32 user, ObjectHandle component) noexcept;
    // 위젯을 부르지 않고 focus만 잊는다. 사본으로 MoveTo를 부르기 전에 원본을 비울 때 쓴다.
    void Forget() noexcept {
        component_ = {};
    }

    // 패드 상태를 기억한다. 위젯에는 보내지 않는다.
    void NoteGamepad(const input::InputEvent& event) noexcept;
    // focus를 가진 위젯에 키·글자·패드 상태를 보낸다. 위젯이 처리했으면 참이고, focus가 없으면
    // 거짓이다.
    Result<bool> RouteKey(World& world, uint32 user, const input::InputEvent& event) noexcept;

private:
    ObjectHandle component_{};
    input::GamepadSnapshot gamepads_[input::MaxGamepads];
};

} // namespace rocks::ui
