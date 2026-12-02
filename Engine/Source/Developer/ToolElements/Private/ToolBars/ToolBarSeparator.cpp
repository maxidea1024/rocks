#include <Core/Math/MathUtility.h>
#include <ToolElements/ToolBars/ToolBarSeparator.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

ToolBarSeparator::ToolBarSeparator(Allocator& allocator) noexcept : Element(allocator) {
    SetVisibility(Visibility::HitTestInvisible);
}

Result<void> ToolBarSeparator::SetStyle(const ToolBarStyle& style) noexcept {
    if (!math::IsFinite(style.separatorThickness) || style.separatorThickness < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    brush_ = style.separator;
    thickness_ = style.separatorThickness;
    padding_ = style.separatorPadding;
    InvalidateLayout();
    return Result<void>::Success();
}

Vec2 ToolBarSeparator::ComputeDesiredSize(float) const noexcept {
    return {thickness_ + padding_.x + padding_.z, 0.0f};
}

Result<void> ToolBarSeparator::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (brush_.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    const float height = GetGeometry().size.y - padding_.y - padding_.w;
    if (height <= 0 || thickness_ <= 0) {
        return Result<void>::Success();
    }

    const Geometry line =
        GetGeometry().MakeChild({thickness_, height}, {1, 0, 0, 1, padding_.x, padding_.y}, {}, {});
    return list.TryAddBrush(line, brush_.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui
