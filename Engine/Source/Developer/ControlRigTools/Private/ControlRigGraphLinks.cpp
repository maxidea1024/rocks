#include "ControlRigGraphLinks.h"

#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

namespace {

// 재경유의 핀은 방향마다 하나라 이름을 비워 둔다. 비어 있으면 노드만 견준다.
bool IsSamePin(nodegraph::PinRef pin, nodegraph::PinRef wanted) noexcept {
    return pin.node == wanted.node && (wanted.pin.IsNone() || pin.pin == wanted.pin);
}

} // namespace

bool ControlRigGraphLinks::IsReroute(Guid node) const noexcept {
    const nodegraph::GraphNode* found = view_.FindNode(graph_, node);
    return found != nullptr && view_.Registry().IsReroute(found->type);
}

Optional<nodegraph::PinRef> ControlRigGraphLinks::SourceOf(nodegraph::PinRef to,
                                                           nodegraph::PinRef* last) const noexcept {
    // 재경유의 순환은 문서의 불변식이 막는다. 노드의 수로 한 번 더 막는다.
    for (usize step = 0; step <= graph_.nodes.Size(); ++step) {
        if (last != nullptr) {
            *last = to;
        }

        Optional<nodegraph::PinRef> from;
        if (pending_.HasValue() && IsSamePin(pending_->to, to)) {
            from = pending_->from;
        } else {
            for (const nodegraph::GraphEdge& edge : view_.EdgesInto(graph_, to.node)) {
                if (IsSamePin({edge.toNode, edge.toPin}, to)) {
                    from = nodegraph::PinRef{edge.fromNode, edge.fromPin};
                    break;
                }
            }
        }

        if (!from.HasValue() || !IsReroute(from->node)) {
            return from;
        }

        to = nodegraph::PinRef{from->node, Name()};
    }

    return Optional<nodegraph::PinRef>();
}

Result<void> ControlRigGraphLinks::TargetsOf(nodegraph::PinRef from, Array<nodegraph::PinRef>& out,
                                             bool& forked) noexcept {
    visited_.Clear();
    if (auto pushed = visited_.TryPushBack(
            IsReroute(from.node) ? nodegraph::PinRef{from.node, Name()} : from);
        !pushed) {
        return pushed;
    }

    for (usize index = 0; index < visited_.Size() && index <= graph_.nodes.Size(); ++index) {
        const nodegraph::PinRef current = visited_[index];
        if (auto collected = view_.CollectEdgesFrom(graph_, current.node, current.pin, edges_);
            !collected) {
            return collected;
        }

        const bool isPending = pending_.HasValue() && IsSamePin(pending_->from, current);
        if (isPending && pending_->replacesOutput) {
            edges_.Clear();
        }

        usize count = 0;
        const auto follow = [&](nodegraph::PinRef to) noexcept {
            ++count;
            return IsReroute(to.node) ? visited_.TryPushBack({to.node, Name()})
                                      : out.TryPushBack(to);
        };
        for (const nodegraph::GraphEdge& edge : edges_) {
            const nodegraph::PinRef to{edge.toNode, edge.toPin};
            if (pending_.HasValue() && IsSamePin(pending_->to, to)) {
                continue;
            }

            if (auto followed = follow(to); !followed) {
                return followed;
            }
        }

        if (isPending) {
            if (auto followed = follow(pending_->to); !followed) {
                return followed;
            }
        }

        forked = forked || count > 1;
    }

    return Result<void>::Success();
}

} // namespace rocks
