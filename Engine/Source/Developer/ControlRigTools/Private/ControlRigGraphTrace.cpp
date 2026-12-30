#include "ControlRigGraphTrace.h"

#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

ControlRigGraphTrace::ControlRigGraphTrace(const nodegraph::GraphReadView& view,
                                           const nodegraph::Graph& scope,
                                           Allocator& scratch) noexcept
    : view_(view), scope_(scope), edges_(scratch) {
    // 이름이 없으면 재경유도 없다.
    const NamePool& names = view.Registry().Names();
    auto input = names.TryFind(nodegraph::ReroutePinIn);
    auto output = names.TryFind(nodegraph::ReroutePinOut);
    rerouteIn_ = input ? input.Value() : Name();
    rerouteOut_ = output ? output.Value() : Name();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        maxSteps_ += graph.nodes.Size() + graph.edges.Size();
    }
}

bool ControlRigGraphTrace::IsBoundary(const ControlRigGraphPin& pin) const noexcept {
    return pin.graph == &scope_ && !pin.IsNone() && view_.Registry().IsBoundary(pin.node->type);
}

const nodegraph::Graph*
ControlRigGraphTrace::ChildOf(const nodegraph::GraphNode& owner) const noexcept {
    for (const nodegraph::Graph& graph : view_.Document().graphs) {
        if (graph.role == nodegraph::GraphRole::Collapsed && graph.ownerNode == owner.id) {
            return &graph;
        }
    }

    return nullptr;
}

const nodegraph::GraphNode*
ControlRigGraphTrace::InputOf(const nodegraph::Graph& graph) const noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (view_.Registry().IsGraphInput(node.type)) {
            return &node;
        }
    }

    return nullptr;
}

const nodegraph::GraphNode*
ControlRigGraphTrace::OutputOf(const nodegraph::Graph& graph) const noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (view_.Registry().IsGraphOutput(node.type)) {
            return &node;
        }
    }

    return nullptr;
}

ControlRigGraphPin ControlRigGraphTrace::OwnerPin(const nodegraph::Graph& graph,
                                                  Name pin) const noexcept {
    const nodegraph::Graph* const parent = nodegraph::FindOwnerGraph(view_.Document(), graph);
    const nodegraph::GraphNode* const owner =
        parent != nullptr ? view_.FindNode(*parent, graph.ownerNode) : nullptr;
    return owner != nullptr ? ControlRigGraphPin{parent, owner, pin} : ControlRigGraphPin();
}

ControlRigGraphPin ControlRigGraphTrace::Pass(const ControlRigGraphPin& to,
                                              bool& isEnd) const noexcept {
    const nodegraph::NodeTypeRegistry& registry = view_.Registry();
    isEnd = false;
    if (registry.IsReroute(to.node->type)) {
        return {to.graph, to.node, rerouteOut_};
    }

    if (registry.IsCollapsed(to.node->type)) {
        const nodegraph::Graph* const child = ChildOf(*to.node);
        const nodegraph::GraphNode* const input = child != nullptr ? InputOf(*child) : nullptr;
        return input != nullptr ? ControlRigGraphPin{child, input, to.pin} : ControlRigGraphPin();
    }

    if (registry.IsGraphOutput(to.node->type) && to.graph != &scope_) {
        return OwnerPin(*to.graph, to.pin);
    }

    isEnd = true;
    return {};
}

Result<void> ControlRigGraphTrace::TargetsOf(const ControlRigGraphPin& from,
                                             Array<ControlRigGraphPin>& out,
                                             Array<ControlRigGraphPin>* passed) noexcept {
    Array<ControlRigGraphPin> open(edges_.GetAllocator());
    if (auto added = open.TryPushBack(from); !added) {
        return added;
    }

    for (usize index = 0; index < open.Size() && index < maxSteps_; ++index) {
        const ControlRigGraphPin current = open[index];
        if (auto collected =
                view_.CollectEdgesFrom(*current.graph, current.node->id, current.pin, edges_);
            !collected) {
            return collected;
        }

        for (const nodegraph::GraphEdge& edge : edges_) {
            const ControlRigGraphPin to{current.graph, view_.FindNode(*current.graph, edge.toNode),
                                        edge.toPin};
            if (to.IsNone()) {
                continue;
            }

            bool isEnd = false;
            const ControlRigGraphPin next = Pass(to, isEnd);
            if (isEnd) {
                if (auto added = out.TryPushBack(to); !added) {
                    return added;
                }

                continue;
            }

            if (passed != nullptr && !view_.Registry().IsReroute(to.node->type)) {
                if (auto added = passed->TryPushBack(to); !added) {
                    return added;
                }
            }

            if (next.IsNone()) {
                continue;
            }

            if (auto added = open.TryPushBack(next); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

ControlRigGraphPin ControlRigGraphTrace::SourceOf(const ControlRigGraphPin& to,
                                                  ControlRigGraphPin& last) const noexcept {
    const nodegraph::NodeTypeRegistry& registry = view_.Registry();
    last = to;
    for (usize step = 0; step < maxSteps_; ++step) {
        ControlRigGraphPin from;
        for (const nodegraph::GraphEdge& edge : view_.EdgesInto(*last.graph, last.node->id)) {
            if (edge.toPin == last.pin) {
                from = {last.graph, view_.FindNode(*last.graph, edge.fromNode), edge.fromPin};
                break;
            }
        }

        if (from.IsNone()) {
            return {};
        }

        ControlRigGraphPin next;
        if (registry.IsReroute(from.node->type)) {
            next = {from.graph, from.node, rerouteIn_};
        } else if (registry.IsCollapsed(from.node->type)) {
            const nodegraph::Graph* const child = ChildOf(*from.node);
            const nodegraph::GraphNode* const output =
                child != nullptr ? OutputOf(*child) : nullptr;
            next = output != nullptr ? ControlRigGraphPin{child, output, from.pin}
                                     : ControlRigGraphPin();
        } else if (registry.IsGraphInput(from.node->type) && from.graph != &scope_) {
            next = OwnerPin(*from.graph, from.pin);
        } else {
            return from;
        }

        if (next.IsNone()) {
            return {};
        }

        last = next;
    }

    return {};
}

Result<ControlRigGraphPin>
ControlRigGraphTrace::ExecutionInputOf(const ControlRigGraphPin& node) const noexcept {
    using Found = Result<ControlRigGraphPin>;
    nodegraph::PinList pins(edges_.GetAllocator());
    if (auto collected = view_.CollectPins(*node.graph, *node.node, pins); !collected) {
        return Found::Failure(collected.Error());
    }

    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.direction == nodegraph::PinDirection::Input &&
            pin.kind == nodegraph::PinKind::Flow) {
            return Found::Success(ControlRigGraphPin{node.graph, node.node, pin.key});
        }
    }

    return Found::Success(ControlRigGraphPin());
}

Result<ControlRigGraphPin> ControlRigGraphTrace::LineEnd(ControlRigGraphPin from) noexcept {
    using Ended = Result<ControlRigGraphPin>;
    nodegraph::PinList pins(edges_.GetAllocator());
    for (usize step = 0; step < maxSteps_; ++step) {
        if (auto collected = view_.CollectEdgesFrom(*from.graph, from.node->id, from.pin, edges_);
            !collected) {
            return Ended::Failure(collected.Error());
        }

        const nodegraph::GraphNode* const node =
            edges_.IsEmpty() ? nullptr : view_.FindNode(*from.graph, edges_[0].toNode);
        if (node == nullptr) {
            break;
        }

        const ControlRigGraphPin to{from.graph, node, edges_[0].toPin};
        bool isEnd = false;
        const ControlRigGraphPin next = Pass(to, isEnd);
        if (!isEnd) {
            if (next.IsNone()) {
                break;
            }

            from = next;
            continue;
        }

        if (IsBoundary(to)) {
            return Ended::Success(to);
        }

        pins.Clear();
        if (auto collected = view_.CollectPins(*to.graph, *to.node, pins); !collected) {
            return Ended::Failure(collected.Error());
        }

        from = {to.graph, to.node, Name()};
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            if (pin.direction == nodegraph::PinDirection::Output &&
                pin.kind == nodegraph::PinKind::Flow) {
                from.pin = pin.key;
            }
        }

        if (from.pin.IsNone()) {
            break;
        }
    }

    return Ended::Success(from);
}

} // namespace rocks
