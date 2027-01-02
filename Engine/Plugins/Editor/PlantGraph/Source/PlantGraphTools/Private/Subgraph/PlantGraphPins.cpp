#include "../Graph/PlantNodeWorks.h"

#include <PlantGraph/Subgraph/PlantGraphPinSettings.generated.h>
#include <PlantGraphTools/Subgraph/PlantGraphPins.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>

// 식물 그래프의 핀을 모은다(Docs/Design/Foliage 21.10절).
namespace rocks::plant {

namespace {

struct RankedPin {
    explicit RankedPin(Allocator& allocator) noexcept : pin(allocator) {
    }

    PlantSubgraphPin pin;
    int32 priority = 0;
};

bool ComesBefore(const RankedPin& left, const RankedPin& right) noexcept {
    if (left.priority != right.priority) {
        return left.priority < right.priority;
    }

    const int names = StringView::CompareBytes(left.pin.name.View(), right.pin.name.View());
    if (names != 0) {
        return names < 0;
    }

    return left.pin.id.high != right.pin.id.high ? left.pin.id.high < right.pin.id.high
                                                 : left.pin.id.low < right.pin.id.low;
}

// 차례에 맞는 자리에 끼운다. 핀은 적다.
Result<void> InsertPin(Array<RankedPin>& pins, RankedPin&& pin) noexcept {
    if (auto added = pins.TryPushBack(Move(pin)); !added) {
        return added;
    }

    for (usize at = pins.Size() - 1; at > 0 && ComesBefore(pins[at], pins[at - 1]); --at) {
        RankedPin moved = Move(pins[at]);
        pins[at] = Move(pins[at - 1]);
        pins[at - 1] = Move(moved);
    }

    return Result<void>::Success();
}

Result<void> TakePins(Array<RankedPin>& from, Array<PlantSubgraphPin>& out) noexcept {
    for (RankedPin& pin : from) {
        if (auto added = out.TryPushBack(Move(pin.pin)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ListPlantGraphPins(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                                const ObjectAccessContext& access,
                                const nodegraph::GraphDocument& document,
                                PlantGraphPins& out) noexcept {
    Allocator& allocator = out.inputs.GetAllocator();
    const Name inputType = nodes.Catalog().TypeName(PlantGraphInputNodeType);
    const Name outputType = nodes.Catalog().TypeName(PlantGraphOutputNodeType);
    Array<RankedPin> inputs(allocator);
    Array<RankedPin> outputs(allocator);
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != inputType && node.type != outputType) {
                continue;
            }

            if (graph.id != document.mainGraph) {
                out.hasCollapsedPins = true;
                continue;
            }

            PlantGraphPinSettings settings(allocator);
            if (auto loaded = LoadPlantSettings({.allocator = allocator,
                                                 .objects = objects,
                                                 .access = access,
                                                 .record = node.properties.bytes.View()},
                                                settings);
                !loaded) {
                return loaded;
            }

            RankedPin pin(allocator);
            pin.priority = settings.sortPriority;
            pin.pin.id = node.id;
            pin.pin.type = settings.type;
            pin.pin.name = Move(settings.name);
            if (auto added = InsertPin(node.type == inputType ? inputs : outputs, Move(pin));
                !added) {
                return added;
            }
        }
    }

    auto taken = TakePins(inputs, out.inputs);
    return taken ? TakePins(outputs, out.outputs) : Move(taken);
}

bool AreSamePlantPins(const Array<PlantSubgraphPin>& left,
                      const Array<PlantSubgraphPin>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (const PlantSubgraphPin& pin : left) {
        bool isFound = false;
        for (const PlantSubgraphPin& other : right) {
            isFound = isFound || (other.id == pin.id && other.type == pin.type);
        }

        if (!isFound) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::plant
