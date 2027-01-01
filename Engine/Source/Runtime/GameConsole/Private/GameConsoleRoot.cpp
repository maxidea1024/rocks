#include "GameConsoleRoot.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/KeyEvent.h>

namespace rocks::detail {

GameConsoleRoot::GameConsoleRoot(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> GameConsoleRoot::TryAddChild(const SharedPtr<ui::Element>& child) noexcept {
    return ChildCount() == 0 ? Element::TryAddChild(child)
                             : Result<void>::Failure(ErrorCode::AlreadyExists);
}

void GameConsoleRoot::SetOnEscape(Delegate<void()> onEscape) noexcept {
    onEscape_ = Move(onEscape);
}

void GameConsoleRoot::SetHeightRatio(float ratio) noexcept {
    if (!math::IsFinite(ratio)) {
        return;
    }

    const float clamped = math::Clamp(ratio, MinimumHeightRatio, MaximumHeightRatio);
    if (clamped != heightRatio_) {
        heightRatio_ = clamped;
        InvalidateLayout();
    }
}

void GameConsoleRoot::SetBottomAt(Vec2 position) noexcept {
    ui::AffineTransform2D inverse;
    const ui::Geometry& geometry = GetGeometry();
    if (geometry.size.y > 0.0f && geometry.render.TryInverse(inverse)) {
        SetHeightRatio(inverse.Apply(position).y / geometry.size.y);
    }
}

Vec2 GameConsoleRoot::ComputeDesiredSize(float) const noexcept {
    const Element* const child = ChildAt(0);
    return child != nullptr ? child->SlotDesiredSize() : Vec2{};
}

Result<void> GameConsoleRoot::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Element* const child = ChildAt(0);
    if (child == nullptr) {
        return Result<void>::Success();
    }

    const Vec2 size(geometry.size.x, geometry.size.y * heightRatio_);
    return child->ArrangeInSlot(GetGeometry().MakeChild(size, {}, {}, {}));
}

ui::KeyReply GameConsoleRoot::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && key.input.key == input::Key::Escape) {
        if (!key.input.repeat) {
            onEscape_.ExecuteIfBound();
        }

        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply GameConsoleRoot::OnPointerEvent(const ui::PointerEvent&) noexcept {
    // 빈 자리의 누름과 휠이 아래 UI나 게임에 닿지 않게 한다.
    return {.handled = true};
}

} // namespace rocks::detail
