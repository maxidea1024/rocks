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
Result<void> FlattenSplice(Graph& out, usize at, const Graph& sub,
                           const detail::FlattenNodeTypes& types,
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
        if (node.type == types.input || node.type == types.output) {
            (node.type == types.input ? boundary.input : boundary.output) = &node;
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
    // 경계 출력 key로 들어오는 하위 그래프의 간선마다 visit를 부르고, 하나라도 있었는지다.
    const auto eachInner = [&](Name key, auto&& visit) noexcept -> Result<bool> {
        bool any = false;
        for (const GraphEdge& edge : sub.edges) {
            if (!isOutput(edge.toNode) || !(edge.toPin == key)) {
                continue;
            }

            any = true;
            if (Result<void> visited = visit(edge); !visited) {
                return Result<bool>::Failure(visited.Error());
            }
        }

        return Result<bool>::Success(any);
    };
    const auto outputDefault = [&](Name key) noexcept -> const PinValueEntry* {
        return boundary.output != nullptr ? FlattenFindDefault(*boundary.output, key) : nullptr;
    };
    // 경계 입력 하나의 부모 쪽 값이다: 간선들, 간선이 없으면 기본값(둘 다 없으면 받는 쪽은 자기
    // 기본값).
    Array<const GraphEdge*> sources(allocator);
    const PinValueEntry* sourceValue = nullptr;
    Array<Name> keys(allocator);
    const auto addKey = [&](Name key) noexcept {
        for (const Name known : keys) {
            if (known == key) {
                return Result<void>::Success();
            }
        }

        return keys.TryPushBack(key);
    };
    // 접힌 노드의 출력이 자기 입력으로 돌아오면 그 출력의 소스까지 따라간다. keys가 그렇게 이어진
    // 경계 입력들이라 모두 한 번씩 본다.
    const auto findSources = [&](Name first) noexcept -> Result<void> {
        sources.Clear();
        sourceValue = nullptr;
        keys.Clear();
        auto added = addKey(first);
        for (usize index = 0; added && index < keys.Size(); ++index) {
            const Name key = keys[index];
            bool any = false;
            for (const GraphEdge& edge : parentIn) {
                if (!(edge.toPin == key)) {
                    continue;
                }

                any = true;
                if (!(edge.fromNode == collapsed.id)) {
                    added = sources.TryPushBack(&edge);
                } else {
                    auto inner = eachInner(edge.fromPin, [&](const GraphEdge& source) noexcept {
                        return isInput(source.fromNode) ? addKey(source.fromPin)
                                                        : sources.TryPushBack(&source);
                    });
                    added = inner ? Result<void>::Success() : Result<void>::Failure(inner.Error());
                    if (inner && !inner.Value() && sourceValue == nullptr) {
                        sourceValue = outputDefault(edge.fromPin);
                    }
                }

                if (!added) {
                    return added;
                }
            }

            if (!any && sourceValue == nullptr) {
                sourceValue = FlattenFindDefault(collapsed, key);
            }
        }

        return added;
    };
    // 여럿을 받는 핀에는 같은 값이 두 길로 올 수 있다. 같은 간선은 하나만 둔다.
    const auto keep = [&](const GraphEdge& source, Guid node, Name pin, uint32 order) noexcept {
        if (types.shared == FlattenSharedInputs::Link) {
            for (const GraphEdge& edge : kept) {
                if (edge.toNode == node && edge.toPin == pin && edge.fromNode == source.fromNode &&
                    edge.fromPin == source.fromPin) {
                    return Result<void>::Success();
                }
            }
        }

        return kept.TryPushBack(FlattenMakeEdge(source.fromNode, source.fromPin, node, pin, order));
    };
    // 받는 쪽 (node, pin)에 경계 입력 key의 부모 쪽 값을 잇는다.
    const auto feed = [&](Name key, Guid node, Name pin, uint32 order) noexcept -> Result<void> {
        if (auto found = findSources(key); !found) {
            return found;
        }

        for (const GraphEdge* const source : sources) {
            if (auto pushed = keep(*source, node, pin, order); !pushed) {
                return pushed;
            }
        }

        return sources.IsEmpty() && sourceValue != nullptr
                   ? FlattenSetDefault(out.nodes, node, pin, *sourceValue)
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
        auto linked = eachInner(consumer.fromPin, [&](const GraphEdge& inner) noexcept {
            return isInput(inner.fromNode)
                       ? feed(inner.fromPin, consumer.toNode, consumer.toPin, consumer.order)
                       : keep(inner, consumer.toNode, consumer.toPin, consumer.order);
        });
        if (!linked) {
            return Result<void>::Failure(linked.Error());
        }

        const PinValueEntry* const value =
            linked.Value() ? nullptr : outputDefault(consumer.fromPin);
        if (value == nullptr) {
            continue;
        }

        if (auto set = FlattenSetDefault(out.nodes, consumer.toNode, consumer.toPin, *value);
            !set) {
            return set;
        }
    }

    out.edges = Move(kept);
    return Result<void>::Success();
}

} // namespace

Result<bool> FlattenCollapsedGraphs(const GraphDocument& document, const Graph& main,
                                    NamePool& names, Graph& out, Array<FlattenedNodeOwner>& owners,
                                    Array<FlattenProblem>& problems,
                                    FlattenSharedInputs shared) noexcept {
    problems.Clear();
    const auto typeOf = [&](StringView name) noexcept {
        auto found = names.TryFind(name);
        return found ? found.Value() : Name();
    };
    detail::FlattenNodeTypes types;
    types.shared = shared;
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

        if (auto done = FlattenSplice(out, index, *sub, types, owners); !done) {
            return Result<bool>::Failure(done.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::nodegraph
