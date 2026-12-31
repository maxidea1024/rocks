#include "GraphNodeLayer.h"
#include "GraphNodeMarkLayer.h"

#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeMarkSource.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 편집기가 노드에 다는 누를 수 있는 표시다(Docs/Design/NodeGraph 11.4.25절 GD-V184). 표시의 넓이는
// 대부분 노드의 밖이라 층의 단추가 아니라 캔버스가 누름을 받는다.
namespace rocks::editor {

void GraphCanvas::SetNodeMarkSource(const SharedPtr<GraphNodeMarkSource>& source) noexcept {
    if (source.Get() == nodeMarkSource_.Get()) {
        return;
    }

    DropNodeMarkPress();
    nodeMarkSource_ = source;
    if (!source && nodeMarkLayer_.Get() != nullptr) {
        nodeMarkLayer_->Clear();
        SetHoverNodeMark({});
    }

    RefreshNodeMarks();
}

void GraphCanvas::RefreshNodeMarks() noexcept {
    // 다음 배치가 화면 둘레의 노드에 묻는다.
    ++nodeMarkRevision_;
    InvalidateArrangement();
    if (hoveredNodeMark_) {
        UpdateToolTip();
    }
}

Optional<Box2<float>> GraphCanvas::NodeMarkBounds(Guid node) const noexcept {
    return nodeMarkLayer_.Get() != nullptr ? nodeMarkLayer_->MarkBounds(node)
                                           : Optional<Box2<float>>();
}

Optional<Guid> GraphCanvas::NodeMarkAt(Vec2 panelPoint) const noexcept {
    return nodeMarkSource_ && nodeMarkLayer_.Get() != nullptr ? nodeMarkLayer_->HitMark(panelPoint)
                                                              : Optional<Guid>();
}

void GraphCanvas::SetHoverNodeMark(const Optional<Guid>& node) noexcept {
    if (node == hoveredNodeMark_) {
        return;
    }

    hoveredNodeMark_ = node;
    UpdateToolTip();
}

Text GraphCanvas::HoveredNodeMarkToolTip() const noexcept {
    return hoveredNodeMark_ && nodeMarkSource_ ? nodeMarkSource_->ToolTip(*hoveredNodeMark_)
                                               : Text();
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakeNodeMarkToolTip() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const Text text = HoveredNodeMarkToolTip();
    // 누르는 동안에는 뜨지 않는다.
    if (text.IsEmpty() || leftGesture_ != LeftGesture::None || panning_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::ToolTipTextSize(*this));
    if (!label) {
        return Made::Failure(label.Error());
    }

    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
    if (!tip) {
        return Made::Failure(tip.Error());
    }

    if (auto constructed = tip.Value()->Construct({.text = label.Value()}); !constructed) {
        return Made::Failure(constructed.Error());
    }

    return Made::Success(SharedPtr<ui::Element>(Move(tip.Value())));
}

ui::PointerReply GraphCanvas::PressNodeMark(const ui::PointerEvent& event, Guid node) noexcept {
    RecordPress(event);
    leftGesture_ = LeftGesture::NodeMarkPress;
    pressNode_ = node;
    pressIsComment_ = false;
    return {.handled = true, .capture = true};
}

void GraphCanvas::EndNodeMarkPress(const ui::PointerEvent& event) noexcept {
    const Guid node = pressNode_;
    const Optional<Vec2> local = Local(event.position);
    const Optional<Guid> over = local ? NodeMarkAt(*local) : Optional<Guid>();
    ResetLeftGesture();
    if (over && *over == node) {
        // 처리기가 자기를 떼도 되게 잡고 부른다.
        const SharedPtr<GraphNodeMarkSource> source = nodeMarkSource_;
        source->Press(node);
    }
}

void GraphCanvas::DropNodeMarkPress() noexcept {
    if (leftGesture_ == LeftGesture::NodeMarkPress) {
        ResetLeftGesture();
        // capture는 버튼을 뗄 때 놓는다.
        leftGesture_ = LeftGesture::Ended;
    }
}

GraphNodeMark GraphCanvas::NodeMarkOf(Guid node, NodeEntry& entry) noexcept {
    if (entry.markRevision != nodeMarkRevision_) {
        entry.markRevision = nodeMarkRevision_;
        entry.mark = nodeMarkSource_->Mark(node);
    }

    return entry.mark;
}

Result<void> GraphCanvas::PlaceNodeMarks(const ui::Geometry& geometry) noexcept {
    if (nodeMarkLayer_.Get() == nullptr) {
        return Result<void>::Success();
    }

    Array<GraphPlacedNodeMark>& placements = nodeMarkLayer_->Placements();
    placements.Clear();
    if (nodeMarkSource_) {
        // 표시는 노드의 왼쪽과 위로만 나간다. 그래서 오른쪽과 아래 변 바로 밖의 노드도 본다.
        constexpr float Reach = GraphNodeMarkSize * 0.5f;
        Box2<float> area(view_.PanelToGraph({0.0f, 0.0f}), view_.PanelToGraph(geometry.size));
        area.max = area.max + Vec2{Reach, Reach};
        if (auto found = nodeLayer_->CollectNodes(area, nodeMarkNodes_); !found) {
            return found;
        }

        for (const Guid& id : nodeMarkNodes_) {
            NodeEntry* const entry = nodes_.Find(id);
            if (entry == nullptr) {
                continue;
            }

            const GraphNodeMark mark = NodeMarkOf(id, *entry);
            if (mark.icon.IsNull()) {
                continue;
            }

            // 다른 노드가 모서리를 가렸으면 어느 노드의 것인지 알 수 없다.
            const Vec2 corner = entry->element->GraphPosition();
            const GraphNodeElement* const top = nodeLayer_->TopNodeAt(corner, false);
            if (top != nullptr && top != entry->element.Get()) {
                continue;
            }

            if (auto added = placements.TryPushBack({.node = id, .mark = mark, .corner = corner});
                !added) {
                return added;
            }
        }
    }

    nodeMarkLayer_->Commit(view_);
    if (hoveredNodeMark_ && !nodeMarkLayer_->MarkBounds(*hoveredNodeMark_)) {
        SetHoverNodeMark({});
    }

    return nodeMarkLayer_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::editor
