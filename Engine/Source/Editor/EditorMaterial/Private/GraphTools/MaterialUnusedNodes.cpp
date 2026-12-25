#include "MaterialUnusedNodes.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <MaterialCompiler/MaterialCustomOutputs.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 결과에 쓰이지 않는 노드 찾기다(Docs/Design/MaterialEditor 13.3절 MED62).
namespace rocks::editor {

namespace {

constexpr StringView RerouteUsageTypeName = "Material.NamedRerouteUsage";
constexpr StringView RerouteDeclarationField = "declaration";

enum class NodeUse : uint8 {
    Unused,
    // 안의 노드가 쓰여서 남기는 접은 노드다. 제 입출력은 쓰이지 않을 수 있다.
    Kept,
    Used
};

// 문서 안의 노드 자리다.
struct NodePlace {
    usize graph = 0;
    usize node = 0;
};

Name FindTypeName(const NamePool& names, StringView text) noexcept {
    const auto found = names.TryFind(text);
    return found ? found.Value() : Name();
}

bool IsSameType(Name type, Name known) noexcept {
    return !known.IsNone() && type == known;
}

// 머티리얼과 함수의 결과 노드 종류다.
constexpr StringView GraphResultTypeNames[] = {material::MaterialOutputNodeTypeName,
                                               material::MaterialFunctionOutputNodeTypeName,
                                               material::MaterialLayerOutputNodeTypeName};
constexpr usize GraphResultTypeCount = sizeof(GraphResultTypeNames) / sizeof(StringView);

class GraphResultTypes final {
public:
    explicit GraphResultTypes(const NamePool& names) noexcept {
        for (usize index = 0; index < GraphResultTypeCount; ++index) {
            types_[index] = FindTypeName(names, GraphResultTypeNames[index]);
        }
    }

    bool Contains(Name type) const noexcept {
        for (const Name& known : types_) {
            if (IsSameType(type, known)) {
                return true;
            }
        }

        return false;
    }

private:
    Name types_[GraphResultTypeCount];
};

// 결과에서 입력 쪽으로 걸으며 쓰이는 노드를 표시한다.
class UsedNodeWalk final {
public:
    UsedNodeWalk(const nodegraph::GraphReadView& view, const material::MaterialNodeCatalog& catalog,
                 Allocator& allocator) noexcept
        : view_(view), graphs_(view.Document().graphs.View()), catalog_(catalog),
          allocator_(allocator), starts_(allocator), uses_(allocator), pending_(allocator),
          usage_(FindTypeName(view.Registry().Names(), RerouteUsageTypeName)),
          results_(view.Registry().Names()) {
    }

    Result<void> Run() noexcept {
        usize count = 0;
        for (const nodegraph::Graph& graph : graphs_) {
            if (auto pushed = starts_.TryPushBack(count); !pushed) {
                return pushed;
            }

            count += graph.nodes.Size();
        }

        if (auto sized = uses_.TryResize(count); !sized) {
            return sized;
        }

        for (usize graph = 0; graph < graphs_.Size(); ++graph) {
            for (usize node = 0; node < graphs_[graph].nodes.Size(); ++node) {
                if (!IsRoot(graphs_[graph].nodes[node].type)) {
                    continue;
                }

                if (auto reached = Reach({graph, node}); !reached) {
                    return reached;
                }
            }
        }

        while (!pending_.IsEmpty()) {
            const auto place = pending_.TryPopBack();
            const Result<void> visited =
                place ? Visit(place.Value()) : Result<void>::Failure(place.Error());
            if (!visited) {
                return Result<void>::Failure(visited.Error());
            }
        }

        return Result<void>::Success();
    }

    // 쓰이지 않는 노드를 지우는 명령을 더한다.
    Result<usize> Remove(nodegraph::GraphCommandList& out) const noexcept {
        using Out = Result<usize>;
        const nodegraph::NodeTypeRegistry& registry = view_.Registry();
        usize removed = 0;
        Array<Guid> doomed(allocator_);
        for (usize graph = 0; graph < graphs_.Size(); ++graph) {
            // 접은 노드가 지워지면 그 안도 함께 지워진다.
            NodePlace owner;
            if (IsInner(graph) && (!FindOwner(graph, owner) || UseOf(owner) == NodeUse::Unused)) {
                continue;
            }

            doomed.Clear();
            for (usize node = 0; node < graphs_[graph].nodes.Size(); ++node) {
                const nodegraph::GraphNode& candidate = graphs_[graph].nodes[node];
                if (UseOf({graph, node}) != NodeUse::Unused ||
                    registry.IsBoundary(candidate.type)) {
                    continue;
                }

                if (auto pushed = doomed.TryPushBack(candidate.id); !pushed) {
                    return Out::Failure(pushed.Error());
                }
            }

            if (doomed.IsEmpty()) {
                continue;
            }

            if (auto added = out.RemoveNodes(graphs_[graph].id, doomed.View()); !added) {
                return Out::Failure(added.Error());
            }

            removed += doomed.Size();
        }

        return Out::Success(removed);
    }

private:
    bool IsRoot(Name type) const noexcept {
        if (results_.Contains(type)) {
            return true;
        }

        if (view_.Registry().IsCommonType(type)) {
            return false;
        }

        const material::MaterialNodeDefinition* definition = catalog_.Find(type);
        return definition == nullptr || material::IsMaterialCustomOutputNode(definition->type);
    }

    bool IsInner(usize graph) const noexcept {
        return graphs_[graph].role == nodegraph::GraphRole::Collapsed;
    }

    NodeUse UseOf(const NodePlace& place) const noexcept {
        return uses_[starts_[place.graph] + place.node];
    }

    bool FindIn(usize graph, Guid id, NodePlace& out) const noexcept {
        const nodegraph::GraphNode* node = view_.FindNode(graphs_[graph], id);
        if (node == nullptr) {
            return false;
        }

        out = {graph, static_cast<usize>(node - graphs_[graph].nodes.View().Data())};
        return true;
    }

    // 접은 그래프 graph를 가진 노드다.
    bool FindOwner(usize graph, NodePlace& out) const noexcept {
        for (usize parent = 0; parent < graphs_.Size(); ++parent) {
            if (parent != graph && FindIn(parent, graphs_[graph].ownerNode, out)) {
                return true;
            }
        }

        return false;
    }

    Result<void> Reach(const NodePlace& place) noexcept {
        NodeUse& use = uses_[starts_[place.graph] + place.node];
        if (use == NodeUse::Used) {
            return Result<void>::Success();
        }

        use = NodeUse::Used;
        KeepOwners(place.graph);
        return pending_.TryPushBack(place);
    }

    // graph를 가진 접은 노드를 바깥까지 남긴다.
    void KeepOwners(usize graph) noexcept {
        NodePlace owner;
        // 이미 남기기로 했으면 그 바깥도 남겨 두었다.
        while (IsInner(graph) && FindOwner(graph, owner) && UseOf(owner) == NodeUse::Unused) {
            uses_[starts_[owner.graph] + owner.node] = NodeUse::Kept;
            graph = owner.graph;
        }
    }

    // place의 입력에 이어진 노드로 간다.
    Result<void> ReachInputs(const NodePlace& place) noexcept {
        const nodegraph::Graph& graph = graphs_[place.graph];
        for (const nodegraph::GraphEdge& edge :
             view_.EdgesInto(graph, graph.nodes[place.node].id)) {
            NodePlace from;
            if (!FindIn(place.graph, edge.fromNode, from)) {
                continue;
            }

            if (auto reached = Reach(from); !reached) {
                return reached;
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReachDeclaration(const nodegraph::GraphNode& usage) noexcept {
        auto reader = nodegraph::NodePropertyReader::Open(
            allocator_, usage.properties.bytes.View(),
            GeneratedType<material::NamedRerouteUsageProperties>::Schema());
        auto declaration = reader ? reader.Value().ReadGuid(RerouteDeclarationField, Guid{})
                                  : Result<Guid>::Failure(reader.Error());
        if (!declaration) {
            return Result<void>::Failure(declaration.Error());
        }

        for (usize graph = 0; graph < graphs_.Size(); ++graph) {
            NodePlace found;
            if (FindIn(graph, declaration.Value(), found)) {
                return Reach(found);
            }
        }

        return Result<void>::Success();
    }

    // 접은 노드의 출력은 안쪽 Graph.Output에서 온다.
    Result<void> ReachInner(Guid owner) noexcept {
        for (usize graph = 0; graph < graphs_.Size(); ++graph) {
            if (!IsInner(graph) || !(graphs_[graph].ownerNode == owner)) {
                continue;
            }

            for (usize node = 0; node < graphs_[graph].nodes.Size(); ++node) {
                if (!view_.Registry().IsGraphOutput(graphs_[graph].nodes[node].type)) {
                    continue;
                }

                if (auto reached = Reach({graph, node}); !reached) {
                    return reached;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Visit(const NodePlace& place) noexcept {
        const nodegraph::GraphNode& node = graphs_[place.graph].nodes[place.node];
        const nodegraph::NodeTypeRegistry& registry = view_.Registry();
        if (registry.IsCollapsed(node.type)) {
            // 바깥 입력은 안쪽 Graph.Input에 닿을 때 간다.
            return ReachInner(node.id);
        }

        if (registry.IsGraphInput(node.type)) {
            NodePlace owner;
            return FindOwner(place.graph, owner) ? ReachInputs(owner) : Result<void>::Success();
        }

        if (IsSameType(node.type, usage_)) {
            if (auto reached = ReachDeclaration(node); !reached) {
                return reached;
            }
        }

        return ReachInputs(place);
    }

    const nodegraph::GraphReadView& view_;
    Span<const nodegraph::Graph> graphs_;
    const material::MaterialNodeCatalog& catalog_;
    Allocator& allocator_;
    // 그래프마다 첫 노드의 uses_ 자리다.
    Array<usize> starts_;
    Array<NodeUse> uses_;
    Array<NodePlace> pending_;
    Name usage_;
    GraphResultTypes results_;
};

} // namespace

bool HasMaterialGraphResult(const nodegraph::GraphReadView& view) noexcept {
    const GraphResultTypes results(view.Registry().Names());
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (results.Contains(node.type)) {
                return true;
            }
        }
    }

    return false;
}

Result<usize> BuildMaterialCleanUp(const nodegraph::GraphReadView& view,
                                   const material::MaterialNodeCatalog& catalog,
                                   Allocator& allocator,
                                   nodegraph::GraphCommandList& out) noexcept {
    if (!HasMaterialGraphResult(view)) {
        return Result<usize>::Success(0);
    }

    UsedNodeWalk walk(view, catalog, allocator);
    if (auto walked = walk.Run(); !walked) {
        return Result<usize>::Failure(walked.Error());
    }

    return walk.Remove(out);
}

} // namespace rocks::editor
