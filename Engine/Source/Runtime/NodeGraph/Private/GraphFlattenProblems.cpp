#include "GraphFlattenProblems.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>

namespace rocks::nodegraph {

StringView FlattenProblemMessage(FlattenProblemKind kind) noexcept {
    switch (kind) {
    case FlattenProblemKind::Disabled:
        return "Collapsed graph nodes cannot be disabled";
    case FlattenProblemKind::MultipleEdges:
        return "A collapsed graph input has more than one connection";
    case FlattenProblemKind::TooDeep:
        return "Collapsed graphs nest deeper than the document has graphs";
    case FlattenProblemKind::Loop:
        return "The node is part of a cycle that has only collapsed graphs and reroute nodes";
    case FlattenProblemKind::None:
        break;
    }

    return {};
}

namespace detail {

namespace {

constexpr uint32 NoFlattenIndex = NumericLimits<uint32>::Max();

// 펼칠 그래프 하나다. 첫 원소는 주 그래프다.
struct FlattenScope {
    const Graph* graph = nullptr;
    // 접힌 노드와 그 노드가 있는 scope다(주 그래프는 없음).
    Guid owner{};
    uint32 parent = NoFlattenIndex;
    // 하위 그래프의 경계 노드다.
    const GraphNode* input = nullptr;
    const GraphNode* output = nullptr;
    // 이 그래프의 첫 간선의 번호다.
    uint32 firstEdge = 0;
};

// 값을 그대로 지나가게 하는 노드(접힌 노드, 재경유)다.
struct FlattenPassNode {
    // 접힌 노드의 하위 그래프 scope다. 재경유는 없음이다.
    uint32 scope = NoFlattenIndex;
    bool onLoop = false;
};

class FlattenSurvey {
public:
    FlattenSurvey(const GraphDocument& document, const FlattenNodeTypes& types,
                  Allocator& allocator, Array<FlattenProblem>& problems) noexcept
        : document_(document), types_(types), problems_(problems), scopes_(allocator),
          passNodes_(allocator), next_(allocator), walks_(allocator) {
    }

    Result<void> Run(const Graph& main) noexcept {
        FlattenScope first;
        first.graph = &main;
        if (auto pushed = scopes_.TryPushBack(first); !pushed) {
            return pushed;
        }

        for (uint32 at = 0; at < scopes_.Size(); ++at) {
            auto visited = VisitNodes(at);
            if (!visited) {
                return Result<void>::Failure(visited.Error());
            }

            // 끝이 없는 중첩이다. 그래프가 서로를 품으므로 다른 문제를 볼 수 없다.
            if (!visited.Value()) {
                return Result<void>::Success();
            }
        }

        if (auto linked = LinkEdges(); !linked) {
            return linked;
        }

        if (auto marked = MarkLoops(); !marked) {
            return marked;
        }

        return ReportLoops();
    }

private:
    Result<void> Add(FlattenProblemKind kind, Guid node, const Graph& graph) noexcept {
        return problems_.TryPushBack(FlattenProblem{kind, node, graph.id});
    }

    // scope at의 접힌 노드와 재경유를 적고 하위 그래프를 scopes_ 끝에 더한다. 중첩이 문서의 그래프
    // 수를 넘으면 TooDeep을 남기고 false다.
    Result<bool> VisitNodes(uint32 at) noexcept {
        const Graph& graph = *scopes_[at].graph;
        for (const GraphNode& node : graph.nodes) {
            FlattenPassNode pass;
            if (node.type == types_.collapsed) {
                const Graph* sub = FindCollapsedGraph(document_, node.id);
                if (sub == nullptr) {
                    continue;
                }

                if (scopes_.Size() >= document_.graphs.Size()) {
                    auto added = Add(FlattenProblemKind::TooDeep, node.id, graph);
                    return added ? Result<bool>::Success(false)
                                 : Result<bool>::Failure(added.Error());
                }

                pass.scope = static_cast<uint32>(scopes_.Size());
                if (auto opened = OpenCollapsed(at, node, *sub); !opened) {
                    return Result<bool>::Failure(opened.Error());
                }
            } else if (!types_.reroute.IsValid() || !(node.type == types_.reroute)) {
                continue;
            }

            if (auto inserted = passNodes_.InsertOrAssign(node.id, pass); !inserted) {
                return Result<bool>::Failure(inserted.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    Result<void> OpenCollapsed(uint32 parent, const GraphNode& node, const Graph& sub) noexcept {
        const Graph& graph = *scopes_[parent].graph;
        if (node.enableState == NodeEnableState::Disabled) {
            if (auto added = Add(FlattenProblemKind::Disabled, node.id, graph); !added) {
                return added;
            }
        }

        if (HasSharedInput(graph, node.id)) {
            if (auto added = Add(FlattenProblemKind::MultipleEdges, node.id, graph); !added) {
                return added;
            }
        }

        FlattenScope scope;
        scope.graph = &sub;
        scope.owner = node.id;
        scope.parent = parent;
        for (const GraphNode& inner : sub.nodes) {
            scope.input = inner.type == types_.input ? &inner : scope.input;
            scope.output = inner.type == types_.output ? &inner : scope.output;
        }

        return scopes_.TryPushBack(scope);
    }

    // node의 입력 핀 하나에 간선이 둘 이상 들어오는가.
    static bool HasSharedInput(const Graph& graph, Guid node) noexcept {
        for (usize index = 0; index < graph.edges.Size(); ++index) {
            const GraphEdge& edge = graph.edges[index];
            if (edge.toNode == node && FindFlattenEdge(graph, node, &edge.toPin) != &edge) {
                return true;
            }
        }

        return false;
    }

    uint32 EdgeIndex(uint32 scope, const GraphEdge* edge) const noexcept {
        return edge == nullptr ? NoFlattenIndex
                               : scopes_[scope].firstEdge +
                                     static_cast<uint32>(edge - scopes_[scope].graph->edges.Data());
    }

    // 간선의 값이 지나가는 노드에서 나오면 그 노드로 값을 넣는 간선이다. 값을 만드는 노드에서
    // 나오거나 지나가는 핀에 연결이 없으면 없음이다.
    uint32 NextOf(uint32 at, const GraphEdge& edge) const noexcept {
        const FlattenScope& scope = scopes_[at];
        if (scope.input != nullptr && edge.fromNode == scope.input->id) {
            return EdgeIndex(scope.parent, FindFlattenEdge(*scopes_[scope.parent].graph,
                                                           scope.owner, &edge.fromPin));
        }

        const FlattenPassNode* pass = passNodes_.Find(edge.fromNode);
        if (pass == nullptr) {
            return NoFlattenIndex;
        }

        if (pass->scope == NoFlattenIndex) {
            return EdgeIndex(at, FindFlattenEdge(*scope.graph, edge.fromNode, nullptr));
        }

        const FlattenScope& inner = scopes_[pass->scope];
        return inner.output != nullptr
                   ? EdgeIndex(pass->scope,
                               FindFlattenEdge(*inner.graph, inner.output->id, &edge.fromPin))
                   : NoFlattenIndex;
    }

    Result<void> LinkEdges() noexcept {
        uint32 count = 0;
        for (FlattenScope& scope : scopes_) {
            scope.firstEdge = count;
            count += static_cast<uint32>(scope.graph->edges.Size());
        }

        if (auto reserved = next_.TryReserve(count); !reserved) {
            return reserved;
        }

        for (uint32 at = 0; at < scopes_.Size(); ++at) {
            for (const GraphEdge& edge : scopes_[at].graph->edges) {
                if (auto pushed = next_.TryPushBack(NextOf(at, edge)); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 간선마다 다음이 하나뿐이므로 걸음마다 번호를 적어, 같은 걸음의 번호를 다시 만나면 고리다.
    Result<void> MarkLoops() noexcept {
        if (auto sized = walks_.TryResize(next_.Size()); !sized) {
            return sized;
        }

        for (uint32& walk : walks_) {
            walk = 0;
        }

        for (uint32 start = 0; start < next_.Size(); ++start) {
            const uint32 walk = start + 1;
            uint32 at = start;
            while (at != NoFlattenIndex && walks_[at] == 0) {
                walks_[at] = walk;
                at = next_[at];
            }

            if (at == NoFlattenIndex || walks_[at] != walk) {
                continue;
            }

            const uint32 first = at;
            do {
                if (FlattenPassNode* pass = passNodes_.Find(EdgeAt(at).fromNode)) {
                    pass->onLoop = true;
                }

                at = next_[at];
            } while (at != first);
        }

        return Result<void>::Success();
    }

    const GraphEdge& EdgeAt(uint32 index) const noexcept {
        uint32 scope = 0;
        while (index - scopes_[scope].firstEdge >= scopes_[scope].graph->edges.Size()) {
            ++scope;
        }

        return scopes_[scope].graph->edges[index - scopes_[scope].firstEdge];
    }

    Result<void> ReportLoops() noexcept {
        for (const FlattenScope& scope : scopes_) {
            for (const GraphNode& node : scope.graph->nodes) {
                const FlattenPassNode* pass = passNodes_.Find(node.id);
                if (pass == nullptr || !pass->onLoop) {
                    continue;
                }

                if (auto added = Add(FlattenProblemKind::Loop, node.id, *scope.graph); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    const GraphDocument& document_;
    const FlattenNodeTypes& types_;
    Array<FlattenProblem>& problems_;
    Array<FlattenScope> scopes_;
    HashMap<Guid, FlattenPassNode> passNodes_;
    // 간선의 값이 온 간선이다(NextOf).
    Array<uint32> next_;
    Array<uint32> walks_;
};

} // namespace

const Graph* FindCollapsedGraph(const GraphDocument& document, Guid node) noexcept {
    const Graph* found = nullptr;
    for (const Graph& graph : document.graphs) {
        if (graph.role == GraphRole::Collapsed && graph.ownerNode == node) {
            found = &graph;
        }
    }

    return found;
}

const GraphEdge* FindFlattenEdge(const Graph& graph, Guid node, const Name* pin) noexcept {
    const GraphEdge* found = nullptr;
    for (const GraphEdge& edge : graph.edges) {
        if (edge.toNode == node && (pin == nullptr || edge.toPin == *pin)) {
            found = &edge;
        }
    }

    return found;
}

Result<void> FindFlattenProblems(const GraphDocument& document, const Graph& main,
                                 const FlattenNodeTypes& types, Allocator& allocator,
                                 Array<FlattenProblem>& problems) noexcept {
    FlattenSurvey survey(document, types, allocator, problems);
    return survey.Run(main);
}

} // namespace detail

} // namespace rocks::nodegraph
