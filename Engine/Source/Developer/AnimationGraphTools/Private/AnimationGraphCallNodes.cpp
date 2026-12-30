#include "AnimationCallPins.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCallNodes.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/Name.h>
#include <Core/Move.h>
#include <NodeGraph/GraphMigration.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

namespace animation_graph_call_nodes {

bool CallNodeLess(const AnimationGraphCallNode& left,
                  const AnimationGraphCallNode& right) noexcept {
    const int32 order = nodegraph::CompareNameText(left.name.View(), right.name.View());
    return order != 0 ? order < 0 : nodegraph::CompareGuid(left.place.node, right.place.node) < 0;
}

// 오류: 속성을 읽을 수 없음, 이름과 할당의 오류.
Result<void> ReadCallNode(const nodegraph::GraphNode& node, const AnimationNodeType& type,
                          NamePool& names, Allocator& allocator,
                          AnimationGraphCallNode& out) noexcept {
    const auto name = ReadAnimationNodeName(node, type, allocator);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (auto copied = out.name.TryAssign(name.Value()); !copied) {
        return copied;
    }

    auto reader = OpenAnimationNodeProperties(type, node.properties.bytes.View(), allocator);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    const auto graph = reader.Value().ReadGuid("graph", Guid{});
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    out.graph = AssetId{graph.Value()};
    Array<AnimationCallValue> parameters(allocator);
    if (auto read = ReadAnimationCallParameters(reader.Value(), names, parameters); !read) {
        return read;
    }

    for (const AnimationCallValue& parameter : parameters) {
        if (auto added = out.pins.TryPushBack(parameter.name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 그래프의 결과가 쓰는 노드를 찾는다. 규칙은 컴파일러의 것이다(AnimationGraphCompileGather.cpp,
// AnimationGraphCompileMachines.cpp). 읽을 수 없는 노드에서는 더 가지 않는다. 컴파일이 진단한다.
class UsedNodeFinder {
public:
    UsedNodeFinder(const nodegraph::GraphDocument& document, const AnimationGraphCatalog& catalog,
                   Allocator& allocator) noexcept
        : document_(document), catalog_(catalog), allocator_(allocator), nodes_(allocator),
          edges_(allocator), graphs_(allocator), indexOf_(allocator), open_(allocator) {
    }

    // 오류: 할당 실패.
    Result<void> Find() noexcept {
        if (auto listed = List(); !listed) {
            return listed;
        }

        for (uint32 graph = 0; graph < document_.graphs.Size(); ++graph) {
            if (document_.graphs[graph].id == document_.mainGraph) {
                if (auto used = UseResult(graph); !used) {
                    return used;
                }
            }
        }

        for (usize at = 0; at < open_.Size(); ++at) {
            if (auto visited = Visit(open_[at]); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

    bool IsUsed(Guid node) const noexcept {
        const uint32* const index = indexOf_.Find(node);
        return index != nullptr && nodes_[*index].isUsed;
    }

private:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    struct Item {
        const nodegraph::GraphNode* node = nullptr;
        const AnimationNodeType* type = nullptr;
        // 이 노드로 들어오는 첫 간선과, 이 노드가 주인인 첫 그래프다.
        uint32 firstEdge = None;
        uint32 firstGraph = None;
        // 이 노드에서 나가는 간선의 끝이다. 전이는 나가는 간선이 하나다.
        uint32 target = None;
        bool isUsed = false;
    };

    // 다음 것으로 이어지는 목록의 한 칸이다. target은 간선이면 앞의 노드, 그래프면 그 번호다.
    struct Link {
        uint32 target = 0;
        uint32 next = None;
    };

    Result<void> List() noexcept {
        for (const nodegraph::Graph& graph : document_.graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                const uint32 index = static_cast<uint32>(nodes_.Size());
                if (auto added = indexOf_.FindOrAdd(node.id, index); !added) {
                    return Result<void>::Failure(added.Error());
                }

                if (auto added =
                        nodes_.TryPushBack(Item{.node = &node, .type = catalog_.Find(node.type)});
                    !added) {
                    return added;
                }
            }
        }

        for (uint32 index = 0; index < document_.graphs.Size(); ++index) {
            const nodegraph::Graph& graph = document_.graphs[index];
            for (const nodegraph::GraphEdge& edge : graph.edges) {
                const uint32* const from = indexOf_.Find(edge.fromNode);
                const uint32* const to = indexOf_.Find(edge.toNode);
                if (from == nullptr || to == nullptr) {
                    continue;
                }

                nodes_[*from].target = *to;
                if (auto added = AddLink(edges_, *from, nodes_[*to].firstEdge); !added) {
                    return added;
                }
            }

            const uint32* const owner = indexOf_.Find(graph.ownerNode);
            if (owner == nullptr || graph.id == document_.mainGraph) {
                continue;
            }

            if (auto added = AddLink(graphs_, index, nodes_[*owner].firstGraph); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    static Result<void> AddLink(Array<Link>& links, uint32 target, uint32& first) noexcept {
        const uint32 index = static_cast<uint32>(links.Size());
        if (auto added = links.TryPushBack(Link{.target = target, .next = first}); !added) {
            return added;
        }

        first = index;
        return Result<void>::Success();
    }

    Result<void> Use(uint32 index) noexcept {
        if (nodes_[index].isUsed) {
            return Result<void>::Success();
        }

        nodes_[index].isUsed = true;
        return open_.TryPushBack(index);
    }

    Result<void> UseResult(uint32 graph) noexcept {
        return UseNodes(graph, [](AnimationNodeKind kind) noexcept {
            return kind == AnimationNodeKind::Output || kind == AnimationNodeKind::ConditionOutput;
        });
    }

    template <typename Filter>
    Result<void> UseNodes(uint32 graph, Filter&& filter) noexcept {
        for (const nodegraph::GraphNode& node : document_.graphs[graph].nodes) {
            const uint32 index = *indexOf_.Find(node.id);
            if (nodes_[index].type == nullptr || !filter(nodes_[index].type->kind)) {
                continue;
            }

            if (auto used = Use(index); !used) {
                return used;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Visit(uint32 index) noexcept {
        const Item item = nodes_[index];
        for (uint32 edge = item.firstEdge; edge != None; edge = edges_[edge].next) {
            if (auto used = Use(edges_[edge].target); !used) {
                return used;
            }
        }

        // 재경유 같은 공용 노드는 type이 없고 선만 잇는다.
        if (item.type == nullptr) {
            return Result<void>::Success();
        }

        if (item.type->kind == AnimationNodeKind::UsePose) {
            return UseSavedPose(item);
        }

        for (uint32 link = item.firstGraph; link != None; link = graphs_[link].next) {
            if (auto used = UseGraph(item, graphs_[link].target); !used) {
                return used;
            }
        }

        return Result<void>::Success();
    }

    Result<void> UseGraph(const Item& owner, uint32 graph) noexcept {
        switch (owner.type->kind) {
        case AnimationNodeKind::StateMachine:
            // 컴파일은 입구에서 닿지 않는 상태도 넣는다.
            return UseNodes(graph, [](AnimationNodeKind) noexcept { return true; });
        case AnimationNodeKind::StateTransition: {
            const auto isUsed = UsesTransitionGraph(owner, document_.graphs[graph].domainRole);
            if (!isUsed) {
                return Result<void>::Failure(isUsed.Error());
            }

            return isUsed.Value() ? UseResult(graph) : Result<void>::Success();
        }
        default:
            return UseResult(graph);
        }
    }

    // 끈 전이는 하위 그래프까지 없는 것으로 본다. 전이 그래프는 그것으로 섞을 때만 쓰인다.
    Result<bool> UsesTransitionGraph(const Item& transition, uint32 role) const noexcept {
        auto reader = OpenAnimationNodeProperties(
            *transition.type, transition.node->properties.bytes.View(), allocator_);
        if (!reader) {
            return Unread(reader.Error());
        }

        const AnimationStateTransitionProperties defaults;
        const auto isDisabled = reader.Value().ReadBool("disabled", defaults.disabled);
        const auto mode = reader.Value().ReadInteger("mode", static_cast<int64>(defaults.mode));
        if (!isDisabled || !mode) {
            return Unread(!isDisabled ? isDisabled.Error() : mode.Error());
        }

        if (isDisabled.Value() || role != static_cast<uint32>(AnimationGraphRole::Transition)) {
            return Result<bool>::Success(!isDisabled.Value());
        }

        return mode.Value() == static_cast<int64>(AnimationTransitionMode::Custom)
                   ? BlendsInto(transition.target)
                   : Result<bool>::Success(false);
    }

    // target으로 가는 전이가 섞는지다. 분기점으로 가는 전이는 섞지 않는다. 별칭이 끝이면 그것이
    // 가리키는 하나를 본다. 여럿을 가리키면 컴파일이 진단한다.
    Result<bool> BlendsInto(uint32 target) const noexcept {
        if (target == None || nodes_[target].type == nullptr) {
            return Result<bool>::Success(false);
        }

        const Item& end = nodes_[target];
        if (end.type->kind != AnimationNodeKind::StateAlias) {
            return Result<bool>::Success(end.type->kind != AnimationNodeKind::StateJunction);
        }

        auto reader =
            OpenAnimationNodeProperties(*end.type, end.node->properties.bytes.View(), allocator_);
        if (!reader) {
            return Unread(reader.Error());
        }

        Array<Guid> states(allocator_);
        if (auto read = reader.Value().ReadGuidArray("states", states); !read) {
            return Unread(read.Error());
        }

        for (const Guid& state : states) {
            const uint32* const index = indexOf_.Find(state);
            const AnimationNodeType* const type = index != nullptr ? nodes_[*index].type : nullptr;
            if (type != nullptr && type->kind == AnimationNodeKind::StateJunction) {
                return Result<bool>::Success(false);
            }
        }

        return Result<bool>::Success(true);
    }

    static Result<bool> Unread(ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<bool>::Failure(error)
                                               : Result<bool>::Success(false);
    }

    Result<void> UseSavedPose(const Item& reader) noexcept {
        const auto wanted = ReadAnimationNodeName(*reader.node, *reader.type, allocator_);
        if (!wanted) {
            return wanted.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(wanted.Error())
                                                            : Result<void>::Success();
        }

        for (uint32 index = 0; index < nodes_.Size(); ++index) {
            const Item& saved = nodes_[index];
            if (saved.type == nullptr || saved.type->kind != AnimationNodeKind::SavePose) {
                continue;
            }

            const auto name = ReadAnimationNodeName(*saved.node, *saved.type, allocator_);
            if (!name && name.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(name.Error());
            }

            if (name && !name.Value().IsEmpty() && NameTextEquals(name.Value(), wanted.Value())) {
                return Use(index);
            }
        }

        return Result<void>::Success();
    }

    const nodegraph::GraphDocument& document_;
    const AnimationGraphCatalog& catalog_;
    Allocator& allocator_;
    Array<Item> nodes_;
    Array<Link> edges_;
    Array<Link> graphs_;
    HashMap<Guid, uint32> indexOf_;
    // 쓰는 것으로 찾은 노드다. 앞에서부터 본다.
    Array<uint32> open_;
};

} // namespace animation_graph_call_nodes

Result<void> CollectAnimationCallNodes(const nodegraph::GraphDocument& document,
                                       const AnimationDocumentNodeRegistry& nodes,
                                       Allocator& allocator,
                                       Array<AnimationGraphCallNode>& out) noexcept {
    using namespace animation_graph_call_nodes;
    out.Clear();
    nodegraph::GraphDocument migrated(allocator);
    const auto current = nodegraph::MigratedGraphDocument(document, nodes.Registry(), migrated);
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    UsedNodeFinder finder(*current.Value(), nodes.Catalog(), allocator);
    if (auto found = finder.Find(); !found) {
        return found;
    }

    for (const nodegraph::Graph& graph : current.Value()->graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const AnimationNodeType* const type = nodes.Catalog().Find(node.type);
            if (type == nullptr || type->kind != AnimationNodeKind::CallGraph) {
                continue;
            }

            AnimationGraphCallNode call(allocator);
            call.place = AnimationGraphMemberNode{graph.id, node.id};
            call.isUsed = finder.IsUsed(node.id);
            call.isLayer = type->key == AnimationLayerNodeKey;
            Result<void> added = ReadCallNode(node, *type, nodes.Names(), allocator, call);
            if (!added && added.Error() != ErrorCode::OutOfMemory) {
                continue;
            }

            added = added ? out.TryPushBack(Move(call)) : Move(added);
            if (!added) {
                out.Clear();
                return added;
            }
        }
    }

    algo::Sort(out.View(), &CallNodeLess);
    return Result<void>::Success();
}

} // namespace rocks
