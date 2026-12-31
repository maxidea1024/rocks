#include "GraphFlattenProblems.h"

#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 하위 그래프 평탄화다(Docs/Design/NodeGraph 10.1절, 처음 쓴 곳은 MaterialSystem 6.12절 개정 56).
namespace rocks::nodegraph {

namespace {

GraphEdge FlattenMakeEdge(Guid fromNode, Name fromPin, Guid toNode, Name toPin,
                          uint32 order) noexcept {
    GraphEdge edge;
    edge.fromNode = fromNode;
    edge.fromPin = fromPin;
    edge.toNode = toNode;
    edge.toPin = toPin;
    edge.order = order;
    return edge;
}

const PinValueEntry* FlattenFindDefault(const GraphNode& node, Name pin) noexcept {
    for (const PinValueEntry& entry : node.inputDefaults) {
        if (entry.pin == pin) {
            return &entry;
        }
    }

    return nullptr;
}

// nodes의 id 노드 입력 pin 기본값을 value로 바꾼다(없으면 더한다).
Result<void> FlattenSetDefault(Array<GraphNode>& nodes, Guid id, Name pin,
                               const PinValueEntry& value) noexcept {
    for (GraphNode& node : nodes) {
        if (!(node.id == id)) {
            continue;
        }

        for (PinValueEntry& entry : node.inputDefaults) {
            if (entry.pin == pin) {
                entry.value.bytes.Clear();
                return entry.value.bytes.TryAppend(value.value.bytes.View());
            }
        }

        PinValueEntry entry(node.inputDefaults.GetAllocator());
        entry.pin = pin;
        if (auto copied = entry.value.bytes.TryAppend(value.value.bytes.View()); !copied) {
            return copied;
        }

        return node.inputDefaults.TryPushBack(Move(entry));
    }

    return Result<void>::Success();
}

// 하위 그래프 sub의 경계 노드다(GI15 — 입력·출력 하나씩).
struct FlattenBoundary {
    const GraphNode* input = nullptr;
    const GraphNode* output = nullptr;
};

// out의 접힌 노드 at(하위 그래프 sub)을 sub의 내용으로 바꾼다. FindFlattenProblems가 문제를 찾지
// 않은 문서여야 한다.
Result<void> FlattenSplice(Graph& out, usize at, const Graph& sub, Name inputType, Name outputType,
                           Array<FlattenedNodeOwner>& owners) noexcept {
    Allocator& allocator = out.nodes.GetAllocator();
    GraphNode collapsed(allocator);
    if (auto cloned = CloneGraphNode(out.nodes[at], collapsed); !cloned) {
        return Result<void>::Failure(cloned.Error());
    }

    // 자기 출력을 자기 입력에 이은 간선은 parentIn에만 둔다. 받는 쪽이 안의 노드이기 때문이다.
    Array<GraphEdge> parentIn(allocator);
    Array<GraphEdge> parentOut(allocator);
    Array<GraphEdge> kept(allocator);
    for (const GraphEdge& edge : out.edges) {
        Array<GraphEdge>& target = edge.toNode == collapsed.id     ? parentIn
                                   : edge.fromNode == collapsed.id ? parentOut
                                                                   : kept;
        if (auto pushed = target.TryPushBack(edge); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    if (auto removed = out.nodes.TryRemoveAt(at); !removed) {
        return Result<void>::Failure(removed.Error());
    }

    FlattenBoundary boundary;
    for (const GraphNode& node : sub.nodes) {
        if (node.type == inputType || node.type == outputType) {
            (node.type == inputType ? boundary.input : boundary.output) = &node;
            continue;
        }

        GraphNode copy(allocator);
        if (auto cloned = CloneGraphNode(node, copy); !cloned) {
            return Result<void>::Failure(cloned.Error());
        }

        if (auto pushed = out.nodes.TryPushBack(Move(copy)); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }

        if (auto pushed = owners.TryPushBack(FlattenedNodeOwner{node.id, sub.id}); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    const auto isInput = [&](Guid id) noexcept {
        return boundary.input != nullptr && boundary.input->id == id;
    };
    const auto isOutput = [&](Guid id) noexcept {
        return boundary.output != nullptr && boundary.output->id == id;
    };
    // 경계 출력 k로 값을 넣는 하위 그래프의 간선과, 그 간선이 없을 때의 기본값이다.
    const auto innerSource = [&](Name key) noexcept {
        return boundary.output != nullptr ? detail::FindFlattenEdge(sub, boundary.output->id, &key)
                                          : nullptr;
    };
    const auto outputDefault = [&](Name key) noexcept -> const PinValueEntry* {
        return boundary.output != nullptr ? FlattenFindDefault(*boundary.output, key) : nullptr;
    };
    // 경계 입력 k의 부모 쪽 값이다: 간선이면 그 간선, 아니면 접힌 노드 입력 k의 기본값(없으면 둘 다
    // null — 받는 쪽은 자기 기본값).
    const auto parentSource = [&](Name key, const GraphEdge*& edge,
                                  const PinValueEntry*& value) noexcept {
        edge = nullptr;
        value = nullptr;
        // 접힌 노드의 출력이 자기 입력으로 돌아오면 그 출력의 소스까지 따라간다. 입력마다 한 번이면
        // 끝난다(끝나지 않는 고리는 Loop 문제라 여기 오지 않는다).
        for (usize step = 0; step <= parentIn.Size(); ++step) {
            const GraphEdge* source = nullptr;
            for (const GraphEdge& each : parentIn) {
                source = each.toPin == key ? &each : source;
            }

            if (source == nullptr) {
                value = FlattenFindDefault(collapsed, key);
                return;
            }

            if (!(source->fromNode == collapsed.id)) {
                edge = source;
                return;
            }

            const GraphEdge* inner = innerSource(source->fromPin);
            if (inner == nullptr) {
                value = outputDefault(source->fromPin);
                return;
            }

            if (!isInput(inner->fromNode)) {
                edge = inner;
                return;
            }

            key = inner->fromPin;
        }
    };
    // 받는 쪽 (node, pin)에 경계 입력 k의 부모 쪽 값을 잇는다.
    const auto feed = [&](Name key, Guid node, Name pin, uint32 order) noexcept -> Result<void> {
        const GraphEdge* edge = nullptr;
        const PinValueEntry* value = nullptr;
        parentSource(key, edge, value);
        if (edge != nullptr) {
            return kept.TryPushBack(
                FlattenMakeEdge(edge->fromNode, edge->fromPin, node, pin, order));
        }

        return value != nullptr ? FlattenSetDefault(out.nodes, node, pin, *value)
                                : Result<void>::Success();
    };

    // 하위 그래프 안 간선: 경계를 지나지 않으면 그대로, Input.k → Y는 부모 쪽 값으로 잇는다.
    for (const GraphEdge& edge : sub.edges) {
        if (isOutput(edge.toNode)) {
            continue;
        }

        if (!isInput(edge.fromNode)) {
            if (auto pushed = kept.TryPushBack(edge); !pushed) {
                return Result<void>::Failure(pushed.Error());
            }

            continue;
        }

        if (auto fed = feed(edge.fromPin, edge.toNode, edge.toPin, edge.order); !fed) {
            return Result<void>::Failure(fed.Error());
        }
    }

    // 부모의 C.k → W: 하위 그래프의 Z → Output.k로, 통과(Input.k' → Output.k)면 부모 쪽 값으로,
    // Output.k가 연결 없으면 Graph.Output 입력 k의 기본값으로 잇는다.
    for (const GraphEdge& consumer : parentOut) {
        const GraphEdge* inner = innerSource(consumer.fromPin);
        Result<void> linked = Result<void>::Success();
        if (inner == nullptr) {
            const PinValueEntry* value = outputDefault(consumer.fromPin);
            if (value != nullptr) {
                linked = FlattenSetDefault(out.nodes, consumer.toNode, consumer.toPin, *value);
            }
        } else if (isInput(inner->fromNode)) {
            linked = feed(inner->fromPin, consumer.toNode, consumer.toPin, consumer.order);
        } else {
            linked = kept.TryPushBack(FlattenMakeEdge(
                inner->fromNode, inner->fromPin, consumer.toNode, consumer.toPin, consumer.order));
        }

        if (!linked) {
            return Result<void>::Failure(linked.Error());
        }
    }

    out.edges = Move(kept);
    return Result<void>::Success();
}

} // namespace

Result<bool> FlattenCollapsedGraphs(const GraphDocument& document, const Graph& main,
                                    NamePool& names, Graph& out, Array<FlattenedNodeOwner>& owners,
                                    Array<FlattenProblem>& problems) noexcept {
    problems.Clear();
    const auto typeOf = [&](StringView name) noexcept {
        auto found = names.TryFind(name);
        return found ? found.Value() : Name();
    };
    detail::FlattenNodeTypes types;
    types.collapsed = typeOf(CollapsedNodeTypeName);
    bool any = false;
    for (const GraphNode& node : main.nodes) {
        any = any || (types.collapsed.IsValid() && node.type == types.collapsed);
    }

    if (!any) {
        return Result<bool>::Success(false);
    }

    types.input = typeOf(GraphInputNodeTypeName);
    types.output = typeOf(GraphOutputNodeTypeName);
    types.reroute = typeOf(RerouteNodeTypeName);
    if (auto found =
            detail::FindFlattenProblems(document, main, types, out.nodes.GetAllocator(), problems);
        !found) {
        return Result<bool>::Failure(found.Error());
    }

    if (!problems.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    if (auto cloned = CloneGraph(main, out); !cloned) {
        return Result<bool>::Failure(cloned.Error());
    }

    usize index = 0;
    while (index < out.nodes.Size()) {
        const GraphNode& node = out.nodes[index];
        const Graph* sub =
            node.type == types.collapsed ? detail::FindCollapsedGraph(document, node.id) : nullptr;
        if (sub == nullptr) {
            // 하위 그래프가 없는 접힌 노드(GI16이 막는다)는 컴파일러가 모르는 노드로 진단하게 둔다.
            ++index;
            continue;
        }

        if (auto done = FlattenSplice(out, index, *sub, types.input, types.output, owners); !done) {
            return Result<bool>::Failure(done.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::nodegraph
