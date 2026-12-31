#include "GraphNodeMarkLayer.h"

#include "GraphNodePaintTools.h"

#include <Core/Move.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::editor {

GraphNodeMarkLayer::GraphNodeMarkLayer(Allocator& allocator) noexcept
    : Element(allocator), marks_(allocator), next_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

void GraphNodeMarkLayer::Commit(const GraphViewTransform& view) noexcept {
    const bool same = marks_ == next_ && (marks_.IsEmpty() || view_ == view);
    view_ = view;
    if (same) {
        return;
    }

    Array<GraphPlacedNodeMark> previous = Move(marks_);
    marks_ = Move(next_);
    next_ = Move(previous);
    InvalidatePaint();
}

void GraphNodeMarkLayer::Clear() noexcept {
    next_.Clear();
    if (!marks_.IsEmpty()) {
        marks_.Clear();
        InvalidatePaint();
    }
}

Box2<float> GraphNodeMarkLayer::BoundsOf(const GraphPlacedNodeMark& mark) const noexcept {
    const float half = GraphNodeMarkSize * 0.5f * view_.Zoom();
    const Vec2 center = view_.GraphToPanel(mark.corner);
    return Box2<float>(center - Vec2{half, half}, center + Vec2{half, half});
}

Optional<Guid> GraphNodeMarkLayer::HitMark(Vec2 panelPoint) const noexcept {
    for (usize index = marks_.Size(); index > 0; --index) {
        const Box2<float> box = BoundsOf(marks_[index - 1]);
        if (panelPoint.x >= box.min.x && panelPoint.y >= box.min.y && panelPoint.x < box.max.x &&
            panelPoint.y < box.max.y) {
            return marks_[index - 1].node;
        }
    }

    return {};
}

Optional<Box2<float>> GraphNodeMarkLayer::MarkBounds(Guid node) const noexcept {
    for (const GraphPlacedNodeMark& mark : marks_) {
        if (mark.node == node) {
            return BoundsOf(mark);
        }
    }

    return {};
}

Vec2 GraphNodeMarkLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphNodeMarkLayer::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const Box2<float> panel({0.0f, 0.0f}, GetGeometry().size);
    for (const GraphPlacedNodeMark& mark : marks_) {
        const Box2<float> box = BoundsOf(mark);
        if (!box.Overlaps(panel)) {
            continue;
        }

        ui::StyleBrush brush = ui::StyleBrush::SvgForeground(mark.mark.icon, box.max - box.min);
        brush.fill = mark.mark.color;
        if (auto painted = list.TryAddBrush(BoxGeometry(GetGeometry(), box),
                                            brush.Resolve(list.Theme(), list.ColorContext()),
                                            LinearColor{1, 1, 1, mark.mark.opacity}, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
