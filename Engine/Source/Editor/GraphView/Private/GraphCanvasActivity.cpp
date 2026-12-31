#include "GraphViewLog.h"
#include "GraphWireLayer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 도는 그래프의 값을 보이는 부분이다(Docs/Design/AudioSystem 3.60b.5절): 핀·연결선 툴팁과 연결선의
// 세기.
namespace rocks::editor {

namespace {

// 연결선 툴팁의 두 끝 사이 간격이다(패널 px).
constexpr float GraphWireToolTipGap = 6.0f;

constexpr TextLiteral GraphWireFromText = Loc("GraphView.WireToolTip.From", "<< {Node}");
constexpr TextLiteral GraphWireToText = Loc("GraphView.WireToolTip.To", "{Node} >>");
constexpr TextLiteral GraphWireToolTipText =
    Loc("GraphView.WireToolTip", "From {From} to {To}",
        {.note = "Read by screen readers for a wire: its two ends, each a node and a pin."});
constexpr TextLiteral GraphWireEndText =
    Loc("GraphView.WireToolTip.End", "{Node} {Pin}",
        {.note = "One end of a wire: the node's title, then the pin's name."});

// 연결선 한쪽 끝의 이름이다. 핀 이름이나 제목이 없으면 있는 쪽만 쓴다(이름 없는 핀이 흔하다).
Text MakeWireEndText(const Text& node, const Text& pin) noexcept {
    if (node.IsEmpty() || pin.IsEmpty()) {
        return ui::BlankIfEmpty(node.IsEmpty() ? pin : node);
    }

    return Text::Format(Text(GraphWireEndText), {{"Node", node}, {"Pin", pin}});
}

} // namespace

void GraphCanvas::SetPinToolTipSource(PinToolTipSource&& source) noexcept {
    pinToolTipSource_ = Move(source);
    UpdateToolTip();
}

Text GraphCanvas::HoveredPinToolTip() const noexcept {
    // 표시한 핀과의 판정을 보이는 동안은 그 상자만 보인다(11.4.15절 GD-V129).
    // 테두리의 툴팁은 노드의 것이다(11.4.23절 GD-V168).
    if (!hoveredPin_ || markTarget_ || BorderNode(hoveredPin_->node) != nullptr) {
        return Text();
    }

    if (pinToolTipSource_.IsBound()) {
        Text text = pinToolTipSource_.Execute(*hoveredPin_);
        if (!text.IsEmpty()) {
            return text;
        }
    }

    const PinSlot slot = FindPinSlot(*hoveredPin_);
    if (slot.node == nullptr) {
        return Text();
    }

    const GraphNodeContent& content = slot.node->Content();
    const bool input = hoveredPin_->direction == nodegraph::PinDirection::Input;
    return (input ? content.inputs : content.outputs)[slot.index].toolTip.Clone();
}

void GraphCanvas::UpdateToolTip() noexcept {
    const bool offersNode = OffersNodeToolTip();
    if (offersNode && toolTipNode_ == hoveredNode_) {
        // 본문과 테두리 사이를 오가는 동안 떠 있는 툴팁을 그대로 둔다.
        return;
    }

    toolTipNode_.Reset();
    pinToolTipLabel_ = {};
    const bool wire = !hoveredPin_ && hoveredWire_;
    Text text = !shaper_           ? Text()
                : hoveredNodeMark_ ? HoveredNodeMarkToolTip()
                : wire             ? HoveredWireToolTip()
                                   : HoveredPinToolTip();

    Result<void> set = Result<void>::Success();
    if (!text.IsEmpty()) {
        // factory가 바뀌면 떠 있는 툴팁이 닫히고 지연부터 다시 센다.
        set = SetToolTipFactory(ToolTipFactory::CreateLambda([this]() noexcept {
                                    return hoveredNodeMark_ ? MakeNodeMarkToolTip()
                                           : hoveredPin_    ? MakePinToolTip()
                                                            : MakeWireToolTip();
                                }),
                                text);
    } else if (offersNode) {
        const GraphNodeElement* node = FindNodeElement(*hoveredNode_);
        set = SetToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakeNodeToolTip(); }),
            node != nullptr ? node->Content().title.Clone() : Text());
        if (set) {
            toolTipNode_ = hoveredNode_;
        }
    } else if (HasToolTip()) {
        set = SetToolTipFactory({});
    }

    if (!set) {
        Log::Warning(LogGraphView, "A graph tooltip could not be set ({Error})",
                     ErrorCodeName(set.Error()));
    }
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakePinToolTip() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (!hoveredPin_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    Text text = HoveredPinToolTip();
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(text), ui::ToolTipTextSize(*this));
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

    pinToolTipLabel_ = WeakPtr<ui::TextLabel>(label.Value());
    pinToolTipText_ = Move(text);
    return Made::Success(SharedPtr<ui::Element>(Move(tip.Value())));
}

bool GraphCanvas::HoveredWireEnds(PinSlot& from, PinSlot& to) const noexcept {
    if (!hoveredWire_) {
        return false;
    }

    from = FindPinSlot(GraphPinRef{hoveredWire_->fromNode, hoveredWire_->fromPin,
                                   nodegraph::PinDirection::Output});
    to = FindPinSlot(
        GraphPinRef{hoveredWire_->toNode, hoveredWire_->toPin, nodegraph::PinDirection::Input});
    return from.node != nullptr && to.node != nullptr;
}

Text GraphCanvas::HoveredWireToolTip() const noexcept {
    PinSlot from;
    PinSlot to;
    if (!HoveredWireEnds(from, to)) {
        return Text();
    }

    const GraphNodeContent& source = from.node->Content();
    const GraphNodeContent& target = to.node->Content();
    return Text::Format(Text(GraphWireToolTipText),
                        {{"From", MakeWireEndText(source.title, source.outputs[from.index].name)},
                         {"To", MakeWireEndText(target.title, target.inputs[to.index].name)}});
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakeWireToolTip() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    PinSlot from;
    PinSlot to;
    if (!HoveredWireEnds(from, to)) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Made::Failure(column.Error());
    }

    // 나가는 쪽은 왼쪽 위, 들어가는 쪽은 오른쪽 아래다(UE 머티리얼 편집기).
    const float size = ui::ToolTipTextSize(*this);
    const auto add = [&](const Text& text, ui::StackAlignment side,
                         float before) noexcept -> Result<void> {
        if (text.IsEmpty()) {
            return Result<void>::Success();
        }

        auto label = ui::MakePlainLabel(allocator_, shaper_, text, size);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        ui::StackSlot slot;
        slot.alignment = side;
        slot.before = before;
        return column.Value()->TryAddSlot(label.Value(), slot);
    };

    const GraphNodeContent& source = from.node->Content();
    const GraphNodeContent& target = to.node->Content();
    Result<void> added =
        add(Text::Format(Text(GraphWireFromText), {{"Node", ui::BlankIfEmpty(source.title)}}),
            ui::StackAlignment::Start, 0.0f);
    if (added) {
        added = add(source.outputs[from.index].name, ui::StackAlignment::Start, 0.0f);
    }

    if (added) {
        added = add(Text::Format(Text(GraphWireToText), {{"Node", ui::BlankIfEmpty(target.title)}}),
                    ui::StackAlignment::End, GraphWireToolTipGap);
    }

    if (added) {
        added = add(target.inputs[to.index].name, ui::StackAlignment::End, 0.0f);
    }

    if (!added) {
        return Made::Failure(added.Error());
    }

    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
    if (!tip) {
        return Made::Failure(tip.Error());
    }

    if (auto constructed = tip.Value()->Construct({.content = column.Value()}); !constructed) {
        return Made::Failure(constructed.Error());
    }

    return Made::Success(SharedPtr<ui::Element>(Move(tip.Value())));
}

void GraphCanvas::RefreshPinToolTip() noexcept {
    if (hoveredPin_ && !HasToolTip()) {
        // 핀에 들어갈 때 비었던 글이 생겼을 수 있다. 여전히 비었으면 그대로다.
        UpdateToolTip();
        if (HasToolTip()) {
            // 툴팁은 포인터 이동 때 찾는다. 다시 그리면 멈춘 포인터에도 이동이 한 번 간다.
            InvalidatePaint();
        }

        return;
    }

    const SharedPtr<ui::TextLabel> label = pinToolTipLabel_.Lock();
    if (!label || !hoveredPin_) {
        return;
    }

    Text text = HoveredPinToolTip();
    if (text.IsIdentical(pinToolTipText_)) {
        // 프레임마다 물으므로 같은 글은 다시 모양을 짓지 않는다.
        return;
    }

    if (auto bound =
            ui::BindPlainLabel(*label, shaper_, ui::BlankIfEmpty(text), ui::ToolTipTextSize(*this));
        !bound) {
        Log::Warning(LogGraphView, "A graph pin tooltip could not be updated ({Error})",
                     ErrorCodeName(bound.Error()));
        // 프레임마다 같은 경고를 되풀이하지 않는다. 다음 툴팁은 새로 만든다.
        pinToolTipLabel_ = {};
        return;
    }

    pinToolTipText_ = Move(text);
}

void GraphCanvas::SetWireActivitySource(GraphWireActivitySource&& source) noexcept {
    if (wireLayer_) {
        wireLayer_->SetActivitySource(Move(source));
    }
}

void GraphCanvas::RefreshWireActivity() noexcept {
    if (wireLayer_) {
        wireLayer_->InvalidatePaint();
    }
}

Result<void> GraphCanvas::CollectVisibleWires(Array<nodegraph::GraphEdge>& edges) const noexcept {
    if (!wireLayer_) {
        return Result<void>::Success();
    }

    const GraphWireLayer& wires = *wireLayer_;
    for (usize index = 0; index < wires.VisibleWireCount(); ++index) {
        if (auto added = edges.TryPushBack(wires.VisibleWireAt(index).edge); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

float GraphCanvas::PaintedWireSignal(const nodegraph::GraphEdge& edge) const noexcept {
    const GraphWireEntry* wire =
        wireLayer_ ? static_cast<const GraphWireLayer&>(*wireLayer_).FindWire(edge) : nullptr;
    return wire != nullptr ? wire->paintedSignal : 0.0f;
}

} // namespace rocks::editor
