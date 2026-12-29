#include "GraphMutatorCore.h"

#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 연결 미리 판정이다(Docs/Design/NodeGraph 11.4절 NG5d GD-V25 — mutator Connect와 같은 규칙,
// GraphMutatorCommands.cpp ConnectResolved).
namespace rocks::nodegraph {

namespace {

// 끝 핀을 찾는다. 핀 목록을 모르는 노드·없는 핀·다른 방향이면 found가 nullptr이다.
Result<void> ResolveConnectEnd(const GraphReadView& view, const Graph& graph, const ConnectEnd& end,
                               const GraphNode* pending, PinList& pins,
                               const PinDescriptor*& found) noexcept {
    found = nullptr;
    const GraphNode* node = view.FindNode(graph, end.pin.node);
    if (node == nullptr && pending != nullptr && pending->id == end.pin.node) {
        node = pending;
    }

    if (node == nullptr) {
        return Result<void>::Success();
    }

    if (auto collected = view.CollectPins(graph, *node, pins); !collected) {
        // 핀 목록을 모르는 노드(자리 노드·migration 전)는 mutator도 이을 수 없다.
        if (collected.Error() == ErrorCode::NotFound) {
            return Result<void>::Success();
        }

        return collected;
    }

    const PinDescriptor* pin = pins.Find(end.pin.pin);
    if (pin != nullptr && pin->direction == end.direction) {
        found = pin;
    }

    return Result<void>::Success();
}

// to가 재경유 노드이고 from 쪽 재경유 입력 사슬을 거슬러 올라가 to에 닿는지다(mutator
// RerouteCycle과 같은 규칙 — 사슬 길이는 노드 수 이하).
bool ConnectMakesRerouteCycle(const GraphReadView& view, const Graph& graph,
                              const GraphEdge& edge) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    const GraphNode* to = view.FindNode(graph, edge.toNode);
    if (to == nullptr || !registry.IsReroute(to->type)) {
        return false;
    }

    Guid current = edge.fromNode;
    for (usize steps = 0; steps <= graph.nodes.Size(); ++steps) {
        if (current == edge.toNode) {
            return true;
        }

        const GraphNode* node = view.FindNode(graph, current);
        if (node == nullptr || !registry.IsReroute(node->type)) {
            return false;
        }

        const Span<const GraphEdge> incoming = view.EdgesInto(graph, current);
        if (incoming.IsEmpty()) {
            return false;
        }

        current = incoming[0].fromNode;
    }

    return true;
}

// 변환 노드 종류를 쓸 수 있는지다(mutator InsertConversion과 같은 규칙 — 등록·새 속성·
// SinglePerDocument·첫 입력 핀과 첫 출력 핀·놓을 수 있는 그래프). 할당 실패만 오류다.
Result<ConnectBlock> CheckConversionType(const GraphReadView& view, const Graph& graph,
                                         Name conversionType, Allocator& scratch) noexcept {
    const NodeTypeRegistry& registry = view.Registry();
    const RegisteredNodeType* type =
        !conversionType.IsValid() || conversionType.IsNone()
            ? nullptr
            : registry.FindNodeType(view.Document().domain, conversionType);
    if (type == nullptr) {
        return Result<ConnectBlock>::Success(ConnectBlock::ConversionInvalid);
    }

    if (HasCapability(type->descriptor.capabilities, NodeCapabilities::SinglePerDocument)) {
        for (const Graph& other : view.Document().graphs) {
            for (const GraphNode& node : other.nodes) {
                if (node.type == conversionType) {
                    return Result<ConnectBlock>::Success(ConnectBlock::SinglePerDocument);
                }
            }
        }
    }

    GraphNode probe(scratch);
    probe.type = conversionType;
    probe.typeSchemaVersion = type->descriptor.schemaVersion;
    const GraphSchema* schema = registry.FindSchema(view.Document().domain);
    const Graph* context = FindContextGraph(view.Document(), graph);
    if (schema != nullptr && context != nullptr &&
        !schema->CanPlaceNode(*context, type->descriptor)) {
        return Result<ConnectBlock>::Success(ConnectBlock::ConversionInvalid);
    }

    const Guid properties = type->descriptor.propertiesStruct;
    if (properties.high != 0 || properties.low != 0) {
        if (schema == nullptr) {
            return Result<ConnectBlock>::Success(ConnectBlock::ConversionInvalid);
        }

        // 문서에 넣지 않는 시험 노드라 식별자를 주지 않는다.
        if (auto written = schema->WriteNewNodeProperties(view, type->descriptor, nullptr, scratch,
                                                          probe.properties.bytes);
            !written) {
            if (written.Error() == ErrorCode::OutOfMemory) {
                return Result<ConnectBlock>::Failure(written.Error());
            }

            return Result<ConnectBlock>::Success(ConnectBlock::ConversionInvalid);
        }
    }

    PinList pins(scratch);
    if (auto collected = view.CollectPins(graph, probe, pins); !collected) {
        if (collected.Error() == ErrorCode::OutOfMemory) {
            return Result<ConnectBlock>::Failure(collected.Error());
        }

        return Result<ConnectBlock>::Success(ConnectBlock::ConversionInvalid);
    }

    bool hasInput = false;
    bool hasOutput = false;
    for (const PinDescriptor& pin : pins.View()) {
        hasInput = hasInput || pin.direction == PinDirection::Input;
        hasOutput = hasOutput || pin.direction == PinDirection::Output;
    }

    return Result<ConnectBlock>::Success(hasInput && hasOutput ? ConnectBlock::None
                                                               : ConnectBlock::ConversionInvalid);
}

} // namespace

bool DefaultPinsCompatible(const PinDescriptor& from, const PinDescriptor& to) noexcept {
    if (from.kind != to.kind) {
        return false;
    }

    return from.type == to.type || from.type == UnresolvedPinType || to.type == UnresolvedPinType;
}

Result<ConnectCheck> CheckConnection(const GraphReadView& view, Guid graphId,
                                     const ConnectEnd& first, const ConnectEnd& second,
                                     Allocator& scratch, const GraphNode* pendingNode) noexcept {
    ConnectCheck check;
    const bool firstIsOutput = first.direction == PinDirection::Output;
    const ConnectEnd& output =
        firstIsOutput || first.direction == second.direction ? first : second;
    const ConnectEnd& input = &output == &first ? second : first;
    check.edge.fromNode = output.pin.node;
    check.edge.fromPin = output.pin.pin;
    check.edge.toNode = input.pin.node;
    check.edge.toPin = input.pin.pin;
    check.sameNode = check.edge.fromNode == check.edge.toNode;
    if (first.direction == second.direction) {
        check.block = ConnectBlock::SameDirection;
        return Result<ConnectCheck>::Success(check);
    }

    const Graph* graph = view.FindGraph(graphId);
    if (graph == nullptr) {
        check.block = ConnectBlock::MissingEnd;
        return Result<ConnectCheck>::Success(check);
    }

    PinList fromPins(scratch);
    PinList toPins(scratch);
    const PinDescriptor* fromPin = nullptr;
    const PinDescriptor* toPin = nullptr;
    if (auto resolved = ResolveConnectEnd(view, *graph, output, pendingNode, fromPins, fromPin);
        !resolved) {
        return Result<ConnectCheck>::Failure(resolved.Error());
    }

    if (auto resolved = ResolveConnectEnd(view, *graph, input, pendingNode, toPins, toPin);
        !resolved) {
        return Result<ConnectCheck>::Failure(resolved.Error());
    }

    if (fromPin == nullptr || toPin == nullptr) {
        check.block = ConnectBlock::MissingEnd;
        return Result<ConnectCheck>::Success(check);
    }

    check.defaultCompatible = DefaultPinsCompatible(*fromPin, *toPin);

    // 입력 핀으로 들어오는 간선 수와 같은 간선이 있는지다.
    uint32 toEdgeCount = 0;
    for (const GraphEdge& edge : view.EdgesInto(*graph, check.edge.toNode)) {
        if (!(edge.toPin == check.edge.toPin)) {
            continue;
        }

        ++toEdgeCount;
        if (edge.fromNode == check.edge.fromNode && edge.fromPin == check.edge.fromPin) {
            check.block = ConnectBlock::EdgeExists;
            return Result<ConnectCheck>::Success(check);
        }
    }

    if (ConnectMakesRerouteCycle(view, *graph, check.edge)) {
        check.block = ConnectBlock::RerouteCycle;
        return Result<ConnectCheck>::Success(check);
    }

    Array<GraphEdge> outgoing(scratch);
    if (auto collected =
            view.CollectEdgesFrom(*graph, check.edge.fromNode, check.edge.fromPin, outgoing);
        !collected) {
        return Result<ConnectCheck>::Failure(collected.Error());
    }

    ConnectQuery query;
    query.graph = graph;
    query.from = PinRef{check.edge.fromNode, check.edge.fromPin};
    query.to = PinRef{check.edge.toNode, check.edge.toPin};
    query.fromPin = fromPin;
    query.toPin = toPin;
    query.toEdgeCount = toEdgeCount;
    query.fromEdgeCount = static_cast<uint32>(outgoing.Size());
    const GraphSchema* schema = view.Registry().FindSchema(view.Document().domain);
    check.verdict =
        schema != nullptr ? schema->CanConnect(view, query) : detail::DefaultConnectVerdict(query);

    const ConnectAction action = check.verdict.action;
    if (action == ConnectAction::Deny) {
        return Result<ConnectCheck>::Success(check);
    }

    // 변환 판정이면 mutator InsertConversion처럼 변환 노드 종류를 본다. 그 뒤 노드 하나·간선 둘이
    // 늘고, 바꾸기 판정은 빼는 간선만큼 줄어든 뒤 하나가 는다.
    const usize edgeCount = graph->edges.Size();
    bool full = false;
    if (action == ConnectAction::MakeWithConversion) {
        auto conversion =
            CheckConversionType(view, *graph, check.verdict.conversionNodeType, scratch);
        if (!conversion) {
            return Result<ConnectCheck>::Failure(conversion.Error());
        }

        if (conversion.Value() != ConnectBlock::None) {
            check.block = conversion.Value();
            check.verdict = ConnectVerdict{};
            return Result<ConnectCheck>::Success(check);
        }

        check.replacesInput = detail::ConversionReplacesInput(*toPin, toEdgeCount);
        const usize removed = check.replacesInput ? toEdgeCount : 0;
        full = graph->nodes.Size() >= MaxGraphNodes || edgeCount - removed + 2 > MaxGraphEdges;
    } else {
        usize removed = 0;
        if (action == ConnectAction::MakeReplacingInput ||
            action == ConnectAction::MakeReplacingBoth) {
            removed += toEdgeCount;
            check.replacesInput = toEdgeCount > 0;
        }

        if (action == ConnectAction::MakeReplacingOutput ||
            action == ConnectAction::MakeReplacingBoth) {
            removed += outgoing.Size();
        }

        full = edgeCount - removed >= MaxGraphEdges;
    }

    if (full) {
        check.block = ConnectBlock::GraphFull;
        check.verdict = ConnectVerdict{};
        check.replacesInput = false;
        return Result<ConnectCheck>::Success(check);
    }

    // 입력 쪽 간선을 빼지 않는 판정이면 mutator가 간선 한도로 거부한다.
    const bool keepsInputs =
        action == ConnectAction::Make || action == ConnectAction::MakeReplacingOutput;
    if (keepsInputs && toPin->maxEdges != UnlimitedEdges && toEdgeCount >= toPin->maxEdges) {
        check.block = ConnectBlock::EdgeLimit;
    }

    return Result<ConnectCheck>::Success(check);
}

} // namespace rocks::nodegraph
