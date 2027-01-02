#include "GraphFlattenProblems.h"
#include "GraphLoops.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::nodegraph {

StringView FlattenProblemMessage(FlattenProblemKind kind) noexcept {
    switch (kind) {
    case FlattenProblemKind::Disabled:
        return "Collapsed graph nodes cannot be disabled";
    case FlattenProblemKind::MultipleEdges:
        return "An input or output of a collapsed graph has too many connections";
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
          passNodes_(allocator), firstNext_(allocator), next_(allocator), onLoop_(allocator) {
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

        FlattenScope scope;
        scope.graph = &sub;
        scope.owner = node.id;
        scope.parent = parent;
        for (const GraphNode& inner : sub.nodes) {
            scope.input = inner.type == types_.input ? &inner : scope.input;
            scope.output = inner.type == types_.output ? &inner : scope.output;
        }

        if (HasTooManyEdges(graph, node.id, sub.inputs.View())) {
            if (auto added = Add(FlattenProblemKind::MultipleEdges, node.id, graph); !added) {
                return added;
            }
        }

        if (scope.output != nullptr && HasTooManyEdges(sub, scope.output->id, sub.outputs.View())) {
            if (auto added = Add(FlattenProblemKind::MultipleEdges, scope.output->id, sub);
                !added) {
                return added;
            }
        }

        return scopes_.TryPushBack(scope);
    }

    // node의 받는 핀 가운데 허용보다 많은 간선이 들어오는 것이 있는가. pins는 그 경계 핀들이다.
    bool HasTooManyEdges(const Graph& graph, Guid node,
                         Span<const GraphBoundaryPin> pins) const noexcept {
        for (usize index = 0; index < graph.edges.Size(); ++index) {
            const GraphEdge& edge = graph.edges[index];
            if (!(edge.toNode == node)) {
                continue;
            }

            // 이 핀의 몇째 간선인지 센다.
            usize count = 1;
            for (usize before = 0; before < index; ++before) {
                const GraphEdge& other = graph.edges[before];
                count += other.toNode == node && other.toPin == edge.toPin ? 1 : 0;
            }

            if (count > EdgeLimit(pins, edge.toPin)) {
                return true;
            }
        }

        return false;
    }

    usize EdgeLimit(Span<const GraphBoundaryPin> pins, Name key) const noexcept {
        if (types_.shared == FlattenSharedInputs::Link) {
            for (const GraphBoundaryPin& pin : pins) {
                if (pin.key == key) {
                    return pin.maxEdges == UnlimitedEdges ? NumericLimits<usize>::Max()
                                                          : pin.maxEdges;
                }
            }
        }

        return 1;
    }

    // scope at의 node로 들어오는 간선들을 next_에 더한다. pin이 있으면 그 핀의 것만이다.
    Result<void> AddEdgesInto(uint32 at, Guid node, const Name* pin) noexcept {
        const FlattenScope& scope = scopes_[at];
        for (usize index = 0; index < scope.graph->edges.Size(); ++index) {
            const GraphEdge& edge = scope.graph->edges[index];
            if (!(edge.toNode == node) || (pin != nullptr && !(edge.toPin == *pin))) {
                continue;
            }

            if (auto pushed = next_.TryPushBack(scope.firstEdge + static_cast<uint32>(index));
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 간선의 값이 지나가는 노드에서 나오면 그 노드로 값을 넣는 간선들을 더한다. 값을 만드는
    // 노드에서 나오거나 지나가는 핀에 연결이 없으면 없다.
    Result<void> AddNextOf(uint32 at, const GraphEdge& edge) noexcept {
        const FlattenScope& scope = scopes_[at];
        if (scope.input != nullptr && edge.fromNode == scope.input->id) {
            return AddEdgesInto(scope.parent, scope.owner, &edge.fromPin);
        }

        const FlattenPassNode* pass = passNodes_.Find(edge.fromNode);
        if (pass == nullptr) {
            return Result<void>::Success();
        }

        if (pass->scope == NoFlattenIndex) {
            return AddEdgesInto(at, edge.fromNode, nullptr);
        }

        const FlattenScope& inner = scopes_[pass->scope];
        return inner.output != nullptr ? AddEdgesInto(pass->scope, inner.output->id, &edge.fromPin)
                                       : Result<void>::Success();
    }

    Result<void> LinkEdges() noexcept {
        uint32 count = 0;
        for (FlattenScope& scope : scopes_) {
            scope.firstEdge = count;
            count += static_cast<uint32>(scope.graph->edges.Size());
        }

        if (auto reserved = firstNext_.TryReserve(static_cast<usize>(count) + 1); !reserved) {
            return reserved;
        }

        auto added = firstNext_.TryPushBack(0);
        for (uint32 at = 0; added && at < scopes_.Size(); ++at) {
            for (const GraphEdge& edge : scopes_[at].graph->edges) {
                added = AddNextOf(at, edge);
                if (added) {
                    added = firstNext_.TryPushBack(static_cast<uint32>(next_.Size()));
                }

                if (!added) {
                    return added;
                }
            }
        }

        return added;
    }

    Result<void> MarkLoops() noexcept {
        if (auto found = FindGraphLoops(firstNext_.View(), next_.View(), onLoop_); !found) {
            return found;
        }

        uint32 at = 0;
        for (const FlattenScope& scope : scopes_) {
            for (const GraphEdge& edge : scope.graph->edges) {
                FlattenPassNode* const pass =
                    onLoop_[at++] ? passNodes_.Find(edge.fromNode) : nullptr;
                if (pass != nullptr) {
                    pass->onLoop = true;
                }
            }
        }

        return Result<void>::Success();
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
    // 간선 i의 값이 온 간선들은 next_의 [firstNext_[i], firstNext_[i + 1])이다.
    Array<uint32> firstNext_;
    Array<uint32> next_;
    Array<bool> onLoop_;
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

Result<void> FindFlattenProblems(const GraphDocument& document, const Graph& main,
                                 const FlattenNodeTypes& types, Allocator& allocator,
                                 Array<FlattenProblem>& problems) noexcept {
    FlattenSurvey survey(document, types, allocator, problems);
    return survey.Run(main);
}

} // namespace detail

} // namespace rocks::nodegraph
