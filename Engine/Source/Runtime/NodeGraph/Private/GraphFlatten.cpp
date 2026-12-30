#include <NodeGraph/GraphFlatten.h>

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

// out의 접힌 노드 at(하위 그래프 sub)을 sub의 내용으로 바꾼다. 경계 입력에 간선이 둘 이상이면
// false(problem MultipleEdges)다.
Result<bool> FlattenSplice(Graph& out, usize at, const Graph& sub, Name inputType, Name outputType,
                           Array<FlattenedNodeOwner>& owners) noexcept {
    Allocator& allocator = out.nodes.GetAllocator();
    GraphNode collapsed(allocator);
    if (auto cloned = CloneGraphNode(out.nodes[at], collapsed); !cloned) {
        return Result<bool>::Failure(cloned.Error());
    }

    Array<GraphEdge> parentIn(allocator);
    Array<GraphEdge> parentOut(allocator);
    Array<GraphEdge> kept(allocator);
    for (const GraphEdge& edge : out.edges) {
        Array<GraphEdge>& target = edge.toNode == collapsed.id     ? parentIn
                                   : edge.fromNode == collapsed.id ? parentOut
                                                                   : kept;
        if (auto pushed = target.TryPushBack(edge); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    for (usize index = 0; index < parentIn.Size(); ++index) {
        for (usize other = index + 1; other < parentIn.Size(); ++other) {
            if (parentIn[index].toPin == parentIn[other].toPin) {
                return Result<bool>::Success(false);
            }
        }
    }

    if (auto removed = out.nodes.TryRemoveAt(at); !removed) {
        return Result<bool>::Failure(removed.Error());
    }

    FlattenBoundary boundary;
    for (const GraphNode& node : sub.nodes) {
        if (node.type == inputType || node.type == outputType) {
            (node.type == inputType ? boundary.input : boundary.output) = &node;
            continue;
        }

        GraphNode copy(allocator);
        if (auto cloned = CloneGraphNode(node, copy); !cloned) {
            return Result<bool>::Failure(cloned.Error());
        }

        if (auto pushed = out.nodes.TryPushBack(Move(copy)); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        if (auto pushed = owners.TryPushBack(FlattenedNodeOwner{node.id, sub.id}); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    const auto isInput = [&](Guid id) noexcept {
        return boundary.input != nullptr && boundary.input->id == id;
    };
    const auto isOutput = [&](Guid id) noexcept {
        return boundary.output != nullptr && boundary.output->id == id;
    };
    // 경계 입력 k의 부모 쪽 값이다: 간선이면 그 간선, 아니면 접힌 노드 입력 k의 기본값(없으면 둘 다
    // null — 받는 쪽은 자기 기본값).
    const auto parentSource = [&](Name key, const GraphEdge*& edge,
                                  const PinValueEntry*& value) noexcept {
        edge = nullptr;
        for (const GraphEdge& source : parentIn) {
            edge = source.toPin == key ? &source : edge;
        }

        value = edge == nullptr ? FlattenFindDefault(collapsed, key) : nullptr;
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
                return Result<bool>::Failure(pushed.Error());
            }

            continue;
        }

        if (auto fed = feed(edge.fromPin, edge.toNode, edge.toPin, edge.order); !fed) {
            return Result<bool>::Failure(fed.Error());
        }
    }

    // 부모의 C.k → W: 하위 그래프의 Z → Output.k로, 통과(Input.k' → Output.k)면 부모 쪽 값으로,
    // Output.k가 연결 없으면 Graph.Output 입력 k의 기본값으로 잇는다.
    for (const GraphEdge& consumer : parentOut) {
        const GraphEdge* inner = nullptr;
        for (const GraphEdge& edge : sub.edges) {
            inner = isOutput(edge.toNode) && edge.toPin == consumer.fromPin ? &edge : inner;
        }

        Result<void> linked = Result<void>::Success();
        if (inner == nullptr) {
            const PinValueEntry* value =
                boundary.output != nullptr ? FlattenFindDefault(*boundary.output, consumer.fromPin)
                                           : nullptr;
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
            return Result<bool>::Failure(linked.Error());
        }
    }

    out.edges = Move(kept);
    return Result<bool>::Success(true);
}

} // namespace

Result<bool> FlattenCollapsedGraphs(const GraphDocument& document, const Graph& main,
                                    NamePool& names, Graph& out, Array<FlattenedNodeOwner>& owners,
                                    FlattenProblem& problem) noexcept {
    problem = FlattenProblem{};
    auto collapsedName = names.TryFind(CollapsedNodeTypeName);
    if (!collapsedName) {
        return Result<bool>::Success(false);
    }

    const Name collapsed = collapsedName.Value();
    bool any = false;
    for (const GraphNode& node : main.nodes) {
        any = any || node.type == collapsed;
    }

    if (!any) {
        return Result<bool>::Success(false);
    }

    auto inputName = names.TryFind(GraphInputNodeTypeName);
    auto outputName = names.TryFind(GraphOutputNodeTypeName);
    const Name inputType = inputName ? inputName.Value() : Name();
    const Name outputType = outputName ? outputName.Value() : Name();
    if (auto cloned = CloneGraph(main, out); !cloned) {
        return Result<bool>::Failure(cloned.Error());
    }

    // 문서의 하위 그래프는 저마다 접힌 노드 하나가 가리키므로 펼침 수는 그래프 수를 넘지 않는다.
    usize spliced = 0;
    usize index = 0;
    while (index < out.nodes.Size()) {
        const GraphNode& node = out.nodes[index];
        if (!(node.type == collapsed)) {
            ++index;
            continue;
        }

        const Graph* sub = nullptr;
        for (const Graph& graph : document.graphs) {
            if (graph.role == GraphRole::Collapsed && graph.ownerNode == node.id) {
                sub = &graph;
            }
        }

        if (sub == nullptr) {
            // 하위 그래프가 없다(GI가 막는다) — 컴파일러가 모르는 노드로 진단하게 둔다.
            ++index;
            continue;
        }

        const Guid id = node.id;
        if (node.enableState == NodeEnableState::Disabled) {
            problem = FlattenProblem{FlattenProblemKind::Disabled, id};
            return Result<bool>::Success(false);
        }

        if (++spliced > document.graphs.Size()) {
            problem = FlattenProblem{FlattenProblemKind::TooDeep, id};
            return Result<bool>::Success(false);
        }

        auto done = FlattenSplice(out, index, *sub, inputType, outputType, owners);
        if (!done) {
            return Result<bool>::Failure(done.Error());
        }

        if (!done.Value()) {
            problem = FlattenProblem{FlattenProblemKind::MultipleEdges, id};
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::nodegraph
