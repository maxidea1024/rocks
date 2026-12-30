#include "GraphInnerPinCell.h"

#include "GraphInnerPinsElement.h"

#include <UiFramework/Application/Application.h>

namespace rocks::editor {

GraphInnerPinCell::GraphInnerPinCell(Allocator& allocator, GraphInnerPinsElement& owner,
                                     const GraphInnerPinRef& pin) noexcept
    : Element(allocator), owner_(&owner), pin_(pin) {
}

ui::PointerReply GraphInnerPinCell::Press(const ui::PointerEvent& event) noexcept {
    if (event.button == input::MouseButton::Right) {
        // 그림 밖의 오른쪽 누름은 노드의 것이다.
        return {.handled = owner_->IsOnIcon(pin_, event.position)};
    }

    if (event.button != input::MouseButton::Left) {
        return {};
    }

    const ui::Application* app = ui::Application::Find(*this);
    if (app != nullptr && app->IsAltDown(event.userId)) {
        owner_->Break(pin_);
        return {.handled = true};
    }

    owner_->BeginWire(pin_, event.position);
    return {.handled = true, .capture = true};
}

ui::PointerReply GraphInnerPinCell::Release(const ui::PointerEvent& event) noexcept {
    if (event.button == input::MouseButton::Right && owner_->IsOnIcon(pin_, event.position)) {
        owner_->OpenMenu(pin_, event.position, event.userId);
        return {.handled = true};
    }

    if (event.button != input::MouseButton::Left || !owner_->IsWiring()) {
        return {};
    }

    owner_->EndWire(event.position);
    return {.handled = true, .releaseCapture = true};
}

ui::PointerReply GraphInnerPinCell::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (owner_ == nullptr || !owner_->IsEditable()) {
        return {};
    }

    switch (event.type) {
    case ui::PointerEventType::Down:
        return Press(event);
    case ui::PointerEventType::Up:
        return Release(event);
    case ui::PointerEventType::Move:
        if (owner_->IsWiring()) {
            owner_->MoveWire(event.position);
            return {.handled = true};
        }

        break;
    default:
        break;
    }

    return {};
}

void GraphInnerPinCell::OnPointerCaptureLost(ui::PointerSource, uint32, uint32) noexcept {
    if (owner_ != nullptr) {
        owner_->CancelWire();
    }
}

void GraphInnerPinCell::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    isHovered_ = true;
    InvalidatePaint();
}

void GraphInnerPinCell::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    isHovered_ = false;
    InvalidatePaint();
}

Result<void> GraphInnerPinCell::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    return owner_ != nullptr ? owner_->PaintCell(*this, list, layer) : Result<void>::Success();
}

} // namespace rocks::editor
