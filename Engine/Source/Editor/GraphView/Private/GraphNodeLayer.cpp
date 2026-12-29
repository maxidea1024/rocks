#include "GraphNodeLayer.h"

#include "GraphItemGrid.h"
#include "GraphLayerElements.h"
#include "GraphViewLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <NodeGraph/GraphNameOrder.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

// 노드가 그리는 상자다(말풍선과 오류 줄이 넘치는 폭 포함, 그래프 좌표).
Box2<float> NodePaintBounds(const GraphNodeElement& node) noexcept {
    const GraphMargin overhang = node.PaintOverhang();
    const Vec2 position = node.GraphPosition();
    const Vec2 size = node.Layout().size;
    return Box2<float>(
        {position.x - overhang.left, position.y - overhang.top},
        {position.x + size.x + overhang.right, position.y + size.y + overhang.bottom});
}

// 측정한 상자다(측정 전이면 비었다).
Optional<Box2<float>> NodeMeasuredBounds(const GraphNodeElement& node) noexcept {
    const Vec2 size = node.Layout().size;
    if (size.x <= 0.0f || size.y <= 0.0f) {
        return {};
    }

    return Box2<float>(node.GraphPosition(), node.GraphPosition() + size);
}

// 그리기 순서의 앞자리다: 노드, 고른 노드, 연결 노드, 고른 연결 노드.
constexpr uint8 NodePaintRankCount = 4;

uint8 NodePaintRank(const GraphNodeElement& node) noexcept {
    const uint8 selected = node.Selected() ? 1 : 0;
    return node.Content().form == GraphNodeForm::Link ? static_cast<uint8>(selected + 2) : selected;
}

} // namespace

GraphNodeLayer::GraphNodeLayer(Allocator& allocator) noexcept
    : Element(allocator), slots_(allocator), order_(allocator), grid_(MakeGraphItemGrid(allocator)),
      shown_(allocator), changed_(allocator), visible_(allocator), nextVisible_(allocator) {
    // 포인터는 캔버스가 받는다.
    SetVisibility(ui::Visibility::SelfHitTestInvisible);
}

GraphNodeLayer::~GraphNodeLayer() noexcept {
    // 노드 요소는 층보다 오래 살 수 있다.
    for (NodeSlot& slot : slots_) {
        slot.node->SetBoundsSink(nullptr, 0);
    }
}

usize GraphNodeLayer::OrderOf(Guid id) const noexcept {
    return algo::LowerBound(order_.View(), id,
                            [](const OrderedNode& node, const Guid& key) noexcept {
                                return nodegraph::CompareGuid(node.id, key) < 0;
                            });
}

Result<void> GraphNodeLayer::InsertNode(Guid id, const SharedPtr<GraphNodeElement>& node) noexcept {
    const usize at = OrderOf(id);
    if (at < order_.Size() && order_[at].id == id) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    NodeSlot made;
    made.node = node;
    made.id = id;
    auto slot = slots_.TryAdd(Move(made));
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    const uint32 key = slot.Value().index;
    if (auto ordered = order_.TryInsert(OrderedNode{id, key}, at); !ordered) {
        (void)slots_.TryRemove(slot.Value());
        return ordered;
    }

    if (auto inserted = TryInsertChild(at, SharedPtr<ui::Element>(node)); !inserted) {
        (void)order_.TryRemoveAt(at);
        (void)slots_.TryRemove(slot.Value());
        return inserted;
    }

    node->SetDetail(view_.Detail());
    node->SetEditorsShown(EditorsShown());
    node->SetBoundsSink(this, key);
    NoteNodeBounds(key);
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

void GraphNodeLayer::RemoveNode(Guid id) noexcept {
    const usize at = OrderOf(id);
    if (at >= order_.Size() || !(order_[at].id == id)) {
        return;
    }

    const uint32 key = order_[at].key;
    NodeSlot& slot = slots_.ElementAt(key);
    const SharedPtr<GraphNodeElement> node = slot.node;
    node->SetBoundsSink(nullptr, 0);
    if (!slot.bounds.IsNull()) {
        (void)grid_.TryRemove(slot.bounds);
    }

    (void)slots_.TryRemove(slots_.HandleAt(key));
    (void)order_.TryRemoveAt(at);
    DropVisible(*node);
    (void)RemoveChild(*node);
    InvalidateArrangement();
}

void GraphNodeLayer::ClearNodes() noexcept {
    if (!visible_.IsEmpty()) {
        visible_.Clear();
        InvalidatePaintPlan();
    }

    for (NodeSlot& slot : slots_) {
        slot.node->SetBoundsSink(nullptr, 0);
    }

    grid_.Clear();
    slots_.Clear();
    order_.Clear();
    changed_.Clear();
    changedLost_ = false;
    boundsStale_ = false;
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
    for (uint8 rank = 0; rank < NodePaintRankCount; ++rank) {
        for (usize child = 0; child < ChildCount(); ++child) {
            GraphNodeElement* node = NodeAt(child);
            if (node == nullptr || NodePaintRank(*node) != rank) {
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

void GraphNodeLayer::NoteNodeBounds(uint32 key) noexcept {
    NodeSlot& slot = slots_.ElementAt(key);
    if (!slot.changed) {
        slot.changed = true;
        if (!changedLost_ && !changed_.TryPushBack(key)) {
            // 표지는 남아 있으므로 DrainChanged가 모두 훑어 찾는다.
            changedLost_ = true;
        }
    }

    if (boundsStale_) {
        return;
    }

    if (auto updated = UpdateBounds(key); !updated) {
        // 다음 배치가 모두 다시 맞춘다(RepairBounds).
        boundsStale_ = true;
        Log::Warning(LogGraphView,
                     "A graph node layer could not index a node ({Error}); it indexes all nodes "
                     "again on the next arrange",
                     ErrorCodeName(updated.Error()));
    }
}

Result<void> GraphNodeLayer::UpdateBounds(uint32 key) noexcept {
    NodeSlot& slot = slots_.ElementAt(key);
    const Box2<double> bounds = GraphItemBounds(NodePaintBounds(*slot.node));
    if (!bounds.IsValid()) {
        Log::Warning(LogGraphView,
                     "Graph node {Node} has a position that is not finite; it is not drawn",
                     slot.id);
        if (!slot.bounds.IsNull()) {
            (void)grid_.TryRemove(slot.bounds);
            slot.bounds = {};
        }

        return Result<void>::Success();
    }

    if (!slot.bounds.IsNull()) {
        return grid_.TryUpdateBounds(slot.bounds, bounds);
    }

    auto added = grid_.TryAdd(bounds, key);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    slot.bounds = added.Value();
    return Result<void>::Success();
}

Result<void> GraphNodeLayer::RepairBounds() noexcept {
    if (!boundsStale_) {
        return Result<void>::Success();
    }

    for (const OrderedNode& node : order_) {
        if (auto updated = UpdateBounds(node.key); !updated) {
            return updated;
        }
    }

    boundsStale_ = false;
    return Result<void>::Success();
}

GraphNodeElement* GraphNodeLayer::TopNodeAt(Vec2 point, bool skipLinks) const noexcept {
    if (!point.IsFinite()) {
        return nullptr;
    }

    const NodeSlot* top = nullptr;
    uint8 topRank = 0;
    const Box2<double> area = GraphItemBounds(Box2<float>(point, point));
    (void)grid_.Query(area, [&](const spatial::BoundsGridHit& hit) noexcept {
        const NodeSlot& slot = slots_.ElementAt(static_cast<usize>(hit.userValue));
        if (skipLinks && slot.node->Content().form == GraphNodeForm::Link) {
            return spatial::QueryControl::Continue;
        }

        // 오른쪽과 아래 변은 노드 밖이다(크기 0이면 담는 점이 없다).
        const Vec2 local = point - slot.node->GraphPosition();
        const Vec2 size = slot.node->Layout().size;
        if (local.x < 0.0f || local.y < 0.0f || local.x >= size.x || local.y >= size.y) {
            return spatial::QueryControl::Continue;
        }

        const uint8 rank = NodePaintRank(*slot.node);
        if (top == nullptr || rank > topRank ||
            (rank == topRank && nodegraph::CompareGuid(slot.id, top->id) > 0)) {
            top = &slot;
            topRank = rank;
        }

        return spatial::QueryControl::Continue;
    });

    return top != nullptr ? top->node.Get() : nullptr;
}

Result<void> GraphNodeLayer::CollectNodes(const Box2<float>& area,
                                          Array<Guid>& out) const noexcept {
    out.Clear();
    Result<void> collected = Result<void>::Success();
    auto queried =
        grid_.Query(GraphItemBounds(area), [&](const spatial::BoundsGridHit& hit) noexcept {
            const NodeSlot& slot = slots_.ElementAt(static_cast<usize>(hit.userValue));
            const Optional<Box2<float>> bounds = NodeMeasuredBounds(*slot.node);
            if (!bounds || !bounds->Overlaps(area)) {
                return spatial::QueryControl::Continue;
            }

            collected = out.TryPushBack(slot.id);
            return collected ? spatial::QueryControl::Continue : spatial::QueryControl::Stop;
        });
    if (!queried) {
        return Result<void>::Failure(queried.Error());
    }

    if (!collected) {
        return collected;
    }

    algo::Sort(out.View(), [](const Guid& left, const Guid& right) noexcept {
        return nodegraph::CompareGuid(left, right) < 0;
    });
    return Result<void>::Success();
}

bool GraphNodeLayer::EditorsShown() const noexcept {
    return view_.Detail() >= GraphDetail::Medium;
}

void GraphNodeLayer::SetView(const GraphViewTransform& view) noexcept {
    if (view == view_) {
        return;
    }

    const bool before = EditorsShown();
    view_ = view;
    // 숨기기 전 확정은 캔버스가 보기를 바꿀 때(배치 전) 한다. 여기는 배치 안에서도 불린다.
    if (const bool shown = EditorsShown(); shown != before) {
        for (NodeSlot& slot : slots_) {
            slot.node->SetEditorsShown(shown);
        }
    }

    InvalidateArrangement();
    InvalidatePaint();
}

void GraphNodeLayer::SetNodeStyle(const GraphNodeStyle& style) noexcept {
    style_ = style;
    // 화면 밖으로 번지는 폭도 바뀐다.
    InvalidateArrangement();
}

Vec2 GraphNodeLayer::ComputeDesiredSize(float) const noexcept {
    // 캔버스가 자기 크기로 놓는다.
    return {};
}

Result<void> GraphNodeLayer::CollectShown(Vec2 panelSize) noexcept {
    shown_.Clear();
    // 그림자·선택 테두리·hover 테두리가 패널 가장자리 안으로 번지는 노드도 그린다.
    const float margin = math::Max(
        style_.shadowSize, math::Max(style_.selectionOutlineGap + style_.selectionOutlineWidth,
                                     style_.hoverOutlineWidth));
    const Box2<float> panel(view_.PanelToGraph({0.0f, 0.0f}), view_.PanelToGraph(panelSize));
    Result<void> collected = Result<void>::Success();
    auto queried = grid_.Query(
        GraphItemBounds(panel.ExpandedBy({margin, margin})),
        [&](const spatial::BoundsGridHit& hit) noexcept {
            const uint32 key = static_cast<uint32>(hit.userValue);
            const NodeSlot& slot = slots_.ElementAt(key);
            if (slot.node->GetVisibility() == ui::Visibility::Collapsed) {
                return spatial::QueryControl::Continue;
            }

            collected = shown_.TryPushBack(ShownNode{slot.id, key, NodePaintRank(*slot.node)});
            return collected ? spatial::QueryControl::Continue : spatial::QueryControl::Stop;
        });
    if (!queried) {
        return Result<void>::Failure(queried.Error());
    }

    if (!collected) {
        return collected;
    }

    // 뒤에 있는 것이 위에 그려지고 먼저 적중한다(GD-V134).
    algo::Sort(shown_.View(), [](const ShownNode& left, const ShownNode& right) noexcept {
        return left.rank != right.rank ? left.rank < right.rank
                                       : nodegraph::CompareGuid(left.id, right.id) < 0;
    });
    return Result<void>::Success();
}

Result<void> GraphNodeLayer::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (auto repaired = RepairBounds(); !repaired) {
        return repaired;
    }

    if (auto shown = CollectShown(geometry.size); !shown) {
        return shown;
    }

    const float zoom = view_.Zoom();
    nextVisible_.Clear();
    for (const ShownNode& shown : shown_) {
        const SharedPtr<GraphNodeElement> node = slots_.ElementAt(shown.key).node;
        // 레이블을 숨기고 보이는 것은 크기를 바꾸지 않는다(GD-V6).
        node->SetDetail(view_.Detail());
        const Vec2 panel = view_.GraphToPanel(node->GraphPosition());
        if (auto arranged = node->Arrange(geometry.MakeChild(
                node->GetDesiredSize(), ui::AffineTransform2D{zoom, 0, 0, zoom, panel.x, panel.y},
                {}, {}));
            !arranged) {
            return arranged;
        }

        if (auto pushed = nextVisible_.TryPushBack(SharedPtr<ui::Element>(node)); !pushed) {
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

    ui::PaintBoxShadow shadow;
    shadow.blur = style_.shadowSize;
    shadow.color = style_.shadowColor;
    for (const SharedPtr<ui::Element>& node : visible_) {
        // 재경유 점과 연결 노드는 본문이 없어 그림자도 없다(GD-V121).
        const auto& element = static_cast<const GraphNodeElement&>(*node);
        if (element.Selected() || !element.Content().ShowsTitle()) {
            continue;
        }

        const float radius = element.Layout().cornerRadius;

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
