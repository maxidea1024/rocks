#include "GraphPinValueRead.h"

#include <Core/Text/NamePool.h>
#include <GraphView/GraphPinValueList.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace graph_pin_value_list {

bool HasEdge(Span<const nodegraph::GraphEdge> edges, Name pin) noexcept {
    for (const nodegraph::GraphEdge& edge : edges) {
        if (edge.toPin == pin) {
            return true;
        }
    }

    return false;
}

Result<Text> NameOf(NamePool& names, const nodegraph::PinDescriptor& pin) noexcept {
    if (!pin.displayName.IsEmpty()) {
        return Result<Text>::Success(Text::FromValue(pin.displayName));
    }

    auto key = names.Acquire(pin.key);
    return key ? Result<Text>::Success(Text::FromValue(key.Value().View()))
               : Result<Text>::Failure(key.Error());
}

} // namespace graph_pin_value_list

Result<void> CollectGraphPinValues(Allocator& allocator, const nodegraph::GraphReadView& view,
                                   Guid graph, Guid node, Array<GraphPinValueEntry>& out) noexcept {
    using namespace graph_pin_value_list;
    out.Clear();
    const nodegraph::Graph* const place = view.FindGraph(graph);
    const nodegraph::GraphNode* const found =
        place != nullptr ? view.FindNode(*place, node) : nullptr;
    const nodegraph::GraphSchema* const schema = view.Registry().FindSchema(view.Document().domain);
    if (found == nullptr || schema == nullptr) {
        return Result<void>::Success();
    }

    nodegraph::PinList pins(allocator);
    if (auto collected = view.CollectPins(*place, *found, pins); !collected) {
        return collected.Error() == ErrorCode::OutOfMemory ? Move(collected)
                                                           : Result<void>::Success();
    }

    const Span<const nodegraph::GraphEdge> edges = view.EdgesInto(*place, node);
    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (!ShowsGraphPinValue(pin)) {
            continue;
        }

        const nodegraph::PropertyRecord* const stored = FindStoredGraphPinValue(*found, pin.key);
        GraphNodePinValue value;
        if (auto filled = FillGraphPinValue({view, graph, *found}, *schema, allocator, &pin,
                                            pin.key, pin.type, stored, false, value);
            !filled) {
            return filled;
        }

        if (value.info.kind == nodegraph::GraphPinValueKind::None) {
            continue;
        }

        auto name = NameOf(view.Registry().Names(), pin);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = out.TryPushBack({.pin = pin.key,
                                          .name = Move(name.Value()),
                                          .isConnected = HasEdge(edges, pin.key),
                                          .isStored = stored != nullptr});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
