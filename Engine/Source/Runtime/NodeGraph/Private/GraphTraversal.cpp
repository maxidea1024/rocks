#include <NodeGraph/GraphTraversal.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>

namespace rocks::nodegraph {

namespace {

// 전이적 순회의 넓힘 한도다(frontier 끝까지 — 한 걸음은 from에서 바로 닿은 수).
constexpr usize TraversalExpandAll = NumericLimits<usize>::Max();

} // namespace

Result<void> CollectConnectedNodes(const Graph& graph, Span<const Guid> from,
                                   PinDirection direction, bool transitive, Allocator& allocator,
                                   Array<Guid>& out, Span<const Guid> stops) noexcept {
    out.Clear();
    const usize nodeCount = graph.nodes.Size();
    HashMap<Guid, usize> indexOf(allocator);
    if (auto reserved = indexOf.Reserve(nodeCount); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < nodeCount; ++index) {
        if (auto inserted = indexOf.Insert(Guid(graph.nodes[index].id), usize(index)); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    // 간선을 걸음 방향의 인접 표(CSR — 노드마다 시작 자리, 이웃 index 목록)로 모은다.
    const bool upstream = direction == PinDirection::Input;
    Array<usize> offsets(allocator);
    Array<usize> neighbors(allocator);
    if (auto sized = offsets.TryResize(nodeCount + 1); !sized) {
        return sized;
    }

    for (usize& offset : offsets) {
        offset = 0;
    }

    for (const GraphEdge& edge : graph.edges) {
        const usize* start = indexOf.Find(upstream ? edge.toNode : edge.fromNode);
        const usize* next = indexOf.Find(upstream ? edge.fromNode : edge.toNode);
        if (start != nullptr && next != nullptr) {
            ++offsets[*start + 1];
        }
    }

    for (usize index = 0; index < nodeCount; ++index) {
        offsets[index + 1] += offsets[index];
    }

    if (auto sized = neighbors.TryResize(offsets[nodeCount]); !sized) {
        return sized;
    }

    Array<usize> fill(allocator);
    if (auto copied = fill.TryAppend(offsets.View()); !copied) {
        return copied;
    }

    for (const GraphEdge& edge : graph.edges) {
        const usize* start = indexOf.Find(upstream ? edge.toNode : edge.fromNode);
        const usize* next = indexOf.Find(upstream ? edge.fromNode : edge.toNode);
        if (start != nullptr && next != nullptr) {
            neighbors[fill[*start]++] = *next;
        }
    }

    // 너비 우선이다. 닿은 노드 표지는 out에 담은 노드다(from 자신은 순환으로 닿을 때만).
    Array<bool> reached(allocator);
    Array<usize> frontier(allocator);
    if (auto sized = reached.TryResize(nodeCount); !sized) {
        return sized;
    }

    for (bool& mark : reached) {
        mark = false;
    }

    // 나아가지 않는 노드는 이웃이 없는 것으로 본다.
    Array<bool> stopped(allocator);
    if (auto sized = stopped.TryResize(nodeCount); !sized) {
        return sized;
    }

    for (bool& mark : stopped) {
        mark = false;
    }

    for (const Guid& id : stops) {
        if (const usize* found = indexOf.Find(id)) {
            stopped[*found] = true;
        }
    }

    for (const Guid& id : from) {
        if (const usize* found = indexOf.Find(id)) {
            if (auto pushed = frontier.TryPushBack(*found); !pushed) {
                return pushed;
            }
        }
    }

    usize head = 0;
    // 한 걸음이면 from에서 바로 닿은 노드만 넓힌다(그 뒤 frontier는 담기만 한다).
    const usize expandLimit = transitive ? TraversalExpandAll : frontier.Size();
    while (head < frontier.Size()) {
        const usize at = frontier[head];
        const bool expand = head < expandLimit && !stopped[at];
        ++head;
        if (!expand) {
            continue;
        }

        for (usize slot = offsets[at]; slot < offsets[at + 1]; ++slot) {
            const usize next = neighbors[slot];
            if (reached[next]) {
                continue;
            }

            reached[next] = true;
            if (auto pushed = out.TryPushBack(Guid(graph.nodes[next].id)); !pushed) {
                return pushed;
            }

            if (auto pushed = frontier.TryPushBack(next); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::nodegraph
