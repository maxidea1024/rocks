#include "PlantSubgraphRegistration.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <NodeGraph/NodePropertyReader.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.generated.h>
#include <PlantGraph/Subgraph/PlantSubgraphPin.generated.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.generated.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>

// Subgraph에 쓰는 세 노드의 핀이다(Docs/Design/Foliage 21.10절).
namespace rocks::plant {

namespace {

constexpr StringView SubgraphPinPrefix = "P_";

// 설정에 저장된 핀 형식이다. 모르는 값이면 InvalidArgument다.
Result<nodegraph::PinTypeId> ReadStoredPinType(nodegraph::NodePropertyReader& settings) noexcept {
    using Read = Result<nodegraph::PinTypeId>;
    auto type = settings.ReadInteger("type", static_cast<int64>(PlantPinType::Skeleton));
    if (!type) {
        return Read::Failure(type.Error());
    }

    return type.Value() >= 0 && type.Value() < static_cast<int64>(PlantPinTypeCount)
               ? Read::Success(static_cast<nodegraph::PinTypeId>(type.Value()))
               : Read::Failure(ErrorCode::InvalidArgument);
}

Result<nodegraph::PinTypeId> ReadGraphPinType(const nodegraph::GraphNode& node) noexcept {
    SystemAllocator scratch;
    auto settings = nodegraph::NodePropertyReader::Open(
        scratch, node.properties.bytes.View(), GeneratedType<PlantGraphPinSettings>::Schema());
    return settings ? ReadStoredPinType(settings.Value())
                    : Result<nodegraph::PinTypeId>::Failure(settings.Error());
}

Result<void> AddGraphPin(const nodegraph::DynamicPinsInput& input, StringView name, bool isInput,
                         nodegraph::PinTypeId type, nodegraph::PinList& out) noexcept {
    auto key = input.names.TryIntern(name);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    return out.Add(isInput ? nodegraph::InputPin(key.Value(), type, name)
                           : nodegraph::OutputPin(key.Value(), type, name));
}

Result<void> CollectGraphInputPins(const nodegraph::DynamicPinsInput& input,
                                   nodegraph::PinList& out) noexcept {
    auto type = ReadGraphPinType(input.node);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto added = AddGraphPin(input, PlantGraphInputPreviewPin, true, type.Value(), out);
    return added ? AddGraphPin(input, PlantNodeOutputPin, false, type.Value(), out) : Move(added);
}

Result<void> CollectGraphOutputPins(const nodegraph::DynamicPinsInput& input,
                                    nodegraph::PinList& out) noexcept {
    auto type = ReadGraphPinType(input.node);
    return type ? AddGraphPin(input, PlantGraphOutputPin, true, type.Value(), out)
                : Result<void>::Failure(type.Error());
}

Result<void> CollectListedPins(const nodegraph::DynamicPinsInput& input,
                               nodegraph::NodePropertyReader& settings, StringView field,
                               bool isInput, nodegraph::PinList& out) noexcept {
    auto pins = settings.OpenStructArray(field, GeneratedType<PlantSubgraphPin>::Schema());
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    for (usize index = 0; index < pins.Value().Count(); ++index) {
        auto pin = pins.Value().Element(index);
        if (!pin) {
            return Result<void>::Failure(pin.Error());
        }

        auto id = pin.Value().ReadGuid("id", Guid{});
        auto name = pin.Value().ReadText("name");
        auto type = ReadStoredPinType(pin.Value());
        if (!id || !name || !type) {
            return Result<void>::Failure(!id ? id.Error() : !name ? name.Error() : type.Error());
        }

        auto key = PlantSubgraphPinKey(input.names, id.Value());
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        // 글자는 노드의 설정 안에 있다.
        auto added =
            out.Add(isInput ? nodegraph::InputPin(key.Value(), type.Value(), name.Value())
                            : nodegraph::OutputPin(key.Value(), type.Value(), name.Value()));
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CollectSubgraphPins(const nodegraph::DynamicPinsInput& input,
                                 nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto settings =
        nodegraph::NodePropertyReader::Open(scratch, input.node.properties.bytes.View(),
                                            GeneratedType<PlantSubgraphSettings>::Schema());
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto added = CollectListedPins(input, settings.Value(), "inputs", true, out);
    return added ? CollectListedPins(input, settings.Value(), "outputs", false, out) : Move(added);
}

const PlantSubgraphNodeInfo SubgraphNodeInfos[] = {
    {PlantGraphInputNodeType,
     {.displayName = "Graph Input",
      .category = "Subgraph",
      .keywords = "parameter pin",
      .tooltip = "An input pin of the Subgraph nodes that use this graph. Connect Preview to see "
                 "something while you edit this graph alone."},
     &GeneratedType<PlantGraphPinSettings>::Schema,
     &CollectGraphInputPins},
    {PlantGraphOutputNodeType,
     {.displayName = "Graph Output",
      .category = "Subgraph",
      .keywords = "result pin",
      .tooltip = "An output pin of the Subgraph nodes that use this graph."},
     &GeneratedType<PlantGraphPinSettings>::Schema,
     &CollectGraphOutputPins},
    {PlantSubgraphNodeType,
     {.displayName = "Subgraph",
      .category = "Subgraph",
      .keywords = "function reuse graph",
      .tooltip = "Runs another plant graph as one node. Its Graph Input and Graph Output nodes are "
                 "the pins."},
     &GeneratedType<PlantSubgraphSettings>::Schema,
     &CollectSubgraphPins}};

} // namespace

Result<Name> PlantSubgraphPinKey(NamePool& names, const Guid& id) noexcept {
    constexpr char Digits[] = "0123456789abcdef";
    constexpr usize HalfDigits = 16;
    char text[SubgraphPinPrefix.ByteCount() + HalfDigits * 2];
    usize length = 0;
    for (; length < SubgraphPinPrefix.ByteCount(); ++length) {
        text[length] = SubgraphPinPrefix.Data()[length];
    }

    for (const uint64 half : {id.high, id.low}) {
        for (usize digit = HalfDigits; digit > 0; --digit) {
            text[length++] = Digits[half >> ((digit - 1) * 4) & 15];
        }
    }

    return names.TryIntern(StringView(text, length));
}

Span<const PlantSubgraphNodeInfo> PlantSubgraphNodes() noexcept {
    return SubgraphNodeInfos;
}

} // namespace rocks::plant
