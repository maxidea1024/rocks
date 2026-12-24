#include "GraphViewLog.h"
#include "GraphWireLayer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 도는 그래프의 값을 보이는 부분이다(Docs/Design/AudioSystem 3.60b.5절): 핀 툴팁과 연결선의 세기.
namespace rocks::editor {

void GraphCanvas::SetPinToolTipSource(PinToolTipSource&& source) noexcept {
    pinToolTipSource_ = Move(source);
    UpdatePinToolTip();
}

Text GraphCanvas::HoveredPinToolTip() const noexcept {
    if (!hoveredPin_) {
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

void GraphCanvas::UpdatePinToolTip() noexcept {
    pinToolTipLabel_ = {};
    Text text = shaper_ ? HoveredPinToolTip() : Text();

    Result<void> set = Result<void>::Success();
    if (!text.IsEmpty()) {
        // factory가 바뀌면 떠 있는 툴팁이 닫히고 지연부터 다시 센다.
        set = SetToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept { return MakePinToolTip(); }), text);
    } else if (HasToolTip()) {
        set = SetToolTipFactory({});
    }

    if (!set) {
        Log::Warning(LogGraphView, "A graph pin tooltip could not be set ({Error})",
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

void GraphCanvas::RefreshPinToolTip() noexcept {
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
    const usize count = WireCount();
    for (usize at = 0; at < count; ++at) {
        const GraphWireEntry& wire = static_cast<const GraphWireLayer&>(*wireLayer_).WireAt(at);
        if (!wire.placed || !wire.visible) {
            continue;
        }

        if (auto added = edges.TryPushBack(wire.edge); !added) {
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
