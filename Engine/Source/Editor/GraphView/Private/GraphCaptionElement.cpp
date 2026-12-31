#include "GraphCaptionElement.h"

#include "GraphCommentRules.h"
#include "GraphNodePaintTools.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Text/TextOverflow.h>

namespace rocks::editor {

GraphCaptionElement::GraphCaptionElement(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

Result<void> GraphCaptionElement::Initialize(const SharedPtr<ui::TextLabel>& ellipsis) noexcept {
    auto made = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    label_ = made.Value();
    label_->SetEllipsisMarker(ellipsis);
    label_->SetOverflow(ui::TextOverflow::End);
    label_->SetClipToBounds(true);
    return Result<void>::Success();
}

Result<void> GraphCaptionElement::SetCaption(const SharedPtr<ui::TextShaper>& shaper,
                                             const Text& text,
                                             const GraphNodeStyle& style) noexcept {
    style_ = style;
    ApplyTextColor();
    return label_->BindText(text, shaper, style_.bubbleFont);
}

void GraphCaptionElement::SetLevel(float level) noexcept {
    if (level == level_) {
        return;
    }

    level_ = level;
    ApplyTextColor();
    InvalidatePaint();
}

LinearColor GraphCaptionElement::Fill() const noexcept {
    return LinearColor::Lerp(style_.bubbleColor, style_.activityColor, level_);
}

void GraphCaptionElement::ApplyTextColor() noexcept {
    const ui::ColorRef color = ui::ColorRef::Specified(GraphCommentTextColor(Fill()));
    if (!(label_->GetColor() == color)) {
        label_->SetColor(color);
    }
}

Vec2 GraphCaptionElement::TextSize() const noexcept {
    const Vec2 text = label_->GetDesiredSize();
    return {math::Min(text.x, GraphCaptionMaxWidth),
            math::Min(text.y, label_->LineStride() * GraphCaptionMaxLines)};
}

Vec2 GraphCaptionElement::ComputeDesiredSize(float) const noexcept {
    const float pad = style_.bubblePadding * 2.0f;
    return TextSize() + Vec2{pad, pad};
}

Result<void> GraphCaptionElement::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const Vec2 origin{style_.bubblePadding, style_.bubblePadding};
    return label_->Arrange(BoxGeometry(geometry, Box2<float>(origin, origin + TextSize())));
}

Result<void> GraphCaptionElement::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Brush brush =
        ui::Brush::RoundedBox(Fill(), AllCorners(style_.bubbleCornerRadius),
                              style_.bubbleBorderColor, style_.bubbleBorderWidth);
    return list.TryAddBrush(GetGeometry(), brush, LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
