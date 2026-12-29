#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLivePlan.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodePin.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationPinType.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Move.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace animation_graph_live_plan {

using nodegraph::Graph;
using nodegraph::GraphEdge;
using nodegraph::GraphNode;
using nodegraph::GraphReadView;

// 자세를 내는 종류다.
bool IsPoseSource(AnimationNodeKind kind) noexcept {
    switch (kind) {
    case AnimationNodeKind::Pose:
    case AnimationNodeKind::SavePose:
    case AnimationNodeKind::UsePose:
    case AnimationNodeKind::StateMachine:
    case AnimationNodeKind::InputPose:
    case AnimationNodeKind::CallGraph:
    case AnimationNodeKind::TransitionSource:
    case AnimationNodeKind::TransitionTarget:
        return true;
    default:
        return false;
    }
}

// 가장 큰 입력을 글로 말하는 노드다.
bool ShowsTopInput(StringView key) noexcept {
    return key == AnimationMultiBlendNodeKey || key == AnimationSelectByBoolNodeKey ||
           key == AnimationSelectByIntNodeKey || key == AnimationSelectByNameNodeKey;
}

const GraphEdge* FindInto(const GraphReadView& view, const Graph& graph, Guid node,
                          Name pin) noexcept {
    for (const GraphEdge& edge : view.EdgesInto(graph, node)) {
        if (edge.toPin == pin) {
            return &edge;
        }
    }

    return nullptr;
}

} // namespace animation_graph_live_plan

AnimationGraphLivePlan::AnimationGraphLivePlan(Allocator& allocator) noexcept
    : allocator_(allocator), nodes_(allocator), byId_(allocator), sources_(allocator),
      names_(allocator), machines_(allocator), states_(allocator), transitions_(allocator) {
}

void AnimationGraphLivePlan::Clear() noexcept {
    nodes_.Clear();
    byId_.Clear();
    sources_.Clear();
    names_.Clear();
    machines_.Clear();
    states_.Clear();
    transitions_.Clear();
}

Result<void> AnimationGraphLivePlan::Build(const nodegraph::GraphReadView& view,
                                           const AnimationGraphCatalog& catalog,
                                           const AnimationGraphSourceMap& map) noexcept {
    Clear();
    Work work(allocator_, view, catalog);
    Result<void> filled = Fill(work, map);
    if (!filled) {
        Clear();
    }

    return filled;
}

Result<void> AnimationGraphLivePlan::Fill(Work& work, const AnimationGraphSourceMap& map) noexcept {
    if (auto collected = CollectGraphs(work); !collected) {
        return collected;
    }

    if (auto added = AddProgram(map); !added) {
        return added;
    }

    const Span<const nodegraph::Graph> graphs = work.view.Document().graphs.View();
    for (const nodegraph::Graph& graph : graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (auto added = AddDocumentNode(work, graph, node); !added) {
                return added;
            }
        }
    }

    // 접은 그래프의 안팎을 모두 안 뒤다.
    for (const nodegraph::Graph& graph : graphs) {
        if (auto added = AddSources(work, graph); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphLivePlan::CollectGraphs(Work& work) noexcept {
    for (const nodegraph::Graph& graph : work.view.Document().graphs) {
        work.nodeCount += graph.nodes.Size();
        if (graph.role != nodegraph::GraphRole::Collapsed) {
            continue;
        }

        const auto index = static_cast<uint32>(work.collapsed.Size());
        if (auto added = work.collapsed.TryPushBack(
                Collapsed{.inside = &graph, .outside = nullptr, .output = {}});
            !added) {
            return added;
        }

        if (auto added = work.byOwner.Insert(Guid(graph.ownerNode), uint32(index)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<uint32> AnimationGraphLivePlan::AddNode(Guid id, NodeKind kind, uint32 index) noexcept {
    if (const uint32* const found = byId_.Find(id)) {
        return Result<uint32>::Success(*found);
    }

    const auto added = static_cast<uint32>(nodes_.Size());
    if (auto pushed = nodes_.TryPushBack(Node{.id = id, .kind = kind, .index = index}); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    if (auto inserted = byId_.Insert(Guid(id), uint32(added)); !inserted) {
        return Result<uint32>::Failure(inserted.Error());
    }

    return Result<uint32>::Success(added);
}

Result<void> AnimationGraphLivePlan::AddProgram(const AnimationGraphSourceMap& map) noexcept {
    for (usize index = 0; index < map.poses.Size(); ++index) {
        const auto added =
            AddNode(map.poses[index].node, NodeKind::Pose, static_cast<uint32>(index));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (usize machine = 0; machine < map.machines.Size(); ++machine) {
        const AnimationSourceMachine& source = map.machines[machine];
        const auto index = static_cast<uint32>(machine);
        // 분기점인지는 문서의 종류를 보고 안다.
        for (const AnimationSourceNode& state :
             map.states.View().Slice(source.firstState, source.stateCount)) {
            const auto added = AddNode(state.node, NodeKind::State, index);
            const auto listed =
                added ? states_.TryPushBack(added.Value()) : Result<void>::Failure(added.Error());
            if (!listed) {
                return Result<void>::Failure(listed.Error());
            }
        }

        for (const AnimationSourceNode& transition :
             map.transitions.View().Slice(source.firstTransition, source.transitionCount)) {
            const auto added = AddNode(transition.node, NodeKind::Transition, index);
            const auto listed = added ? transitions_.TryPushBack(added.Value())
                                      : Result<void>::Failure(added.Error());
            if (!listed) {
                return Result<void>::Failure(listed.Error());
            }
        }
    }

    return machines_.TryAppend(map.machines.View());
}

Result<void> AnimationGraphLivePlan::AddDocumentNode(Work& work, const nodegraph::Graph& graph,
                                                     const nodegraph::GraphNode& node) noexcept {
    using namespace animation_graph_live_plan;
    const nodegraph::NodeTypeRegistry& registry = work.view.Registry();
    if (registry.IsReroute(node.type) || registry.IsBoundary(node.type) ||
        registry.IsCollapsed(node.type)) {
        const auto added = AddNode(node.id, NodeKind::Relay, 0);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (registry.IsCollapsed(node.type)) {
            if (const uint32* const owned = work.byOwner.Find(node.id)) {
                work.collapsed[*owned].outside = &graph;
            }
        } else if (registry.IsGraphOutput(node.type)) {
            if (const uint32* const owned = work.byOwner.Find(graph.ownerNode)) {
                work.collapsed[*owned].output = node.id;
            }
        }

        return Result<void>::Success();
    }

    const AnimationNodeType* const type = work.catalog.Find(node.type);
    if (type == nullptr) {
        return Result<void>::Success();
    }

    if (type->kind == AnimationNodeKind::Output) {
        // 프로그램에도 있지만 화면에는 들어오는 선의 값을 보인다.
        const auto added = AddNode(node.id, NodeKind::Result, 0);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        nodes_[added.Value()].kind = NodeKind::Result;
        return Result<void>::Success();
    }

    const uint32 found = Find(node.id);
    if (found == NoIndex) {
        return Result<void>::Success();
    }

    if (type->kind == AnimationNodeKind::StateJunction) {
        nodes_[found].kind = NodeKind::Junction;
        return Result<void>::Success();
    }

    return nodes_[found].kind == NodeKind::Pose && ShowsTopInput(type->key)
               ? AddInputNames(nodes_[found], node, work)
               : Result<void>::Success();
}

Result<void> AnimationGraphLivePlan::AddInputNames(Node& entry, const nodegraph::GraphNode& node,
                                                   Work& work) noexcept {
    AnimationNodePinList pins(allocator_);
    const Result<void> collected = CollectAnimationNodePins(
        *work.catalog.Find(node.type), node.properties.bytes.View(), allocator_, pins);
    if (!collected) {
        // 읽을 수 없는 속성은 검사가 알린다. 여기서는 이름 없이 둔다.
        return collected.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    }

    entry.firstName = static_cast<uint32>(names_.Size());
    for (const AnimationNodePin& pin : pins.View()) {
        if (!pin.input || pin.type != AnimationPinType::Pose) {
            continue;
        }

        String name(allocator_);
        if (auto copied = name.TryAssign(pin.displayName.IsEmpty() ? pin.key : pin.displayName);
            !copied) {
            return Result<void>::Failure(copied.Error());
        }

        if (auto added = names_.TryPushBack(Move(name)); !added) {
            return Result<void>::Failure(added.Error());
        }

        ++entry.nameCount;
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphLivePlan::AddSources(const Work& work,
                                                const nodegraph::Graph& graph) noexcept {
    const nodegraph::NodeTypeRegistry& registry = work.view.Registry();
    // 출구는 들어오는 선, 나머지는 나가는 선이 지나는 자세다.
    const auto takesIncoming = [&](uint32 node) noexcept {
        if (node == NoIndex) {
            return false;
        }

        if (nodes_[node].kind == NodeKind::Result) {
            return true;
        }

        const nodegraph::GraphNode* const found = nodes_[node].kind == NodeKind::Relay
                                                      ? work.view.FindNode(graph, nodes_[node].id)
                                                      : nullptr;
        return found != nullptr && registry.IsGraphOutput(found->type);
    };
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        const uint32 from = Find(edge.fromNode);
        if (from != NoIndex && nodes_[from].kind == NodeKind::Relay) {
            if (auto added = AddSource(from, edge.fromPin, work, graph, edge); !added) {
                return added;
            }
        }

        const uint32 to = Find(edge.toNode);
        if (takesIncoming(to)) {
            if (auto added = AddSource(to, edge.toPin, work, graph, edge); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphLivePlan::AddSource(uint32 node, Name pin, const Work& work,
                                               const nodegraph::Graph& graph,
                                               const nodegraph::GraphEdge& edge) noexcept {
    if (FindSource(node, pin) != nullptr) {
        return Result<void>::Success();
    }

    const Optional<uint32> traced = Trace(work, graph, edge);
    if (!traced) {
        return Result<void>::Success();
    }

    const auto added = static_cast<uint32>(sources_.Size());
    if (auto pushed = sources_.TryPushBack(
            Source{.pin = pin, .node = *traced, .next = nodes_[node].firstSource});
        !pushed) {
        return pushed;
    }

    nodes_[node].firstSource = added;
    return Result<void>::Success();
}

Optional<uint32> AnimationGraphLivePlan::Trace(const Work& work, const nodegraph::Graph& graph,
                                               const nodegraph::GraphEdge& edge) const noexcept {
    using namespace animation_graph_live_plan;
    const nodegraph::NodeTypeRegistry& registry = work.view.Registry();
    const Graph* inside = &graph;
    const GraphEdge* shown = &edge;
    // 고리가 없으면 한 노드를 두 번 지나지 않는다.
    for (usize step = 0; step <= work.nodeCount; ++step) {
        const GraphNode* const node = work.view.FindNode(*inside, shown->fromNode);
        if (node == nullptr) {
            return {};
        }

        const Name pin = shown->fromPin;
        if (registry.IsReroute(node->type)) {
            const Span<const GraphEdge> into = work.view.EdgesInto(*inside, node->id);
            shown = into.IsEmpty() ? nullptr : &into[0];
        } else if (registry.IsCollapsed(node->type)) {
            const uint32* const owned = work.byOwner.Find(node->id);
            inside = owned != nullptr ? work.collapsed[*owned].inside : nullptr;
            shown = inside != nullptr
                        ? FindInto(work.view, *inside, work.collapsed[*owned].output, pin)
                        : nullptr;
        } else if (registry.IsGraphInput(node->type)) {
            const Guid owner = inside->ownerNode;
            const uint32* const owned = work.byOwner.Find(owner);
            inside = owned != nullptr ? work.collapsed[*owned].outside : nullptr;
            shown = inside != nullptr ? FindInto(work.view, *inside, owner, pin) : nullptr;
        } else {
            const AnimationNodeType* const type = work.catalog.Find(node->type);
            if (type != nullptr && !IsPoseSource(type->kind)) {
                return {};
            }

            const uint32 found = Find(node->id);
            const bool isKnown = found != NoIndex && nodes_[found].kind == NodeKind::Pose;
            return Optional<uint32>(isKnown ? found : NoIndex);
        }

        if (shown == nullptr) {
            return {};
        }
    }

    return Optional<uint32>(NoIndex);
}

uint32 AnimationGraphLivePlan::Find(Guid id) const noexcept {
    const uint32* const found = byId_.Find(id);
    return found != nullptr ? *found : NoIndex;
}

const AnimationGraphLivePlan::Source* AnimationGraphLivePlan::FindSource(uint32 node,
                                                                         Name pin) const noexcept {
    for (uint32 index = nodes_[node].firstSource; index != NoIndex; index = sources_[index].next) {
        if (sources_[index].pin == pin) {
            return &sources_[index];
        }
    }

    return nullptr;
}

uint32 AnimationGraphLivePlan::FindState(uint32 machine, uint32 state) const noexcept {
    return machine < machines_.Size() && state < machines_[machine].stateCount
               ? states_[machines_[machine].firstState + state]
               : NoIndex;
}

uint32 AnimationGraphLivePlan::FindTransition(uint32 machine, uint32 transition) const noexcept {
    return machine < machines_.Size() && transition < machines_[machine].transitionCount
               ? transitions_[machines_[machine].firstTransition + transition]
               : NoIndex;
}

StringView AnimationGraphLivePlan::InputName(uint32 node, uint32 index) const noexcept {
    return index < nodes_[node].nameCount ? names_[nodes_[node].firstName + index].View()
                                          : StringView();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
