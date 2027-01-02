#include "PlantNodeOutputs.h"

#include <Core/Move.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantPinType.h>

namespace rocks::plant {

Name PlantNodeOutputs::Choose(Name wanted) const noexcept {
    for (const Output& output : items) {
        if (output.pin == wanted) {
            return wanted;
        }
    }

    return items.IsEmpty() ? Name() : items[0].pin;
}

Result<void> ListPlantNodeOutputs(const PlantGraphNodeRegistry& nodes,
                                  const nodegraph::GraphDocument& document,
                                  const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                                  PlantNodeOutputs& out) noexcept {
    out.items.Clear();
    nodegraph::PinList pins(out.items.GetAllocator());
    if (auto collected = nodes.Registry().CollectPins(document, graph, node, pins); !collected) {
        return collected;
    }

    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.direction != nodegraph::PinDirection::Output ||
            IsPlantSettingsPin(static_cast<PlantPinType>(pin.type))) {
            continue;
        }

        PlantNodeOutputs::Output output(out.items.GetAllocator());
        output.pin = pin.key;
        // 접은 노드의 핀은 키가 이름이다.
        auto key = nodes.Names().Acquire(pin.key);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        auto added =
            output.name.TryAssign(pin.displayName.IsEmpty() ? key.Value().View() : pin.displayName);
        added = added ? out.items.TryPushBack(Move(output)) : Move(added);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
