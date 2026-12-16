#include "GraphNodeLayer.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

// 두 목록이 같은 요소를 같은 순서로 담는지다.
bool SameElements(const Array<SharedPtr<ui::Element>>& left,
                  const Array<SharedPtr<ui::Element>>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].Get() != right[index].Get()) {
            return false;
        }
    }

    return true;
}

} // namespace

GraphNodeLayer::GraphNodeLayer(Allocator& allocator) noexcept
    : Element(allocator), visible_(allocator), nextVisible_(allocator) {
    // 포인터는 캔버스가 받는다.
    SetVisibility(ui::Visibility::SelfHitTestInvisible);
}

Result<void> GraphNodeLayer::InsertNode(usize index,
                                        const SharedPtr<GraphNodeElement>& node) noexcept {
    const usize at = index < ChildCount() ? index : ChildCount();
    if (auto inserted = TryInsertChild(at, SharedPtr<ui::Element>(node)); !inserted) {
        return inserted;
    }

    node->SetDetail(view_.Detail());
    InvalidateArrangement();
    return Result<void>::Success();
}

void GraphNodeLayer::DropVisible(const ui::Element& node) noexcept {
    for (usize index = 0; index < visible_.Size(); ++index) {
        if (visible_[index].Get() == &node) {
            (void)visible_.TryRemoveAt(index);
            InvalidatePaintPlan();
            return;
        }
    }
}

void GraphNodeLayer::RemoveNode(GraphNodeElement& node) noexcept {
    DropVisible(node);
    (void)RemoveChild(node);
    InvalidateArrangement();
}

void GraphNodeLayer::ClearNodes() noexcept {
    if (!visible_.IsEmpty()) {
        visible_.Clear();
        InvalidatePaintPlan();
    }

    while (ChildCount() > 0) {
        Element* child = ChildAt(ChildCount() - 1);
        if (child == nullptr || !RemoveChild(*child)) {
            break;
        }
    }

    InvalidateArrangement();
}

GraphNodeElement* GraphNodeLayer::NodeAt(usize index) const noexcept {
    Element* child = ChildAt(index);
    return child != nullptr ? static_cast<GraphNodeElement*>(child) : nullptr;
}

GraphNodeElement* GraphNodeLayer::NodeInPaintOrder(usize index) const noexcept {
    usize seen = 0;
    for (int32 pass = 0; pass < 2; ++pass) {
        const bool selected = pass == 1;
        for (usize child = 0; child < ChildCount(); ++child) {
            GraphNodeElement* node = NodeAt(child);
            if (node == nullptr || node->Selected() != selected) {
                continue;
            }

            if (seen == index) {
                return node;
            }

            ++seen;
        }
    }

    return nullptr;
}

void GraphNodeLayer::SetView(const GraphViewTransform& view) noexcept {
    if (view == view_) {
        return;
    }

    view_ = view;
    const GraphDetail detail = view.Detail();
    for (usize index = 0; index < ChildCount(); ++index) {
        if (GraphNodeElement* node = NodeAt(index)) {
            node->SetDetail(detail);
        }
    }

    InvalidateArrangement();
    InvalidatePaint();
}

void GraphNodeLayer::SetNodeStyle(const GraphNodeStyle& style) noexcept {
    style_ = style;
    InvalidatePaint();
}

Vec2 GraphNodeLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphNodeLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float zoom = view_.Zoom();
    // 그림자·선택 테두리·hover 테두리가 패널 가장자리 안으로 번지는 노드도 그린다.
    const float margin = math::Max(style_.shadowSize, math::Max(style_.selectionOutlineGap +
                                                                    style_.selectionOutlineWidth,
                                                                style_.hoverOutlineWidth)) *
                         zoom;
    nextVisible_.Clear();
    // 선택되지 않은 노드를 먼저, 선택 노드를 나중에 놓는다(그리기·적중 순서).
    for (usize step = 0; step < ChildCount() * 2; ++step) {
        const bool selectedPass = step >= ChildCount();
        const usize index = selectedPass ? step - ChildCount() : step;
        GraphNodeElement* node = NodeAt(index);
        if (node == nullptr || node->GetVisibility() == ui::Visibility::Collapsed ||
            node->Selected() != selectedPass) {
            continue;
        }

        const Vec2 size = node->GetDesiredSize();
        const Vec2 panel = view_.GraphToPanel(node->GraphPosition());
        const float right = panel.x + size.x * zoom;
        const float bottom = panel.y + size.y * zoom;
        // 위로 붙는 말풍선도 패널 안에 걸치면 그린다.
        const float top = panel.y - node->TopOverhang() * zoom;
        if (right < -margin || bottom < -margin || panel.x > geometry.size.x + margin ||
            top > geometry.size.y + margin) {
            continue;
        }

        if (auto arranged = node->Arrange(geometry.MakeChild(
                size, ui::AffineTransform2D{zoom, 0, 0, zoom, panel.x, panel.y}, {}, {}));
            !arranged) {
            return arranged;
        }

        if (auto pushed = nextVisible_.TryPushBack(ChildRefAt(index)); !pushed) {
            return pushed;
        }
    }

    if (!SameElements(visible_, nextVisible_)) {
        Array<SharedPtr<ui::Element>> previous =
            static_cast<Array<SharedPtr<ui::Element>>&&>(visible_);
        visible_ = static_cast<Array<SharedPtr<ui::Element>>&&>(nextVisible_);
        nextVisible_ = static_cast<Array<SharedPtr<ui::Element>>&&>(previous);
        InvalidatePaintPlan();
    }

    return Result<void>::Success();
}

Result<void> GraphNodeLayer::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    // 선택되지 않은 노드 그림자를 모든 노드 본문보다 먼저 그린다(GD-V17). LowestDetail은 그림자를
    // 끈다(GD-V7).
    if (view_.Detail() == GraphDetail::Lowest || style_.shadowSize <= 0.0f) {
        return Result<void>::Success();
    }

    const float radius = style_.bodyCornerRadius;
    ui::PaintBoxShadow shadow;
    shadow.blur = style_.shadowSize;
    shadow.color = style_.shadowColor;
    for (const SharedPtr<ui::Element>& node : visible_) {
        if (static_cast<const GraphNodeElement&>(*node).Selected()) {
            continue;
        }

        const ui::Geometry& geometry = node->GetGeometry();
        if (geometry.size.x <= 0.0f || geometry.size.y <= 0.0f) {
            continue;
        }

        if (auto painted =
                list.TryAddBoxShadow(geometry, Vec4{radius, radius, radius, radius}, shadow, layer);
            !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Span<const SharedPtr<ui::Element>> GraphNodeLayer::PaintChildren() const noexcept {
    return visible_.View();
}

Span<const SharedPtr<ui::Element>> GraphNodeLayer::HitTestChildren() const noexcept {
    return visible_.View();
}

} // namespace rocks::editor
