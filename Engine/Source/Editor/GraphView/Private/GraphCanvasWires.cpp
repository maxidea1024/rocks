#include "GraphNodeLayer.h"
#include "GraphViewLog.h"
#include "GraphWireLayer.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphVisualRegistry.h>
#include <GraphView/GraphWireLook.h>

// 연결선의 끝점, 색과 두께를 정한다. 바뀐 노드에 닿은 선만 다시 정한다(Docs/Design/NodeGraph
// 11.4.16절 GD-V137).

namespace rocks::editor {

namespace {

GraphPinRef SourcePin(const nodegraph::GraphEdge& edge) noexcept {
    return {edge.fromNode, edge.fromPin, nodegraph::PinDirection::Output};
}

GraphPinRef TargetPin(const nodegraph::GraphEdge& edge) noexcept {
    return {edge.toNode, edge.toPin, nodegraph::PinDirection::Input};
}

} // namespace

void GraphCanvas::MarkLooksStale(Guid node) noexcept {
    NodeEntry* entry = nodes_.Find(node);
    if (staleLooksAll_ || entry == nullptr || entry->looksStale) {
        return;
    }

    if (!staleLookNodes_.TryPushBack(node)) {
        staleLooksAll_ = true;
        return;
    }

    entry->looksStale = true;
}

void GraphCanvas::MarkWiresStale(Guid node) noexcept {
    NodeEntry* entry = nodes_.Find(node);
    if (staleWiresAll_ || entry == nullptr || entry->wiresStale) {
        return;
    }

    if (!staleWireNodes_.TryPushBack(node)) {
        staleWiresAll_ = true;
        return;
    }

    entry->wiresStale = true;
}

void GraphCanvas::UpdateRerouteLook(Guid node) noexcept {
    NodeEntry* entry = nodes_.Find(node);
    if (entry == nullptr || RerouteDot(node) == nullptr) {
        return;
    }

    // 재경유 점은 거슬러 처음 나온 핀의 색이다(GD-V122).
    const PinSlot source = ResolveRerouteSource(node);
    const GraphNodePinContent* pin =
        source.node != nullptr ? &source.node->Content().outputs[source.index] : nullptr;
    entry->element->SetRerouteColor(pin != nullptr ? pin->color
                                                   : Visuals().DefaultPinColor(nodesDomain_),
                                    pin != nullptr && pin->inactive);
}

void GraphCanvas::UpdateWireLook(const nodegraph::GraphEdge& edge) noexcept {
    GraphWireEntry* wire = wireLayer_->FindWire(edge);
    if (wire == nullptr) {
        return;
    }

    ++wireLookCount_;
    const GraphVisualRegistry& visuals = Visuals();
    const PinSlot from = FindPinSlot(SourcePin(edge));
    const PinSlot to = FindPinSlot(TargetPin(edge));
    wire->isDisabled = false;
    if (from.node == nullptr || to.node == nullptr) {
        // 끝 핀이 없는 선은 그리지 않는다(배치가 경고를 남긴다).
        wireLayer_->SetLook(*wire, ComputeWireLook(visuals.DefaultPinColor(nodesDomain_),
                                                   nodegraph::PinKind::Data, false, false));
        return;
    }

    const GraphNodeContent& source = from.node->Content();
    const GraphNodeContent& target = to.node->Content();
    const GraphNodePinContent& output = source.outputs[from.index];
    const GraphNodePinContent& input = target.inputs[to.index];
    // 자리 노드·핀 목록 실패 노드의 핀은 타입을 모른다 — 출력 쪽이면 도메인 기본 핀 색이고, 입력
    // 쪽이면 입력 타입을 모르는 것으로 넘긴다.
    const nodegraph::PinTypeId inputType =
        target.issue != GraphNodeIssue::None ? nodegraph::UnresolvedPinType : input.type;
    // 재경유에서 나온 선의 색과 두께는 거슬러 처음 나온 핀이 정한다(GD-V122).
    const PinSlot origin = source.reroute ? ResolveRerouteSource(edge.fromNode) : from;
    const GraphNodePinContent* originPin =
        origin.node != nullptr ? &origin.node->Content().outputs[origin.index] : nullptr;
    const bool known = originPin != nullptr && origin.node->Content().issue == GraphNodeIssue::None;
    const nodegraph::PinKind kind = originPin != nullptr ? originPin->kind : output.kind;
    const LinearColor base = known
                                 ? visuals.WireColor(nodesDomain_, kind, originPin->type, inputType)
                                 : visuals.DefaultPinColor(nodesDomain_);
    const bool inactive = originPin != nullptr ? originPin->inactive : output.inactive;
    // 비활성 노드에 닿은 선은 흐리지만 그 노드의 통과 핀에 닿은 선은 그대로다(UE
    // BlueprintConnectionDrawingPolicy).
    const bool disabledEnd = (source.disabledBanner && !output.passThrough) ||
                             (target.disabledBanner && !input.passThrough);
    wire->isDisabled = disabledEnd;
    // 관련 없거나 쓰이지 않는 노드에 닿은 선이다(UE MaterialGraphConnectionDrawingPolicy).
    const bool unused = IsFaded(edge.fromNode) || IsFaded(edge.toNode) || IsUnused(edge.fromNode) ||
                        IsUnused(edge.toNode);
    wireLayer_->SetLook(*wire, ComputeWireLook(base, kind, output.orphan || input.orphan,
                                               disabledEnd, inactive || input.inactive || unused));
}

void GraphCanvas::UpdateWireLooks() noexcept {
    if (wireLayer_.Get() == nullptr) {
        return;
    }

    // 재경유 뒤로 이어진 선도 색이 바뀐다. 사슬을 따라 노드를 더한다.
    // 표시한 뒤 지워진 노드는 건너뛴다.
    for (usize at = 0; !staleLooksAll_ && at < staleLookNodes_.Size(); ++at) {
        const NodeEntry* entry = nodes_.Find(staleLookNodes_[at]);
        if (entry == nullptr) {
            continue;
        }

        for (const nodegraph::GraphEdge& edge : entry->edgesOut) {
            if (RerouteDot(edge.toNode) != nullptr) {
                MarkLooksStale(edge.toNode);
            }
        }
    }

    if (staleLooksAll_) {
        nodes_.ForEach([this](const Guid& id, NodeEntry& entry) noexcept {
            entry.looksStale = false;
            UpdateRerouteLook(id);
            for (const nodegraph::GraphEdge& edge : entry.edgesOut) {
                UpdateWireLook(edge);
            }
        });
    } else {
        for (const Guid& id : staleLookNodes_) {
            const NodeEntry* entry = nodes_.Find(id);
            if (entry == nullptr) {
                continue;
            }

            UpdateRerouteLook(id);
            for (const nodegraph::GraphEdge& edge : entry->edgesOut) {
                UpdateWireLook(edge);
            }

            for (const nodegraph::GraphEdge& edge : entry->edgesIn) {
                // 시작 노드도 목록에 있으면 그 노드에서 정한다.
                const NodeEntry* from = nodes_.Find(edge.fromNode);
                if (from == nullptr || !from->looksStale) {
                    UpdateWireLook(edge);
                }
            }
        }

        for (const Guid& id : staleLookNodes_) {
            if (NodeEntry* entry = nodes_.Find(id)) {
                entry->looksStale = false;
            }
        }
    }

    staleLookNodes_.Clear();
    staleLooksAll_ = false;
}

void GraphCanvas::UpdateWirePlace(const nodegraph::GraphEdge& edge) noexcept {
    GraphWireEntry* wire = wireLayer_->FindWire(edge);
    if (wire == nullptr) {
        return;
    }

    ++wirePlaceCount_;
    if (IsArrowEdge(edge)) {
        // 화살표가 대신 보인다(11.4.23절 GD-V170). 표에는 남아 핀이 이어진 것으로 보인다.
        wireLayer_->UnplaceWire(*wire);
        return;
    }

    const Optional<Vec2> start = PinGraphEndpoint(SourcePin(edge));
    const Optional<Vec2> end = PinGraphEndpoint(TargetPin(edge));
    if (start && end) {
        wireLayer_->PlaceWire(*wire, *start, *end,
                              RerouteReversed(edge.fromNode) ? nodegraph::PinDirection::Input
                                                             : nodegraph::PinDirection::Output,
                              RerouteReversed(edge.toNode) ? nodegraph::PinDirection::Output
                                                           : nodegraph::PinDirection::Input);
        return;
    }

    wireLayer_->UnplaceWire(*wire);
    // 편집기가 숨긴 핀의 선은 일부러 그리지 않는다.
    if (!wire->loggedMissing && !PinHidden(SourcePin(edge)) && !PinHidden(TargetPin(edge))) {
        wire->loggedMissing = true;
        Log::Warning(LogGraphView,
                     "A graph wire from node {From} to node {To} has no pin endpoint; it is not "
                     "drawn",
                     edge.fromNode, edge.toNode);
    }
}

void GraphCanvas::UpdateWirePlaces() noexcept {
    // 흐르는 방향은 자기와 이웃 노드의 자리로만 정해진다. 바뀌면 그 재경유에 닿은 선도 다시 놓는다.
    const auto reroute = [this](const Guid& node) noexcept {
        if (PlaceReroute(node)) {
            MarkWiresStale(node);
        }
    };
    const usize changed = staleWireNodes_.Size();
    for (usize at = 0; !staleWiresAll_ && at < changed; ++at) {
        const Guid id = staleWireNodes_[at];
        const NodeEntry* entry = nodes_.Find(id);
        if (entry == nullptr) {
            continue;
        }

        reroute(id);
        for (const nodegraph::GraphEdge& edge : entry->edgesIn) {
            reroute(edge.fromNode);
        }

        for (const nodegraph::GraphEdge& edge : entry->edgesOut) {
            reroute(edge.toNode);
        }
    }

    if (staleWiresAll_) {
        nodes_.ForEach([this](const Guid& id, NodeEntry& entry) noexcept {
            entry.wiresStale = false;
            (void)PlaceReroute(id);
        });
        nodes_.ForEach([this](const Guid& id, NodeEntry& entry) noexcept {
            (void)id;
            for (const nodegraph::GraphEdge& edge : entry.edgesOut) {
                UpdateWirePlace(edge);
            }
        });
    } else {
        for (const Guid& id : staleWireNodes_) {
            const NodeEntry* entry = nodes_.Find(id);
            if (entry == nullptr) {
                continue;
            }

            for (const nodegraph::GraphEdge& edge : entry->edgesOut) {
                UpdateWirePlace(edge);
            }

            for (const nodegraph::GraphEdge& edge : entry->edgesIn) {
                // 시작 노드도 목록에 있으면 그 노드에서 놓는다.
                const NodeEntry* from = nodes_.Find(edge.fromNode);
                if (from == nullptr || !from->wiresStale) {
                    UpdateWirePlace(edge);
                }
            }
        }

        for (const Guid& id : staleWireNodes_) {
            if (NodeEntry* entry = nodes_.Find(id)) {
                entry->wiresStale = false;
            }
        }
    }

    staleWireNodes_.Clear();
    staleWiresAll_ = false;
}

Result<void> GraphCanvas::PlaceWires(Vec2 size) noexcept {
    // 모양과 배율은 층이 그리기에 쓰고 hover 적중도 같은 값을 읽는다(GD-V36).
    wireLayer_->SetWireForm(GraphWireForm{wireShape_, view_.Zoom()});
    nodeLayer_->DrainChanged([this](const Guid& node) noexcept { MarkWiresStale(node); });
    UpdateWirePlaces();
    return wireLayer_->ShowWires(view_, size);
}

uint64 GraphCanvas::WirePlaceCount() const noexcept {
    return wirePlaceCount_;
}

uint64 GraphCanvas::WireLookCount() const noexcept {
    return wireLookCount_;
}

} // namespace rocks::editor
