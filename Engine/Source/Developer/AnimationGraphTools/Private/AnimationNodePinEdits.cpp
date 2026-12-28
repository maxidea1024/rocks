#include "AnimationNodePinEdits.h"

#include <AnimationGraph/AnimationNodePin.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Core/Text/NamePool.h>

namespace rocks::animation_graph_node_edits {

Result<Located> Locate(const AnimationGraphNodeContext& context,
                       const AnimationGraphMemberNode& place) noexcept {
    for (const Graph& graph : context.document.graphs) {
        for (usize index = 0; graph.id == place.graph && index < graph.nodes.Size(); ++index) {
            const GraphNode& node = graph.nodes[index];
            const AnimationNodeType* type = context.catalog.Find(node.type);
            if (node.id == place.node && type != nullptr) {
                return Result<Located>::Success(Located{&graph, &node, type});
            }
        }
    }

    return Result<Located>::Failure(ErrorCode::NotFound);
}

Result<void> CollectPins(const AnimationGraphNodeContext& context, const AnimationNodeType& type,
                         Span<const uint8> properties, Array<NamedPin>& out) noexcept {
    AnimationNodePinList pins(context.allocator);
    if (auto collected = CollectAnimationNodePins(type, properties, context.allocator, pins);
        !collected) {
        return collected;
    }

    for (const AnimationNodePin& pin : pins.View()) {
        auto key = context.names.TryIntern(pin.key);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (auto pushed = out.TryPushBack(NamedPin{key.Value(), pin.type, pin.input}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

const NamedPin* FindPin(Span<const NamedPin> pins, Name key) noexcept {
    for (const NamedPin& pin : pins) {
        if (pin.key == key) {
            return &pin;
        }
    }

    return nullptr;
}

bool HasSamePin(Span<const NamedPin> pins, const NamedPin& pin) noexcept {
    const NamedPin* const found = FindPin(pins, pin.key);
    return found != nullptr && found->isInput == pin.isInput && found->type == pin.type;
}

bool Touches(const GraphEdge& edge, Guid node, Name key, bool isInput) noexcept {
    return isInput ? edge.toNode == node && edge.toPin == key
                   : edge.fromNode == node && edge.fromPin == key;
}

const nodegraph::PinValueEntry* FindValue(const GraphNode& node, Name key) noexcept {
    for (const nodegraph::PinValueEntry& value : node.inputDefaults) {
        if (value.pin == key) {
            return &value;
        }
    }

    return nullptr;
}

} // namespace rocks::animation_graph_node_edits
