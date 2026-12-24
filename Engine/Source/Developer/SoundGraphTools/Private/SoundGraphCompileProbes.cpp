#include "SoundGraphCompilation.h"
#include "SoundGraphMemberNames.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <SoundGraphTools/SoundGraphProbeTable.h>
#include <SoundGraphTools/SoundGraphSchema.h>

// SoundGraph 컴파일 — 출력 핀마다 값이 나오는 곳(Docs/Design/AudioSystem 3.60b.4절).
namespace rocks::soundgraph {

const SoundGraphPinOrigin* SoundGraphProbeTable::Find(Guid node, Name pin) const noexcept {
    usize at = algo::LowerBound(origins.View(), node,
                                [](const SoundGraphPinOrigin& origin, const Guid& key) noexcept {
                                    return GuidLess(origin.node, key);
                                });
    for (; at < origins.Size() && origins[at].node == node; ++at) {
        if (origins[at].pin == pin) {
            return &origins[at];
        }
    }

    return nullptr;
}

bool SoundGraphProbeTable::IsSame(const SoundGraphProbeTable& other) const noexcept {
    // Clip·String·배열 값은 같은 프로그램의 테이블 번호라 번호만 견준다.
    const auto sameValue = [](const SoundValue& left, const SoundValue& right) noexcept {
        return platform::BitCast<uint32>(left.floatValue) ==
                   platform::BitCast<uint32>(right.floatValue) &&
               left.intValue == right.intValue && left.boolValue == right.boolValue &&
               platform::BitCast<uint64>(left.timeValue) ==
                   platform::BitCast<uint64>(right.timeValue);
    };
    bool same = origins.Size() == other.origins.Size();
    for (usize index = 0; same && index < origins.Size(); ++index) {
        const SoundGraphPinOrigin& left = origins[index];
        const SoundGraphPinOrigin& right = other.origins[index];
        same = left.node == right.node && left.pin == right.pin && left.type == right.type &&
               left.fixed == right.fixed &&
               (left.fixed ? sameValue(left.value, right.value) : left.probe == right.probe);
    }

    return same;
}

} // namespace rocks::soundgraph

namespace rocks::soundgraph::compile {

namespace {

// 문서 노드와 그것을 담은 그래프다.
struct DocumentNode {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
};

DocumentNode FindDocumentNode(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return DocumentNode{&graph, &node};
            }
        }
    }

    return DocumentNode{};
}

const nodegraph::GraphEdge* FindEdgeInto(const nodegraph::Graph& graph, Guid node,
                                         Name pin) noexcept {
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.toNode == node && edge.toPin == pin) {
            return &edge;
        }
    }

    return nullptr;
}

// 이어지지 않은 경계 핀의 기본값이다. 평탄화는 이것을 받는 쪽 입력의 기본값으로 옮긴다.
BoundaryDefault FindBoundaryDefault(const nodegraph::GraphNode& holder, Name pin,
                                    const Array<nodegraph::GraphBoundaryPin>& pins) noexcept {
    BoundaryDefault found;
    for (const nodegraph::GraphBoundaryPin& each : pins) {
        found.type = each.key == pin ? each.type : found.type;
    }

    for (const nodegraph::PinValueEntry& entry : holder.inputDefaults) {
        found.value = entry.pin == pin ? &entry : found.value;
    }

    return found;
}

} // namespace

PinSource SoundGraphCompilation::FindDocumentSource(Guid node, Name pin,
                                                    BoundaryDefault& unlinked) const noexcept {
    // 접은 노드와 경계 노드는 평탄화가, 같은 입력을 둔 나머지 노드는 합치기가 없앴다. 문서에서 그
    // 자리를 지나 컴파일한 노드를 찾는다. 문서는 순환이 없지만 손상에 대비해 걸음 수를 막는다.
    usize limit = 1;
    for (const nodegraph::Graph& graph : input_.document.graphs) {
        limit += graph.nodes.Size();
    }

    auto collapsedName = input_.names.TryFind(nodegraph::CollapsedNodeTypeName);
    auto inputName = input_.names.TryFind(nodegraph::GraphInputNodeTypeName);
    auto outputName = input_.names.TryFind(nodegraph::GraphOutputNodeTypeName);
    const Name collapsed = collapsedName ? collapsedName.Value() : Name();
    const Name boundaryInput = inputName ? inputName.Value() : Name();
    const Name boundaryOutput = outputName ? outputName.Value() : Name();
    for (usize step = 0; step < limit; ++step) {
        if (const uint32 index = IndexOf(node); index != NoCompileNode) {
            return TraceSource(PinSource{index, pin});
        }

        const DocumentNode found = FindDocumentNode(input_.document, node);
        if (found.node == nullptr) {
            return PinSource{};
        }

        const nodegraph::GraphEdge* into = nullptr;
        if (found.node->type == collapsed) {
            for (const nodegraph::Graph& graph : input_.document.graphs) {
                if (graph.role != nodegraph::GraphRole::Collapsed || graph.ownerNode != node) {
                    continue;
                }

                for (const nodegraph::GraphNode& inner : graph.nodes) {
                    if (inner.type == boundaryOutput) {
                        into = FindEdgeInto(graph, inner.id, pin);
                        unlinked = FindBoundaryDefault(inner, pin, graph.outputs);
                    }
                }
            }
        } else if (found.node->type == boundaryInput) {
            const DocumentNode owner = FindDocumentNode(input_.document, found.graph->ownerNode);
            if (owner.node != nullptr) {
                into = FindEdgeInto(*owner.graph, owner.node->id, pin);
                unlinked = FindBoundaryDefault(*owner.node, pin, found.graph->inputs);
            }
        } else {
            return PinSource{FindSharedInput(*found.node), pin};
        }

        if (into == nullptr) {
            return PinSource{};
        }

        unlinked = {};
        node = into->fromNode;
        pin = into->fromPin;
    }

    return PinSource{};
}

uint32 SoundGraphCompilation::FindSharedInput(const nodegraph::GraphNode& node) const noexcept {
    const SoundDocumentNodeType* type = input_.catalog.Find(node.type);
    if (type == nullptr || type->role != SoundDocumentRole::Input) {
        return NoCompileNode;
    }

    for (uint32 index = 0; index < graph_->nodes.Size(); ++index) {
        const CompileNode& other = nodes_[index];
        if (other.document != nullptr && other.document->role == SoundDocumentRole::Input &&
            IsSameSoundMember(*other.node, *other.document, node, *type)) {
            return index;
        }
    }

    return NoCompileNode;
}

Result<void> SoundGraphCompilation::AddPinOrigin(Guid node, Name pin, Span<const uint32> executions,
                                                 SoundGraphProbeTable& table) noexcept {
    BoundaryDefault unlinked;
    const PinSource source = FindDocumentSource(node, pin, unlinked);
    if (unlinked.value != nullptr) {
        return AddBoundaryDefault(node, pin, unlinked, table);
    }

    if (source.node == NoCompileNode || !nodes_[source.node].kept) {
        return Result<void>::Success();
    }

    ValueSource value;
    auto resolved = SourceOf(source, value);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (!resolved.Value()) {
        return Result<void>::Success();
    }

    SoundGraphPinOrigin origin;
    origin.node = node;
    origin.pin = pin;
    origin.type = value.type;
    switch (value.kind) {
    case ValueSourceKind::Node:
        // 프로그램을 만든 뒤에 처음 푼 출처는 프로그램에 없는 노드일 수 있다.
        if (value.builderNode >= executions.Size() ||
            executions[value.builderNode] == NoSoundSlot) {
            return Result<void>::Success();
        }

        origin.probe.node = executions[value.builderNode];
        origin.probe.output = value.pin;
        break;
    case ValueSourceKind::Input:
        origin.probe.kind = SoundGraphProbeKind::GraphInput;
        origin.probe.output = value.graphInput;
        break;
    case ValueSourceKind::Literal:
        origin.fixed = true;
        origin.value = value.value;
        break;
    }

    return table.origins.TryPushBack(origin);
}

Result<void> SoundGraphCompilation::AddBoundaryDefault(Guid node, Name pin,
                                                       const BoundaryDefault& unlinked,
                                                       SoundGraphProbeTable& table) noexcept {
    const auto name = input_.names.Acquire(unlinked.type);
    const SoundGraphSchema schema(input_.catalog, allocator_);
    const nodegraph::PinTypeId type =
        name ? schema.FindPinTypeByStoredName(name.Value().View()) : SoundPinTypeCount;
    if (type >= SoundPinTypeCount) {
        return Result<void>::Success();
    }

    SoundGraphPinOrigin origin;
    origin.node = node;
    origin.pin = pin;
    origin.type = static_cast<SoundPinType>(type);
    origin.fixed = true;
    // 받는 노드가 같은 값을 이미 읽었다. 문자열과 배열은 빌더가 같은 값에 같은 번호를 준다.
    // 그래프에서 빠진 노드만 받으면 번호가 프로그램 테이블 밖이고, 읽을 때 값이 없다.
    auto read = ReadPinValue(*unlinked.value, origin.type, NoCompileNode, origin.value,
                             SoundGraphDiagnosticCode::InvalidPinValue,
                             "The boundary pin value cannot be read");
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    return read.Value() ? table.origins.TryPushBack(origin) : Result<void>::Success();
}

Result<void> SoundGraphCompilation::CollectPinOrigins(const SoundGraphProgram& program,
                                                      SoundGraphProbeTable& table) noexcept {
    // 빌더 노드 번호 → 실행 번호다.
    Array<uint32> executions(allocator_);
    if (!executions.TryResize(program.Nodes().Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& execution : executions) {
        execution = NoSoundSlot;
    }

    for (uint32 index = 0; index < program.Nodes().Size(); ++index) {
        executions[program.Nodes()[index].sourceNode] = index;
    }

    // 아무 데도 쓰이지 않은 Patch 출력은 여기서 처음 푼다. 프로그램은 이미 만들었으므로 그때 나는
    // 진단은 버린다.
    const usize reported = diagnostics_.items.Size();
    Result<void> added = Result<void>::Success();
    // 연결선의 출발 핀이다(접은 노드·Reroute·합친 입력 포함).
    for (const nodegraph::Graph& graph : input_.document.graphs) {
        for (usize edge = 0; added && edge < graph.edges.Size(); ++edge) {
            added = AddPinOrigin(graph.edges[edge].fromNode, graph.edges[edge].fromPin,
                                 executions.View(), table);
        }
    }

    // 이어지지 않은 출력 핀이다.
    for (uint32 index = 0; added && index < graph_->nodes.Size(); ++index) {
        const CompileNode& node = nodes_[index];
        SoundNodeLayout layout;
        if (!node.kept || node.builderNode == NoSoundSlot || node.runtime == nullptr ||
            !node.runtime->describe(node.settings, layout)) {
            continue;
        }

        for (uint32 output = 0; added && output < layout.outputCount; ++output) {
            auto pin = PinKey(layout.outputs[output].name);
            added = pin ? AddPinOrigin(node.node->id, pin.Value(), executions.View(), table)
                        : Result<void>::Failure(pin.Error());
        }
    }

    while (diagnostics_.items.Size() > reported) {
        (void)diagnostics_.items.TryRemoveAt(diagnostics_.items.Size() - 1);
    }

    if (!added) {
        return added;
    }

    // 노드 순으로 놓고 겹친 핀(출발 핀이 같은 연결선)을 하나로 줄인다.
    algo::Sort(table.origins.View(),
               [](const SoundGraphPinOrigin& left, const SoundGraphPinOrigin& right) noexcept {
                   return GuidLess(left.node, right.node);
               });
    usize kept = 0;
    usize first = 0;
    for (usize index = 0; index < table.origins.Size(); ++index) {
        const SoundGraphPinOrigin origin = table.origins[index];
        first = kept != 0 && table.origins[kept - 1].node == origin.node ? first : kept;
        bool seen = false;
        for (usize other = first; other < kept; ++other) {
            seen = seen || table.origins[other].pin == origin.pin;
        }

        if (!seen) {
            table.origins[kept++] = origin;
        }
    }

    return table.origins.TryResize(kept);
}

} // namespace rocks::soundgraph::compile
