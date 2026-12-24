#include "GraphNodeLayer.h"

#include "GraphLayerElements.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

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
        // 상자 밖에 붙는 말풍선과 재경유 점의 오류 줄도 패널 안에 걸치면 그린다.
        const GraphMargin overhang = node->PaintOverhang();
        const float left = panel.x - overhang.left * zoom;
        const float top = panel.y - overhang.top * zoom;
        const float right = panel.x + (size.x + overhang.right) * zoom;
        const float bottom = panel.y + (size.y + overhang.bottom) * zoom;
        if (right < -margin || bottom < -margin || left > geometry.size.x + margin ||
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

    if (TakeVisibleElements(visible_, nextVisible_)) {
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
        // 재경유 점은 본문이 없어 그림자도 없다(GD-V121).
        const auto& element = static_cast<const GraphNodeElement&>(*node);
        if (element.Selected() || element.Content().reroute) {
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
