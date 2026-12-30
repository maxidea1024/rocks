#include "FilterChip.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

FilterChip::FilterChip(Allocator& allocator) noexcept : Button(allocator) {
}

void FilterChip::SetOnRequest(RequestHandler&& handler) noexcept {
    request_ = Move(handler);
}

void FilterChip::SetOnContextRequest(ContextRequest&& request) noexcept {
    context_ = Move(request);
}

void FilterChip::SetFilterEnabled(bool enabled) noexcept {
    enabled_ = enabled;
}

bool FilterChip::IsFilterEnabled() const noexcept {
    return enabled_;
}

void FilterChip::Send(Request request) noexcept {
    request_.ExecuteIfBound(request);
}

void FilterChip::OnActivated() noexcept {
    // Ctrl·Alt 누름은 묶음 동작이다(UE SFilterCheckBox::OnMouseButtonUp).
    const Application* app = Application::Find(*this);
    const uint32 user = ActivatingUser();
    // 두 번째 누름은 이것만 켠다(UE FilterDoubleClicked — 첫 누름은 이미 켬·끔을 바꿨다).
    const bool doubleClick = pressClicks_ >= 2 && ActivatingCause() == FocusCause::Pointer;
    pressClicks_ = 1;
    if (doubleClick) {
        Send(Request::EnableOnly);
    } else if (app && app->IsControlDown(user)) {
        Send(Request::EnableAll);
    } else if (app && app->IsAltDown(user)) {
        Send(Request::DisableAll);
    } else {
        Send(Request::Toggle);
    }
}

PointerReply FilterChip::OnPointerEvent(const PointerEvent& event) noexcept {
    const bool press = event.type == PointerEventType::Down;
    const bool release = event.type == PointerEventType::Up;
    if (event.source == PointerSource::Mouse && (press || release)) {
        if (event.button == input::MouseButton::Right) {
            // 누름도 받는다(뒤 요소로 가지 않게) — 메뉴는 놓을 때 연다(UE 문맥 메뉴와 같다).
            if (release && context_.IsBound()) {
                AffineTransform2D inverse;
                if (GetGeometry().render.TryInverse(inverse)) {
                    context_.Execute(inverse.Apply(event.position), event.userId,
                                     FocusCause::Pointer);
                } else {
                    Log::Warning(
                        LogToolElements,
                        "A filter chip menu could not open: the chip transform is singular");
                }
            }

            return {.handled = true};
        }

        if (event.button == input::MouseButton::Middle) {
            if (release && GetGeometry().Contains(event.position)) {
                Send(Request::Remove);
            }

            return {.handled = true};
        }

        if (event.button == input::MouseButton::Left && press) {
            // 누름·놓기는 Button이 다룬다(capture·밖에서 놓기). 활성화 때 연속 횟수를 본다.
            pressClicks_ = event.clickCount;
        }
    }

    return Button::OnPointerEvent(event);
}

KeyReply FilterChip::OnKeyEvent(const KeyEvent& key) noexcept {
    // Shift+F10은 칩 가운데에 문맥 메뉴를 연다(Windows 관례 — 22.7a절).
    if (key.input.type == input::InputEventType::KeyDown && key.input.key == input::Key::F10 &&
        key.chord.shift && !key.chord.control && !key.chord.alt && context_.IsBound()) {
        context_.Execute(GetGeometry().size * 0.5f, key.user, FocusCause::Navigation);
        return KeyReply::Handled();
    }

    return Button::OnKeyEvent(key);
}

AccessibleRole FilterChip::GetAccessibleRole() const noexcept {
    return AccessibleRole::CheckBox;
}

AccessibleActions FilterChip::GetAccessibleActions() const noexcept {
    return AccessibleActions(AccessibleAction::Toggle);
}

AccessibleState FilterChip::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.checked = enabled_ ? AccessibleCheck::Checked : AccessibleCheck::Unchecked;
    return state;
}

} // namespace rocks::ui
