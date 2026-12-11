#include "CommandBindingRow.h"

namespace rocks::ui {

CommandBindingRow::CommandBindingRow(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> CommandBindingRow::Initialize(const Text& label,
                                           const SharedPtr<Element>& content) noexcept {
    if (content_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!content) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto added = TryAddChild(content); !added) {
        return added;
    }

    label_ = label.Clone();

    content_ = content;
    return Result<void>::Success();
}

AccessibleRole CommandBindingRow::GetAccessibleRole() const noexcept {
    return AccessibleRole::ListItem;
}

Text CommandBindingRow::DefaultAccessibleText() const noexcept {
    return label_.Clone();
}

Vec2 CommandBindingRow::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2{};
}

Result<void> CommandBindingRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_) {
        return Result<void>::Success();
    }

    return content_->ArrangeIfNeeded(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::ui
