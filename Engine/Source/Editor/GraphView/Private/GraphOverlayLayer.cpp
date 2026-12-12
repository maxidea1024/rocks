#include "GraphOverlayLayer.h"

#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

GraphOverlayLayer::GraphOverlayLayer(Allocator& allocator) noexcept : Element(allocator) {
    // 포인터는 캔버스가 받는다.
    SetVisibility(ui::Visibility::HitTestInvisible);
}

void GraphOverlayLayer::SetMarquee(const Optional<Box2<float>>& panelBox) noexcept {
    if (panelBox == marquee_) {
        return;
    }

    marquee_ = panelBox;
    InvalidatePaint();
}

Vec2 GraphOverlayLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphOverlayLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return Result<void>::Success();
}

Result<void> GraphOverlayLayer::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (!marquee_) {
        return Result<void>::Success();
    }

    // 닫힌 사각형이다(마지막 점이 첫 점 — 점선이 모서리에서 이어진다).
    const Box2<float>& box = *marquee_;
    const Vec2 points[] = {{box.min.x, box.min.y},
                           {box.max.x, box.min.y},
                           {box.max.x, box.max.y},
                           {box.min.x, box.max.y},
                           {box.min.x, box.min.y}};
    ui::LineStyle style;
    style.color = GraphMarqueeColor;
    style.thickness = GraphMarqueeLineThickness;
    style.antialias = false;
    style.dashLength = GraphMarqueeDashLength;
    return list.TryAddLines(GetGeometry(), points, style, layer);
}

} // namespace rocks::editor
