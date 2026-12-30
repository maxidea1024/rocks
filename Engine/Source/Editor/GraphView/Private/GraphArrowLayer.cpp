#include "GraphArrowLayer.h"

#include "GraphNodePaintTools.h"
#include "GraphViewIcons.h"

#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphWireLook.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::editor {

GraphArrowLayer::GraphArrowLayer(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), arrows_(allocator), lookup_(allocator),
      previews_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

GraphArrowLayer::~GraphArrowLayer() noexcept = default;

void GraphArrowLayer::ClearArrows() noexcept {
    if (arrows_.IsEmpty()) {
        return;
    }

    arrows_.Clear();
    lookup_.Clear();
    InvalidatePaint();
}

Result<GraphArrowEntry*> GraphArrowLayer::FindOrAdd(const ArrowKey& key) noexcept {
    if (const usize* found = lookup_.Find(key)) {
        return Result<GraphArrowEntry*>::Success(&arrows_[*found]);
    }

    GraphArrowEntry entry(allocator_);
    entry.from = key.from;
    entry.to = key.to;
    // 연결 노드를 더하며 하나라도 불투명하면 거짓이 된다.
    entry.translucent = key.linked;
    if (auto pushed = arrows_.TryPushBack(Move(entry)); !pushed) {
        return Result<GraphArrowEntry*>::Failure(pushed.Error());
    }

    if (auto inserted = lookup_.Insert(ArrowKey(key), arrows_.Size() - 1); !inserted) {
        (void)arrows_.TryPopBack();
        return Result<GraphArrowEntry*>::Failure(inserted.Error());
    }

    InvalidatePaint();
    return Result<GraphArrowEntry*>::Success(&arrows_[arrows_.Size() - 1]);
}

Result<void> GraphArrowLayer::AddLink(Guid from, Guid to, const GraphPlacedLink& link,
                                      bool translucent) noexcept {
    auto arrow = FindOrAdd(ArrowKey{from, to, true});
    if (!arrow) {
        return Result<void>::Failure(arrow.Error());
    }

    GraphArrowEntry& entry = *arrow.Value();
    entry.translucent = entry.translucent && translucent;
    return entry.links.TryPushBack(link);
}

Result<void> GraphArrowLayer::AddEdge(Guid from, Guid to) noexcept {
    auto arrow = FindOrAdd(ArrowKey{from, to, false});
    return arrow ? Result<void>::Success() : Result<void>::Failure(arrow.Error());
}

const GraphArrowEntry* GraphArrowLayer::FindArrow(Guid from, Guid to, bool linked) const noexcept {
    const usize* found = lookup_.Find(ArrowKey{from, to, linked});
    return found != nullptr ? &arrows_[*found] : nullptr;
}

void GraphArrowLayer::SetView(const GraphViewTransform& view) noexcept {
    if (view == view_) {
        return;
    }

    view_ = view;
    InvalidatePaint();
}

void GraphArrowLayer::SetNodeStyle(const GraphNodeStyle& style) noexcept {
    style_ = style;
    InvalidatePaint();
}

void GraphArrowLayer::SetEmphasis(const Optional<Guid>& target, bool immediate,
                                  float darkFraction) noexcept {
    darkFraction_ = darkFraction;
    InvalidatePaint();
    if (target == emphasis_) {
        return;
    }

    emphasis_ = target;
    if (emphasis_) {
        fade_.Restart(*this, immediate);
    } else {
        fade_.Stop();
    }
}

Result<void> GraphArrowLayer::SetPreviews(Span<const GraphArrowPath> paths) noexcept {
    if (paths.IsEmpty() && previews_.IsEmpty()) {
        return Result<void>::Success();
    }

    previews_.Clear();
    InvalidatePaint();
    return previews_.TryAppend(paths);
}

void GraphArrowLayer::SetHandle(const Optional<GraphArrowEnd>& end) noexcept {
    if (end == handle_) {
        return;
    }

    handle_ = end;
    InvalidatePaint();
}

Vec2 GraphArrowLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphArrowLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return Result<void>::Success();
}

Result<void> GraphArrowLayer::PaintArrow(ui::PaintList& list, int32 layer,
                                         const GraphArrowShape& shape, Vec2 direction,
                                         LinearColor color) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    if (shape.hasLine) {
        const Vec2 points[] = {view_.GraphToPanel(shape.start), view_.GraphToPanel(shape.lineEnd)};
        if (auto painted = list.TryAddLines(
                geometry, points,
                ui::LineStyle{.color = color, .thickness = GraphArrowThickness, .antialias = true},
                layer);
            !painted) {
            return painted;
        }
    }

    const float side = GraphArrowHeadRadius * 2.0f * view_.Zoom();
    const Vec2 size{side, side};
    const Vec2 corner = view_.GraphToPanel(shape.tip) - size * 0.5f;
    const ui::Geometry head =
        geometry.MakeChild(size, ui::AffineTransform2D{1, 0, 0, 1, corner.x, corner.y},
                           RotationTo(direction), {0.5f, 0.5f});
    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(graph_icons::ArrowHead, size);
    brush.fill = ui::ColorRef::Specified(color);
    return list.TryAddBrush(head, brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> GraphArrowLayer::PaintHandle(ui::PaintList& list, int32 layer) const noexcept {
    const GraphArrowEntry* arrow =
        handle_ ? FindArrow(handle_->from, handle_->to, handle_->linked) : nullptr;
    if (arrow == nullptr || !arrow->placed) {
        return Result<void>::Success();
    }

    const float radius = GraphArrowGrabRadius * view_.Zoom();
    const Vec2 center = view_.GraphToPanel(handle_->head ? arrow->shape.tip : arrow->shape.start);
    const Box2<float> box(center - Vec2{radius, radius}, center + Vec2{radius, radius});
    const ui::Geometry place = BoxGeometry(GetGeometry(), box);
    if (auto painted =
            list.TryAddBrush(place, FillBrush(AllCorners(radius)),
                             WithAlpha(style_.selectionColor, style_.disabledBodyAlpha), layer);
        !painted) {
        return painted;
    }

    return list.TryAddBrush(place, OutlineBrush(radius, style_.selectionColor, GraphArrowThickness),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> GraphArrowLayer::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const Vec2 panel = GetGeometry().size;
    const float fraction = emphasis_ ? fade_.FractionAt(list.GetFrameTime().current) : 0.0f;
    // 화살촉과 선의 두께가 패널 안으로 번지는 만큼이다.
    const float margin = GraphArrowHeadRadius * view_.Zoom() + GraphArrowThickness;
    const Box2<float> shown({-margin, -margin}, {panel.x + margin, panel.y + margin});
    for (const GraphArrowEntry& arrow : arrows_) {
        arrow.painted.Reset();
        if (!arrow.placed) {
            continue;
        }

        const Vec2 start = view_.GraphToPanel(arrow.shape.start);
        const Vec2 tip = view_.GraphToPanel(arrow.shape.tip);
        const Box2<float> bounds({math::Min(start.x, tip.x), math::Min(start.y, tip.y)},
                                 {math::Max(start.x, tip.x), math::Max(start.y, tip.y)});
        if (!bounds.Overlaps(shown)) {
            continue;
        }

        LinearColor color = arrow.lit ? style_.selectionColor
                                      : LinearColor::Lerp(style_.titleTextColor,
                                                          style_.activityColor, arrow.activity);
        if (emphasis_ && !arrow.emphasized) {
            color = ApplyWireEmphasis(GraphWireLook{color, GraphArrowThickness}, false,
                                      darkFraction_, fraction)
                        .color;
        }

        color = WithAlpha(color, (arrow.translucent ? style_.disabledBodyAlpha : 1.0f) *
                                     (arrow.faded ? GraphFadedOpacity : 1.0f));
        if (auto painted = PaintArrow(list, layer, arrow.shape, arrow.path.direction, color);
            !painted) {
            return painted;
        }

        arrow.painted = color;
    }

    if (auto painted = PaintHandle(list, layer); !painted) {
        return painted;
    }

    const LinearColor preview = WithAlpha(style_.titleTextColor, style_.disabledBodyAlpha);
    for (const GraphArrowPath& path : previews_) {
        if (auto painted =
                PaintArrow(list, layer, ComputeGraphArrowShape(path), path.direction, preview);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
