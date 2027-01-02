// Subgraph에 쓰는 세 노드의 설정이다(Docs/Design/Foliage 21.10절).
#include <Core/Move.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.h>

namespace rocks::plant {

namespace {

template <class Item>
Result<void> CopySubgraphItems(const Array<Item>& source, Array<Item>& out) noexcept {
    out.Clear();
    for (const Item& item : source) {
        Item copy(out.GetAllocator());
        auto step = copy.TryCopyFrom(item);
        if (step) {
            step = out.TryPushBack(Move(copy));
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlantParameterOverride::TryCopyFrom(const PlantParameterOverride& other) noexcept {
    id = other.id;
    type = other.type;
    number = other.number;
    return object.TryAssign(other.object);
}

Result<void> PlantGraphPinSettings::TryCopyFrom(const PlantGraphPinSettings& other) noexcept {
    type = other.type;
    sortPriority = other.sortPriority;
    return name.TryAssign(other.name.View());
}

Result<void> PlantGraphPinSettings::Validate(const PlantGraphPinSettings& /*settings*/) noexcept {
    return Result<void>::Success();
}

Result<void> PlantSubgraphPin::TryCopyFrom(const PlantSubgraphPin& other) noexcept {
    id = other.id;
    type = other.type;
    return name.TryAssign(other.name.View());
}

Result<void> PlantSubgraphSettings::TryCopyFrom(const PlantSubgraphSettings& other) noexcept {
    auto step = graph.TryAssign(other.graph);
    if (step) {
        step = CopySubgraphItems(other.overrides, overrides);
    }

    if (step) {
        step = CopySubgraphItems(other.inputs, inputs);
    }

    return step ? CopySubgraphItems(other.outputs, outputs) : Move(step);
}

Result<void> PlantSubgraphSettings::Validate(const PlantSubgraphSettings& /*settings*/) noexcept {
    return Result<void>::Success();
}

} // namespace rocks::plant
