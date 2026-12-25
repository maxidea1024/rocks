#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPinCommands.h"

#include "MaterialNodeDraft.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialOperatorInputs.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/MaterialParameterName.h>
#include <MaterialSchema/MaterialPinType.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.generated.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

namespace {

using material::MaterialNodeDefinition;
using material::MaterialOutputPin;
using material::MaterialPinType;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;
using nodegraph::PinDirection;

constexpr StringView PromotedScalar = "Material.ScalarParameter";
constexpr StringView PromotedVector = "Material.VectorParameter";
constexpr StringView PromotedBool = "Material.StaticBoolParameter";
constexpr StringView PromotedTexture = "Material.TextureObjectParameter";
constexpr StringView PromotedShadingModel = "Material.ShadingModel";
constexpr StringView PromotedNameField = "parameterName";
// 새 노드와 핀을 가진 노드의 왼쪽 끝 사이 거리다. UE의 100은 새 노드의 폭보다 좁아 겹친다.
constexpr float PromotedNodeOffset = 256.0f;

constexpr StringView ConvertNodeType = "Material.Convert";
constexpr StringView OperatorNodeType = "Material.Operator";
constexpr StringView OperatorKindField = "operatorKind";
constexpr StringView ConvertMappingsField = "convertMappings";

// 결과 노드의 핀은 타입이 아니라 속성이 정한다(UE의 표). Refraction은 폭 2지만 UE처럼 스칼라다.
StringView PromotedOutputType(MaterialOutputPin pin) noexcept {
    switch (pin) {
    case MaterialOutputPin::Opacity:
    case MaterialOutputPin::Metallic:
    case MaterialOutputPin::Specular:
    case MaterialOutputPin::Roughness:
    case MaterialOutputPin::Anisotropy:
    case MaterialOutputPin::CustomData0:
    case MaterialOutputPin::CustomData1:
    case MaterialOutputPin::AmbientOcclusion:
    case MaterialOutputPin::Refraction:
    case MaterialOutputPin::PixelDepthOffset:
    case MaterialOutputPin::OpacityMask:
    case MaterialOutputPin::SurfaceThickness:
    case MaterialOutputPin::Displacement:
        return PromotedScalar;

    case MaterialOutputPin::WorldPositionOffset:
    case MaterialOutputPin::EmissiveColor:
    case MaterialOutputPin::BaseColor:
    case MaterialOutputPin::SubsurfaceColor:
    case MaterialOutputPin::Normal:
    case MaterialOutputPin::Tangent:
        return PromotedVector;

    case MaterialOutputPin::ShadingModel:
        return PromotedShadingModel;

    case MaterialOutputPin::CustomizedUv0:
    case MaterialOutputPin::CustomizedUv1:
    case MaterialOutputPin::CustomizedUv2:
    case MaterialOutputPin::CustomizedUv3:
    case MaterialOutputPin::CustomizedUv4:
    case MaterialOutputPin::CustomizedUv5:
    case MaterialOutputPin::CustomizedUv6:
    case MaterialOutputPin::CustomizedUv7:
    case MaterialOutputPin::Attributes:
    case MaterialOutputPin::Surface:
        return {};
    }

    return {};
}

StringView PromotedPinType(nodegraph::PinTypeId type) noexcept {
    switch (static_cast<MaterialPinType>(type)) {
    case MaterialPinType::Numeric:
    case MaterialPinType::Float1:
        return PromotedScalar;

    case MaterialPinType::Float2:
    case MaterialPinType::Float3:
    case MaterialPinType::Float4:
        return PromotedVector;

    case MaterialPinType::StaticBool:
        return PromotedBool;

    case MaterialPinType::Texture2D:
    case MaterialPinType::TextureCube:
    case MaterialPinType::Texture3D:
    case MaterialPinType::TextureAny:
        return PromotedTexture;

    default:
        return {};
    }
}

// 핀 하나가 원소 하나인 배열 필드다.
struct PinArray {
    StringView node;
    PinDirection direction = PinDirection::Input;
    StringView field;
    const TypeSchema& (*element)() noexcept = nullptr;
    // 원소를 차례로 가리키는 Convert 대응의 필드다(없으면 빈 글).
    StringView mapping = {};
};

constexpr PinArray PinArrays[] = {
    {ConvertNodeType, PinDirection::Input, "convertInputs",
     &GeneratedType<material::ConvertInput>::Schema, "inputIndex"},
    {ConvertNodeType, PinDirection::Output, "convertOutputs",
     &GeneratedType<material::ConvertOutput>::Schema, "outputIndex"},
    {OperatorNodeType, PinDirection::Input, "dynamicInputs",
     &GeneratedType<material::OperatorInput>::Schema},
};

const PinArray* FindPinArray(StringView type, PinDirection direction) noexcept {
    for (const PinArray& entry : PinArrays) {
        if (entry.node == type && entry.direction == direction) {
            return &entry;
        }
    }

    return nullptr;
}

// direction 쪽 핀의 키다(핀 차례).
Result<void> CollectPinKeys(const MaterialGraphEditContext& context, const nodegraph::Graph& graph,
                            const nodegraph::GraphNode& node, PinDirection direction,
                            Array<Name>& out) noexcept {
    nodegraph::PinList pins(context.allocator);
    if (auto collected = context.view.CollectPins(graph, node, pins); !collected) {
        return collected;
    }

    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.direction != direction) {
            continue;
        }

        if (auto pushed = out.TryPushBack(pin.key); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

usize FindKey(Span<const Name> keys, Name key) noexcept {
    for (usize index = 0; index < keys.Size(); ++index) {
        if (keys[index] == key) {
            return index;
        }
    }

    return IndexNone;
}

// 지울 핀이다. entry가 null이면 지울 수 없다.
struct PinToDelete {
    explicit PinToDelete(Allocator& allocator) noexcept : keys(allocator) {
    }

    const nodegraph::GraphNode* node = nullptr;
    const MaterialNodeDefinition* definition = nullptr;
    const PinArray* entry = nullptr;
    Array<Name> keys;
    usize index = IndexNone;
};

Result<void> FindPinToDelete(const MaterialGraphEditContext& context, const nodegraph::PinRef& pin,
                             PinDirection direction, PinToDelete& out) noexcept {
    const nodegraph::Graph* graph = context.view.FindGraph(context.graph);
    out.node = FindMaterialNode(context, pin.node);
    out.definition = FindMaterialNodeDefinition(context, pin.node);
    const PinArray* entry =
        out.definition != nullptr ? FindPinArray(out.definition->type, direction) : nullptr;
    if (graph == nullptr || entry == nullptr) {
        return Result<void>::Success();
    }

    if (auto collected = CollectPinKeys(context, *graph, *out.node, direction, out.keys);
        !collected) {
        return collected;
    }

    // 사라진 핀으로 남은 연결은 배열에 원소가 없다.
    out.index = FindKey(out.keys.View(), pin.pin);
    if (out.index == IndexNone) {
        return Result<void>::Success();
    }

    if (entry->node == OperatorNodeType) {
        auto reader = NodePropertyReader::Open(context.allocator, out.node->properties.bytes.View(),
                                               out.definition->propertiesSchema());
        const Result<int64> kind =
            reader ? reader.Value().ReadInteger(OperatorKindField,
                                                static_cast<int64>(material::OperatorKind::Add))
                   : Result<int64>::Failure(reader.Error());
        if (!kind) {
            return Result<void>::Failure(kind.Error());
        }

        const auto inputs =
            material::MaterialOperatorInputsOf(static_cast<material::OperatorKind>(kind.Value()));
        if (out.keys.Size() <= inputs.minimum) {
            return Result<void>::Success();
        }
    }

    out.entry = entry;
    return Result<void>::Success();
}

// entry 배열에서 원소 하나를 뺀 필드를 쓴다.
Result<void> WriteArrayWithout(Allocator& allocator, const PinArray& entry, usize removed,
                               NodePropertyReader& source, NodePropertyWriter& writer) noexcept {
    const TypeSchema& schema = entry.element();
    auto items = source.OpenStructArray(entry.field, schema);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    Array<Array<uint8>> kept(allocator);
    for (usize index = 0; index < items.Value().Count(); ++index) {
        if (index == removed) {
            continue;
        }

        auto item = items.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        NodePropertyWriter copy(allocator, schema);
        if (auto copied = copy.CopyFieldsExcept(item.Value(), {}); !copied) {
            return copied;
        }

        auto record = copy.Finish();
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (auto pushed = kept.TryPushBack(Move(record.Value())); !pushed) {
            return pushed;
        }
    }

    return writer.WriteRecordArray(entry.field, schema, kept.View());
}

// 없어진 핀의 대응을 빼고 뒤 핀의 대응을 한 칸 당긴다. UE는 번호를 그대로 두어 뒤 핀의 대응이 남의
// 것이 된다.
Result<void> WriteMappingsWithout(Allocator& allocator, StringView field, usize removed,
                                  NodePropertyReader& source, NodePropertyWriter& writer) noexcept {
    const TypeSchema& schema = GeneratedType<material::ConvertMapping>::Schema();
    auto items = source.OpenStructArray(ConvertMappingsField, schema);
    if (!items) {
        return Result<void>::Failure(items.Error());
    }

    const int64 gone = static_cast<int64>(removed);
    Array<Array<uint8>> kept(allocator);
    for (usize index = 0; index < items.Value().Count(); ++index) {
        auto item = items.Value().Element(index);
        const Result<int64> place =
            item ? item.Value().ReadInteger(field, 0) : Result<int64>::Failure(item.Error());
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        if (place.Value() == gone) {
            continue;
        }

        NodePropertyWriter copy(allocator, schema);
        const StringView replaced[] = {field};
        Result<void> written =
            copy.WriteInteger(field, place.Value() > gone ? place.Value() - 1 : place.Value());
        if (written) {
            written = copy.CopyFieldsExcept(item.Value(), replaced);
        }

        if (!written) {
            return written;
        }

        auto record = copy.Finish();
        if (!record) {
            return Result<void>::Failure(record.Error());
        }

        if (auto pushed = kept.TryPushBack(Move(record.Value())); !pushed) {
            return pushed;
        }
    }

    return writer.WriteRecordArray(ConvertMappingsField, schema, kept.View());
}

Result<Array<uint8>> PropertiesWithoutPin(Allocator& allocator, const PinToDelete& pin) noexcept {
    using Out = Result<Array<uint8>>;
    const TypeSchema& schema = pin.definition->propertiesSchema();
    auto source = NodePropertyReader::Open(allocator, pin.node->properties.bytes.View(), schema);
    if (!source) {
        return Out::Failure(source.Error());
    }

    NodePropertyWriter writer(allocator, schema);
    Result<void> written =
        WriteArrayWithout(allocator, *pin.entry, pin.index, source.Value(), writer);
    const bool hasMappings = !pin.entry->mapping.IsEmpty();
    if (written && hasMappings) {
        written =
            WriteMappingsWithout(allocator, pin.entry->mapping, pin.index, source.Value(), writer);
    }

    if (written) {
        const StringView replaced[] = {pin.entry->field, ConvertMappingsField};
        written = writer.CopyFieldsExcept(source.Value(),
                                          Span<const StringView>(replaced, hasMappings ? 2 : 1));
    }

    return written ? writer.Finish() : Out::Failure(written.Error());
}

} // namespace

StringView MaterialPromotedType(const MaterialGraphEditContext& context,
                                const nodegraph::GraphNode& node,
                                const nodegraph::PinDescriptor& pin) noexcept {
    const MaterialNodeDefinition* definition = context.catalog.Find(node.type);
    if (definition == nullptr || pin.direction != PinDirection::Input) {
        return {};
    }

    if (!(definition->type == material::MaterialOutputNodeTypeName)) {
        return PromotedPinType(pin.type);
    }

    for (const material::MaterialOutputPinInfo& info : material::MaterialOutputPins()) {
        const auto key = context.view.Registry().Names().TryFind(info.key);
        if (key && !key.Value().IsNone() && key.Value() == pin.key) {
            return PromotedOutputType(info.pin);
        }
    }

    return {};
}

Result<Guid> BuildPromotePin(const MaterialGraphEditContext& context, const nodegraph::PinRef& pin,
                             StringView name, nodegraph::GraphCommandList& commands) noexcept {
    using Out = Result<Guid>;
    Allocator& allocator = context.allocator;
    const nodegraph::Graph* graph = context.view.FindGraph(context.graph);
    const nodegraph::GraphNode* node = FindMaterialNode(context, pin.node);
    if (node == nullptr) {
        return Out::Failure(ErrorCode::NotFound);
    }

    nodegraph::PinList pins(allocator);
    if (auto collected = context.view.CollectPins(*graph, *node, pins); !collected) {
        return Out::Failure(collected.Error());
    }

    StringView type;
    for (const nodegraph::PinDescriptor& candidate : pins.View()) {
        if (candidate.direction == PinDirection::Input && candidate.key == pin.pin) {
            type = MaterialPromotedType(context, *node, candidate);
        }
    }

    if (type.IsEmpty()) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    // 처음 속성만 빌리고, 자리와 연결은 노드 메뉴와 같은 길로 정한다.
    MaterialNodeDraft draft(allocator);
    if (auto made = MakeMaterialNodeDraft(context, type, {}, draft); !made) {
        return Out::Failure(made.Error());
    }

    if (material::HasNodeFlag(draft.definition->flags, material::MaterialNodeFlags::Parameter)) {
        StringBuilder<> unique(allocator);
        if (auto named = material::MakeMaterialParameterName(context.view, context.catalog, type,
                                                             name, {}, allocator, unique);
            !named) {
            return Out::Failure(named.Error());
        }

        const TypeSchema& schema = draft.definition->propertiesSchema();
        auto fresh =
            NodePropertyReader::Open(allocator, draft.node.properties.bytes.View(), schema);
        if (!fresh) {
            return Out::Failure(fresh.Error());
        }

        NodePropertyWriter writer(allocator, schema);
        const StringView replaced[] = {PromotedNameField};
        Result<void> written = writer.WriteText(PromotedNameField, unique.View());
        if (written) {
            written = writer.CopyFieldsExcept(fresh.Value(), replaced);
        }

        auto record = written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
        if (!record) {
            return Out::Failure(record.Error());
        }

        draft.node.properties.bytes = Move(record.Value());
    }

    const Vec2 place = MaterialNodePosition(context, pin.node);
    const nodegraph::GraphMenuPin from{.pin = pin, .direction = PinDirection::Input};
    const nodegraph::GraphMenuQuery query{.view = &context.view,
                                          .layout = &context.layout,
                                          .graph = context.graph,
                                          .position = {place.x - PromotedNodeOffset, place.y},
                                          .fromPins =
                                              Span<const nodegraph::GraphMenuPin>(&from, 1)};
    return nodegraph::BuildPlaceNodeCommands(query, draft.node.type,
                                             draft.node.properties.bytes.View(), context.ids,
                                             allocator, commands);
}

bool CanDeleteMaterialPin(const MaterialGraphEditContext& context, const nodegraph::PinRef& pin,
                          nodegraph::PinDirection direction) noexcept {
    PinToDelete found(context.allocator);
    return FindPinToDelete(context, pin, direction, found) && found.entry != nullptr;
}

Result<void> BuildDeleteMaterialPin(const MaterialGraphEditContext& context,
                                    const nodegraph::PinRef& pin, nodegraph::PinDirection direction,
                                    nodegraph::GraphCommandList& commands) noexcept {
    Allocator& allocator = context.allocator;
    PinToDelete found(allocator);
    if (auto looked = FindPinToDelete(context, pin, direction, found); !looked) {
        return looked;
    }

    if (found.entry == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto properties = PropertiesWithoutPin(allocator, found);
    if (!properties) {
        return Result<void>::Failure(properties.Error());
    }

    // 속성을 먼저 바꾸면 끝 핀의 연결이 사라진 핀의 연결로 남는다. 그래서 끊고, 바꾸고, 다시
    // 잇는다. 이 핀들의 값은 속성에 있어 따로 옮길 핀 값이 없다.
    const nodegraph::Graph& graph = *context.view.FindGraph(context.graph);
    Array<nodegraph::GraphEdge> moved(allocator);
    const bool isInput = direction == PinDirection::Input;
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        const bool touches = isInput ? edge.toNode == pin.node : edge.fromNode == pin.node;
        const usize index =
            touches ? FindKey(found.keys.View(), isInput ? edge.toPin : edge.fromPin) : IndexNone;
        if (index == IndexNone || index < found.index) {
            continue;
        }

        if (auto cut = commands.Disconnect(graph.id, edge); !cut) {
            return cut;
        }

        if (index == found.index) {
            continue;
        }

        nodegraph::GraphEdge shifted = edge;
        (isInput ? shifted.toPin : shifted.fromPin) = found.keys[index - 1];
        if (auto pushed = moved.TryPushBack(shifted); !pushed) {
            return pushed;
        }
    }

    if (auto set = commands.SetNodeProperties(graph.id, pin.node, properties.Value().View());
        !set) {
        return set;
    }

    for (const nodegraph::GraphEdge& edge : moved) {
        if (auto added = commands.InsertEdge(graph.id, edge); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
