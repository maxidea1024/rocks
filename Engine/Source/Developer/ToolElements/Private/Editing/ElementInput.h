#pragma once

#include <Core/Optional.h>
#include <ToolElements/Editing/SelectMode.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>

// 편집 화면들이 함께 쓰는 입력 도우미다.
namespace rocks::ui {

// 창 좌표를 요소의 로컬 픽셀로 바꾼다. 크기가 0으로 눌린 요소면 비어 있다.
inline Optional<Vec2> LocalPoint(const Element& element, Vec2 position) noexcept {
    AffineTransform2D inverse;
    if (!element.GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    return inverse.Apply(position);
}

// 누르고 있는 수정 키다. 앱에 붙지 않은 요소면 모두 거짓이다.
struct ModifierKeys {
    bool shift = false;
    bool control = false;
    bool alt = false;
};

inline ModifierKeys ModifiersOf(const Element& element, uint32 user) noexcept {
    const Application* app = Application::Find(element);
    return app ? ModifierKeys{app->IsShiftDown(user), app->IsControlDown(user),
                              app->IsAltDown(user)}
               : ModifierKeys{};
}

// 누름을 처리하기 전에 초점을 받는다. Application은 누름을 보낸 뒤에 초점을 옮기므로, 그대로 두면
// 다른 글자 칸의 늦은 확정이 새로 고른 것에 써진다. 초점을 옮기지 못해도 누름은 계속한다.
inline void TakePointerFocus(Element& element, uint32 user) noexcept {
    if (Application* app = Application::Find(element)) {
        (void)app->SetFocus(user, element, FocusCause::Pointer);
    }
}

// 수정 키가 뜻하는 선택 방식이다(Docs/Design/UiToolkit 53.12.4절).
inline SelectMode SelectModeOf(const ModifierKeys& keys) noexcept {
    return keys.shift     ? SelectMode::Add
           : keys.alt     ? SelectMode::Remove
           : keys.control ? SelectMode::Toggle
                          : SelectMode::Replace;
}

} // namespace rocks::ui
