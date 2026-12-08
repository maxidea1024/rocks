#include "NumericEntryLabel.h"

#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

NumericEntryLabel::NumericEntryLabel(Allocator& allocator, ColorRef background) noexcept
    : Element(allocator), background_(background) {
    SetVisibility(Visibility::HitTestInvisible);
}

Vec2 NumericEntryLabel::ComputeDesiredSize(float) const noexcept {
    const Element* text = ChildAt(0);
    const Vec2 inner = text ? text->GetDesiredSize() : Vec2{};
    return {inner.x + padding_.x + padding_.z, inner.y + padding_.y + padding_.w};
}

Result<void> NumericEntryLabel::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    Element* text = ChildAt(0);
    if (!text) {
        return Result<void>::Success();
    }

    // 글자는 세로 가운데다(UE BuildLabel VAlign_Center).
    const Vec2 inner = text->GetDesiredSize();
    const float top = (geometry.size.y - inner.y) * 0.5f;
    return text->ArrangeIfNeeded(
        GetGeometry().MakeChild(inner, {1, 0, 0, 1, padding_.x, top}, {}, {}));
}

void NumericEntryLabel::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const Vec4 padding = host.Metric(NumericEntryLabelTextPaddingMetric);
    const float radius = host.Metric(NumericEntryLabelCornerRadiusMetric);
    if (padding != padding_) {
        padding_ = padding;
        InvalidateLayout();
    }

    if (radius != cornerRadius_) {
        cornerRadius_ = radius;
        InvalidatePaintPlan();
    }
}

Result<void> NumericEntryLabel::OnPaint(PaintList& list, int32 layer) const noexcept {
    const StyleColorContext context = list.ColorContext();
    StyleBrush brush =
        StyleBrush::RoundedBox(LinearColor{1, 1, 1, 1}, cornerRadius_, LinearColor{0, 0, 0, 0}, 0);
    brush.fill = background_;
    return list.TryAddBrush(GetGeometry(), brush.Resolve(list.Theme(), context), {1, 1, 1, 1},
                            layer);
}

} // namespace rocks::ui
