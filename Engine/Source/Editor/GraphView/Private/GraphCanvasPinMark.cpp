#include "GraphOverlayLayer.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>

// 캔버스의 핀 표시다(Docs/Design/NodeGraph 11.4.15절 GD-V129 — UE SGraphPanel::MarkedPin). 멀리
// 떨어진 두 핀을 끌지 않고 Shift+클릭 두 번으로 잇는다.

namespace rocks::editor {

void GraphCanvas::StartPinCopy(Vec2 local) noexcept {
    const GraphPinRef pin = pressPin_;
    Array<nodegraph::GraphEdge> edges(allocator_);
    Array<GraphPinRef> others(allocator_);
    Result<void> collected = CollectPinEdges(pin, edges);
    if (collected) {
        collected = CollectOppositePins(edges.View(), pin.direction, others);
    }

    if (!collected) {
        Log::Warning(LogGraphView, "A graph canvas could not start a pin connection ({Error})",
                     ErrorCodeName(collected.Error()));
    }

    // 연결이 없는 핀의 Shift 끌기는 아무것도 하지 않는다(UE).
    if (!collected || others.IsEmpty()) {
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    (void)BeginConnect(others.View(), pin, local);
    if (leftGesture_ != LeftGesture::Connect) {
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
    }
}

void GraphCanvas::ClickMarkPin(const GraphPinRef& pin, Vec2 local) noexcept {
    // 누른 동안 읽기 전용이 되었거나 핀이 사라졌을 수 있다.
    if (!WiresEditable() || FindPinSlot(pin).node == nullptr) {
        return;
    }

    if (!markedPin_) {
        SetMarkedPin(pin);
        return;
    }

    GraphPinRef start;
    GraphPinRef target;
    if (!ResolveMarkPins(pin, start, target)) {
        SetMarkedPin({});
        return;
    }

    const SharedPtr<GraphViewModel> model = model_;
    nodegraph::GraphCommandList list(allocator_);
    bool allowed = false;
    {
        auto read = model->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to connect pins ({Error})",
                         ErrorCodeName(read.Error()));
            return;
        }

        auto check = CheckConnectPins(read.Value().View(), start, target);
        if (!check) {
            Log::Warning(LogGraphView, "A graph canvas could not check a pin connection ({Error})",
                         ErrorCodeName(check.Error()));
            return;
        }

        allowed = check.Value().Allowed();
        if (allowed) {
            if (auto added = list.Connect(graph_, check.Value().edge); !added) {
                Log::Warning(LogGraphView,
                             "A graph canvas could not build a pin connection ({Error})",
                             ErrorCodeName(added.Error()));
                return;
            }
        }
    }

    if (!allowed) {
        // 표시는 그대로 두고 이유를 보인다.
        ShowMarkFeedback(pin, true);
        AnchorMarkFeedback(local);
        return;
    }

    const GraphEditResult connected =
        model->Execute(list, Text(Loc("GraphView.CreatePinLink", "Create Pin Link")));
    if (!connected.IsSuccess()) {
        Log::Warning(LogGraphView, "A graph canvas could not connect pins ({Error}, issue {Issue})",
                     ErrorCodeName(connected.error), static_cast<uint32>(connected.issue));
        return;
    }

    SetMarkedPin({});
}

void GraphCanvas::SetMarkedPin(const Optional<GraphPinRef>& pin) noexcept {
    if (pin == markedPin_) {
        return;
    }

    markedPin_ = pin;
    connectCheckWarned_ = false;
    connectFeedbackWarned_ = false;
    ShowMarkFeedback(markTarget_, true);
    UpdatePinCues(false);
    UpdateEmphasis();
    InvalidatePaint();
}

void GraphCanvas::ShowMarkFeedback(const Optional<GraphPinRef>& over, bool force) noexcept {
    // 끄는 동안의 상자는 연결 drag가 쓴다.
    if (leftGesture_ == LeftGesture::Connect) {
        return;
    }

    GraphPinRef start;
    GraphPinRef target;
    const bool shown = over && ResolveMarkPins(*over, start, target);
    const Optional<GraphPinRef> next = shown ? over : Optional<GraphPinRef>();
    if (next == markTarget_ && !(force && shown)) {
        return;
    }

    markTarget_ = next;
    if (shown) {
        const GraphPinRef starts[] = {start};
        BuildFeedback(Span<const GraphPinRef>(starts), target);
    } else {
        connectChecks_.Clear();
        connectMessages_.Clear();
        connectTexts_.Clear();
        RebuildConnectFeedback();
    }

    // 상자가 있는 동안 핀 툴팁은 뜨지 않는다.
    UpdatePinToolTip();
}

void GraphCanvas::AnchorMarkFeedback(Vec2 local) noexcept {
    GraphPinRef start;
    GraphPinRef target;
    if (overlayLayer_.Get() == nullptr || !markTarget_ ||
        !ResolveMarkPins(*markTarget_, start, target)) {
        return;
    }

    overlayLayer_->SetFeedbackAnchor(local, start.direction == nodegraph::PinDirection::Input);
}

void GraphCanvas::ValidateMark() noexcept {
    if (markedPin_ && (!WiresEditable() || FindPinSlot(*markedPin_).node == nullptr)) {
        SetMarkedPin({});
    }

    // 다시 만든 노드 Element에 바탕을 걸고, 바뀐 연결로 강조와 판정을 다시 정한다.
    UpdatePinCues(true);
    if (markedPin_) {
        UpdateEmphasis();
    }

    markStale_ = static_cast<bool>(markTarget_);
}

void GraphCanvas::UpdatePinCues(bool force) noexcept {
    const Optional<GraphPinRef>& hovered =
        leftGesture_ == LeftGesture::Connect ? connectTarget_ : hoveredPin_;
    if (!force && hovered == cueHovered_ && markedPin_ == cueMarked_) {
        return;
    }

    const auto apply = [this](const Optional<GraphPinRef>& pin) noexcept {
        NodeEntry* entry = pin ? nodes_.Find(pin->node) : nullptr;
        if (entry == nullptr || entry->element.Get() == nullptr) {
            return;
        }

        const auto own = [&](const Optional<GraphPinRef>& cue) noexcept {
            return cue && cue->node == pin->node ? cue : Optional<GraphPinRef>();
        };
        entry->element->SetPinCues(own(cueHovered_), own(cueMarked_));
    };

    const Optional<GraphPinRef> lastHovered = cueHovered_;
    const Optional<GraphPinRef> lastMarked = cueMarked_;
    cueHovered_ = hovered;
    cueMarked_ = markedPin_;
    // 앞에 걸었던 노드는 지금 값으로 다시 맞추면 바탕이 지워진다.
    apply(lastHovered);
    apply(lastMarked);
    apply(cueHovered_);
    apply(cueMarked_);
}

} // namespace rocks::editor
