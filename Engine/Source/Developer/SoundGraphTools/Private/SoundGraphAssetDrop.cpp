#include "SoundGraphMemberNames.h"
#include "SoundGraphNodePlacement.h"
#include "SoundPatchPinDefault.h"
#include "SoundValueRecord.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphAssetDrop.h>
#include <SoundGraphTools/SoundGraphSchema.h>

// 사운드 에셋 놓기다(Docs/Design/AudioSystem 3.60a.8절).
namespace rocks::soundgraph {

namespace {

// 새 노드에서 그 입력까지의 거리다(UE DisplayStyle::NodeLayout DefaultOffsetX 300).
constexpr float DroppedInputOffsetX = -300.0f;
// 여러 Patch 노드의 세로 간격이다.
constexpr float PatchOffsetY = 160.0f;

bool IsAssetType(SoundPinType type) noexcept {
    return type == SoundPinType::Clip || type == SoundPinType::WaveTableBank;
}

// 놓은 것을 통째로 받는 핀 타입이다.
SoundPinType PinTypeOf(const SoundGraphDroppedAssets& dropped) noexcept {
    return dropped.assets.Size() > 1 ? SoundArrayTypeOf(dropped.type) : dropped.type;
}

const nodegraph::PinDescriptor* FindAssetPin(const nodegraph::NodeTypeDescriptor& type,
                                             SoundPinType value) noexcept {
    for (const nodegraph::PinDescriptor& pin : type.staticPins) {
        if (pin.direction == nodegraph::PinDirection::Input &&
            pin.type == static_cast<nodegraph::PinTypeId>(value)) {
            return &pin;
        }
    }

    return nullptr;
}

template <class Struct>
void SetAsset(SoundPinType type, Guid asset, Struct& value) noexcept {
    (type == SoundPinType::Clip ? value.clipAsset : value.waveTableBankAsset) = AssetId{asset};
}

// type(놓은 타입이나 그 배열) 핀의 값이다. value는 registry.ObjectAllocator()로 만든 것이다.
Result<void> FillValue(const SoundGraphDroppedAssets& dropped, SoundPinType type,
                       SoundPinValue& value) noexcept {
    if (type == dropped.type) {
        SetAsset(type, dropped.assets[0], value);
        return Result<void>::Success();
    }

    for (const Guid& asset : dropped.assets) {
        SoundArrayElementValue element(value.arrayValue.GetAllocator());
        SetAsset(dropped.type, asset, element);
        if (auto pushed = value.arrayValue.TryPushBack(Move(element)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 놓은 에셋 하나를 pin의 저장 값으로 쓴다. 핀 값 칸이 쓰는 것과 같은 Record다.
Result<void> SetPinAsset(const SoundGraphMemberEditContext& context, Guid graph, Guid node,
                         Name pin, const SoundGraphDroppedAssets& dropped,
                         nodegraph::GraphCommandList& list) noexcept {
    nodegraph::GraphPinValueQuery query;
    query.view = &context.view;
    query.graph = graph;
    query.pin = pin;
    query.type = static_cast<nodegraph::PinTypeId>(dropped.type);
    query.allocator = &context.allocator;
    nodegraph::GraphPinValue value;
    value.kind = nodegraph::GraphPinValueKind::Asset;
    value.asset = dropped.assets[0];
    Array<uint8> record(context.allocator);
    nodegraph::GraphPinValueReject reject;
    if (auto encoded = context.catalog.Schema().EncodePinValue(query, value, record, reject);
        !encoded) {
        return encoded;
    }

    return list.SetInputDefault(graph, node, pin, record.View());
}

// 새 입력 노드와 그 출력 핀이다.
struct NewInput {
    Guid node;
    Name pin;
};

// base 이름과 dropped 기본값의 새 입력이다.
Result<NewInput> AddInput(const SoundGraphMemberEditContext& context,
                          const SoundGraphDroppedAssets& dropped, StringView base,
                          const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                          nodegraph::GraphCommandList& list) noexcept {
    const SoundPinType type = PinTypeOf(dropped);
    const SoundDocumentNodeType* node =
        FindSoundRoleType(SoundDocumentRole::Input, type, context.patch);
    if (node == nullptr) {
        return Result<NewInput>::Failure(ErrorCode::InvalidArgument);
    }

    auto key = context.catalog.FindName(*node);
    if (!key) {
        return Result<NewInput>::Failure(key.Error());
    }

    const nodegraph::RegisteredNodeType* registered =
        context.view.Registry().FindNodeType(context.view.Document().domain, key.Value());
    if (registered == nullptr || registered->descriptor.staticPins.IsEmpty()) {
        return Result<NewInput>::Failure(ErrorCode::NotFound);
    }

    StringBuilder<> name(context.allocator);
    if (auto made = MakeSoundMemberName(context, SoundDocumentRole::Input, base, name); !made) {
        return Result<NewInput>::Failure(made.Error());
    }

    SoundPinValue value(context.registry.ObjectAllocator());
    if (auto filled = FillValue(dropped, type, value); !filled) {
        return Result<NewInput>::Failure(filled.Error());
    }

    auto properties = SaveNamedSoundValue<SoundGraphInputProperties>(
        context.registry, context.access, context.allocator, type, name.View(), value);
    if (!properties) {
        return Result<NewInput>::Failure(properties.Error());
    }

    auto placed = PlaceSoundNode(context, key.Value(), properties.Value().View(), spot, ids, list);
    if (!placed) {
        return Result<NewInput>::Failure(placed.Error());
    }

    return Result<NewInput>::Success({placed.Value(), registered->descriptor.staticPins[0].key});
}

SoundGraphMemberSpot FreeSpot(const SoundGraphMemberSpot& spot, Vec2 offset) noexcept {
    return {.graph = spot.graph,
            .position = {spot.position.x + offset.x, spot.position.y + offset.y},
            .layout = spot.layout,
            .pin = {}};
}

} // namespace

bool TakesSoundGraphAssets(const nodegraph::NodeTypeRegistry& registry, Name domain, Name type,
                           const SoundGraphDroppedAssets& dropped) noexcept {
    const nodegraph::RegisteredNodeType* found = registry.FindNodeType(domain, type);
    return found != nullptr && IsAssetType(dropped.type) && !dropped.assets.IsEmpty() &&
           FindAssetPin(found->descriptor, PinTypeOf(dropped)) != nullptr;
}

Result<SoundGraphPinDrop> JudgeSoundGraphPinDrop(const SoundGraphMemberEditContext& context,
                                                 const SoundGraphPinRef& pin,
                                                 const SoundGraphDroppedAssets& dropped) noexcept {
    using Judged = Result<SoundGraphPinDrop>;
    if (pin.direction != nodegraph::PinDirection::Input) {
        return Judged::Success(SoundGraphPinDrop::NotInput);
    }

    SoundGraphPin found;
    auto exists = FindSoundGraphPin(context, pin, found);
    if (!exists) {
        return Judged::Failure(exists.Error());
    }

    if (!exists.Value()) {
        return Judged::Success(SoundGraphPinDrop::NotInput);
    }

    const bool array = IsAssetType(dropped.type) && found.value == SoundArrayTypeOf(dropped.type);
    if (dropped.assets.IsEmpty() || !IsAssetType(dropped.type) ||
        (!array && found.value != dropped.type)) {
        return Judged::Success(SoundGraphPinDrop::WrongType);
    }

    if (dropped.assets.Size() > 1) {
        return Judged::Success(array ? SoundGraphPinDrop::ConnectInput
                                     : SoundGraphPinDrop::OneOnly);
    }

    if (IsSoundPinConnected(context.view, *found.graph, *found.node, found.key)) {
        return Judged::Success(SoundGraphPinDrop::Connected);
    }

    return Judged::Success(array ? SoundGraphPinDrop::ConnectInput : SoundGraphPinDrop::SetValue);
}

Result<Guid> DropSoundAssetsOnPin(const SoundGraphMemberEditContext& context,
                                  const SoundGraphPinRef& pin,
                                  const SoundGraphDroppedAssets& dropped,
                                  const nodegraph::GraphDocumentLayout& layout,
                                  nodegraph::GraphIdSource& ids,
                                  nodegraph::GraphCommandList& list) noexcept {
    auto judged = JudgeSoundGraphPinDrop(context, pin, dropped);
    if (!judged) {
        return Result<Guid>::Failure(judged.Error());
    }

    if (judged.Value() == SoundGraphPinDrop::SetValue) {
        auto set = SetPinAsset(context, pin.graph, pin.node, pin.pin, dropped, list);
        return set ? Result<Guid>::Success(Guid{}) : Result<Guid>::Failure(set.Error());
    }

    if (judged.Value() != SoundGraphPinDrop::ConnectInput) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    // 하나를 놓아도 배열 핀에는 원소 하나인 배열을 준다.
    SoundPinValue value(context.registry.ObjectAllocator());
    if (auto filled = FillValue(dropped, SoundArrayTypeOf(dropped.type), value); !filled) {
        return Result<Guid>::Failure(filled.Error());
    }

    return PromoteSoundGraphPin(context, pin, SoundGraphPromotion::Input, layout, ids, list,
                                &value);
}

Result<Guid> PlaceSoundAssetNode(const SoundGraphMemberEditContext& context, Name type,
                                 const SoundGraphDroppedAssets& dropped, bool setValue,
                                 const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                                 nodegraph::GraphCommandList& list) noexcept {
    const nodegraph::RegisteredNodeType* registered =
        context.view.Registry().FindNodeType(context.view.Document().domain, type);
    if (registered == nullptr) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    const bool valid = IsAssetType(dropped.type) && !dropped.assets.IsEmpty() &&
                       !(setValue && dropped.assets.Size() > 1);
    const nodegraph::PinDescriptor* pin =
        valid ? FindAssetPin(registered->descriptor, PinTypeOf(dropped)) : nullptr;
    if (pin == nullptr) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> properties(context.allocator);
    if (auto written = context.catalog.Schema().WriteNewNodeProperties(
            context.view, registered->descriptor, &ids, context.allocator, properties);
        !written) {
        return Result<Guid>::Failure(written.Error());
    }

    auto node = PlaceSoundNode(context, type, properties.View(), FreeSpot(spot, {}), ids, list);
    if (!node) {
        return node;
    }

    if (setValue) {
        auto set = SetPinAsset(context, spot.graph, node.Value(), pin->key, dropped, list);
        return set ? Result<Guid>::Success(node.Value()) : Result<Guid>::Failure(set.Error());
    }

    auto input = AddInput(context, dropped, pin->displayName,
                          FreeSpot(spot, {DroppedInputOffsetX, 0.0f}), ids, list);
    if (!input) {
        return Result<Guid>::Failure(input.Error());
    }

    // 새 노드는 아직 문서에 없어 자동 잇기가 보지 못한다. 간선을 직접 준다.
    nodegraph::GraphEdge edge;
    edge.fromNode = input.Value().node;
    edge.fromPin = input.Value().pin;
    edge.toNode = node.Value();
    edge.toPin = pin->key;
    auto connected = list.Connect(spot.graph, edge);
    return connected ? Result<Guid>::Success(node.Value())
                     : Result<Guid>::Failure(connected.Error());
}

Result<Guid> PlaceSoundAssetInput(const SoundGraphMemberEditContext& context,
                                  const SoundGraphDroppedAssets& dropped,
                                  const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                                  nodegraph::GraphCommandList& list) noexcept {
    if (!IsAssetType(dropped.type) || dropped.assets.IsEmpty()) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    auto input = AddInput(context, dropped, SoundMemberBaseName(SoundDocumentRole::Input),
                          FreeSpot(spot, {}), ids, list);
    return input ? Result<Guid>::Success(input.Value().node) : Result<Guid>::Failure(input.Error());
}

Result<void> PlaceSoundGraphPatches(const SoundGraphMemberEditContext& context,
                                    Span<const Guid> patches,
                                    const SoundGraphPatchProvider& provider, NamePool& names,
                                    const SoundGraphMemberSpot& spot, nodegraph::GraphIdSource& ids,
                                    nodegraph::GraphCommandList& list,
                                    Array<Guid>& created) noexcept {
    auto type = names.TryIntern(SoundPatchNodeTypeName);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    Array<SoundPatchInterfacePin> pins(context.allocator);
    Array<SoundPatchInterfaceProblem> problems(context.allocator);
    Array<Array<uint8>> defaults(context.allocator);
    for (usize at = 0; at < patches.Size(); ++at) {
        const SoundGraphPatchSource* source = provider.Find(patches[at]);
        if (source == nullptr || source->document == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto collected = CollectSoundGraphPatchInterface(*source->document, context.catalog, names,
                                                         context.allocator, pins, problems);
        if (!collected && collected.Error() != ErrorCode::InvalidArgument) {
            return collected;
        }

        if (!collected || !problems.IsEmpty()) {
            pins.Clear();
        }

        if (auto copied = CollectPatchPinDefaults(pins.View(), context.registry, context.access,
                                                  context.allocator, defaults);
            !copied) {
            return copied;
        }

        auto properties =
            SavePatchCallProperties(patches[at], pins.View(), defaults.View(), context.registry,
                                    context.access, context.allocator);
        if (!properties) {
            return Result<void>::Failure(properties.Error());
        }

        auto node = PlaceSoundNode(context, type.Value(), properties.Value().View(),
                                   FreeSpot(spot, {0.0f, static_cast<float>(at) * PatchOffsetY}),
                                   ids, list);
        if (!node) {
            return Result<void>::Failure(node.Error());
        }

        if (auto pushed = created.TryPushBack(node.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph
