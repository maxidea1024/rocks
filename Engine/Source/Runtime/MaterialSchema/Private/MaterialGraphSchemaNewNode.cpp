#include "MaterialNodeNames.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <MaterialSchema/MaterialBackgroundLayer.h>
#include <MaterialSchema/MaterialFunctionPinName.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialParameterName.h>
#include <MaterialSchema/MaterialReroute.h>
#include <MaterialSchema/Nodes/Custom/CustomInput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputPinType.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionInputProperties.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.generated.h>
#include <MaterialSchema/Nodes/Switches/SwitchInput.generated.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.generated.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>

// 메뉴로 만드는 새 노드의 속성이다(Docs/Design/MaterialEditor 5.8절 ME1e 세부 2 — UE
// UMaterialEditingLibrary::CreateMaterialExpressionEx, MaterialEditingLibrary.cpp:680–810).
namespace rocks::material {

namespace {

// 파라미터 이름 필드와 식별 필드다(19.13.2절 — UE ParameterName·ExpressionGUID).
constexpr StringView ParameterNameField = "parameterName";
constexpr StringView ParameterIdField = "parameterId";
// 이름이 없을 때의 파라미터 기본 이름이다(UE UMaterialExpressionParameter::ParameterDefaultName).
constexpr StringView ParameterDefaultName = "Param";
// 함수 입출력 노드의 식별 필드다(UE FunctionInput·FunctionOutput Id — ConditionallyGenerateId).
constexpr StringView FunctionIdField = "id";
constexpr StringView FunctionInputTypeField = "inputType";

// 재경유 선언의 이름과 색 필드다(UE Name·NodeColor).
constexpr StringView RerouteNameField = "name";
constexpr StringView RerouteColorField = "nodeColor";

// UE가 "가장 흔한 쓰임"으로 새 노드에서 켜는 bool 칸이다(기본값은 기존 콘텐츠 때문에 바꾸지 않는다
// — MaterialEditingLibrary.cpp ComponentMask R·G, StaticComponentMaskParameter DefaultR).
struct MaterialNewNodeBool {
    StringView type;
    StringView field;
};

constexpr MaterialNewNodeBool NewNodeBools[] = {
    {"Material.ComponentMask", "r"},
    {"Material.ComponentMask", "g"},
    {"Material.StaticComponentMaskParameter", "defaultR"},
};

// 새 노드가 처음 갖는 배열 원소다(MaterialSystem 14장 E15 — UE 식 생성자). 원소는 기본값이다.
struct MaterialNewNodeElements {
    StringView type;
    StringView field;
    const TypeSchema& (*element)() noexcept;
    uint32 count = 0;
};

// Custom·Switch는 이름 없는 입력 하나, Operator는 항 수(UE Arity 2)만큼이다.
constexpr MaterialNewNodeElements NewNodeElements[] = {
    {"Material.CustomHlsl", "inputs", &GeneratedType<CustomInput>::Schema, 1},
    {"Material.Switch", "inputs", &GeneratedType<SwitchInput>::Schema, 1},
    {"Material.Operator", "dynamicInputs", &GeneratedType<OperatorInput>::Schema, 2},
};

// 배경 레이어 하나를 갖는 레이어 노드와 그 필드다.
constexpr StringView LayerNodeTypes[] = {"Material.AttributeLayers", "Material.LayerStack"};
constexpr StringView DefaultLayersField = "defaultLayers";

// UE는 새 TransformPosition을 Local → World로 만든다(CreateMaterialExpressionEx).
constexpr StringView TransformPositionType = "Material.TransformPosition";
constexpr StringView TransformDestinationField = "transformType";

// DynamicParameter의 출력 이름 넷과 기본값이다. 같은 번호의 노드끼리 값이 같아야 한다.
constexpr StringView DynamicParameterType = "Material.DynamicParameter";
constexpr StringView DynamicParameterIndexField = "parameterIndex";
constexpr StringView DynamicParameterNamesField = "paramNames";
constexpr StringView DynamicParameterValueField = "defaultValue";
constexpr usize DynamicParameterNameCount = 4;
constexpr StringView DynamicParameterNames[DynamicParameterNameCount] = {"Param1", "Param2",
                                                                         "Param3", "Param4"};
// 새 노드의 번호다(속성 기본값).
constexpr int64 NewDynamicParameterIndex = 0;

// 같은 종류가 아니어도 이름이 겹치는 파라미터 짝이다(UE HasClassAndNameCollision 재정의 —
// ScalarParameter는 아틀라스 위치로 쓰는 CurveAtlasRowParameter와, VectorParameter는 채널
// 마스크로 쓰는 ChannelMaskParameter와 겹친다. MaterialExpressions.cpp:8170·8573).
struct MaterialParameterCollisionPair {
    StringView first;
    StringView second;
};

constexpr MaterialParameterCollisionPair ParameterCollisionPairs[] = {
    {"Material.ScalarParameter", "Material.CurveAtlasRowParameter"},
    {"Material.VectorParameter", "Material.ChannelMaskParameter"},
};

// 새 노드에서 id와 겹치지 않는 이름을 받는 함수 입출력 종류인지다(UE
// ConditionallyGenerateId(true)·ValidateName).
bool IsFunctionPinType(StringView type) noexcept {
    return !MaterialFunctionPinNameField(type).IsEmpty();
}

// 새 노드 종류 created와 문서 노드 종류 existing의 파라미터 이름이 겹칠 수 있는지다(UE 기본
// 같은 클래스 + 위 짝).
bool ParameterTypesCollide(StringView created, StringView existing) noexcept {
    if (created == existing) {
        return true;
    }

    for (const MaterialParameterCollisionPair& pair : ParameterCollisionPairs) {
        if ((pair.first == created && pair.second == existing) ||
            (pair.first == existing && pair.second == created)) {
            return true;
        }
    }

    return false;
}

// 문서 전체(모든 그래프)에서 created 종류와 겹치는 노드의 파라미터 이름을 names에 모은다. 읽지
// 못하는 노드(손상·다른 schema 판)는 오류다 — 겹침을 모르는 채 이름을 정하지 않는다.
Result<void> CollectParameterNames(const nodegraph::GraphReadView& view,
                                   const MaterialNodeCatalog& catalog, StringView created,
                                   Allocator& allocator, Array<String>& names) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const MaterialNodeDefinition* existing = catalog.Find(node.type);
            if (existing == nullptr || existing->propertiesSchema == nullptr ||
                !ParameterTypesCollide(created, existing->type)) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(), existing->propertiesSchema());
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            auto name = reader.Value().ReadText(ParameterNameField);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            String copied(allocator);
            if (auto appended = copied.TryAppend(name.Value()); !appended) {
                return appended;
            }

            if (auto pushed = names.TryPushBack(Move(copied)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 새 노드의 첫 배열 원소를 쓴다.
Result<void> WriteNewNodeElements(StringView type, Allocator& allocator,
                                  nodegraph::NodePropertyWriter& writer) noexcept {
    for (const MaterialNewNodeElements& entry : NewNodeElements) {
        if (entry.type != type) {
            continue;
        }

        const TypeSchema& element = entry.element();
        Array<Array<uint8>> items(allocator);
        for (uint32 index = 0; index < entry.count; ++index) {
            auto bytes = nodegraph::NodePropertyWriter(allocator, element).Finish();
            if (!bytes) {
                return Result<void>::Failure(bytes.Error());
            }

            if (auto pushed = items.TryPushBack(Move(bytes.Value())); !pushed) {
                return pushed;
            }
        }

        if (auto written = writer.WriteRecordArray(entry.field, element, items.View()); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// 새 레이어 노드의 배경 레이어를 쓴다. 함수는 비어 있다(UE FMaterialLayersFunctions::
// AddDefaultBackgroundLayer).
Result<void> WriteBackgroundLayer(Allocator& allocator,
                                  nodegraph::NodePropertyWriter& writer) noexcept {
    const TypeSchema& layerSchema = GeneratedType<LayerStackLayer>::Schema();
    nodegraph::NodePropertyWriter layer(allocator, layerSchema);
    Result<void> written = layer.WriteGuid("layerId", MaterialBackgroundLayerId);
    if (written) {
        written = layer.WriteText("displayName", MaterialBackgroundLayerName);
    }

    auto record = written ? layer.Finish() : Result<Array<uint8>>::Failure(written.Error());
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    const TypeSchema& stackSchema = GeneratedType<LayerStackDefaults>::Schema();
    nodegraph::NodePropertyWriter stack(allocator, stackSchema);
    if (auto listed = stack.WriteRecordArray("layers", layerSchema,
                                             Span<const Array<uint8>>(&record.Value(), 1));
        !listed) {
        return listed;
    }

    auto bytes = stack.Finish();
    return bytes ? writer.WriteRecord(DefaultLayersField, stackSchema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

// 번호가 새 노드와 같은 DynamicParameter가 문서에 있으면 그 이름과 기본값을 옮긴다(UE
// UpdateDynamicParameterProperties). 노드는 그래프에 id 순서로 놓이므로 여럿이면 id가 가장 앞선
// 것이다(UE는 먼저 만든 것 — 같은 번호의 노드는 값이 같아야 하므로 정상 문서에서는 같다). 적지 않은
// 이름은 기본 이름이다.
Result<void> WriteDynamicParameter(const nodegraph::GraphReadView& view,
                                   const MaterialNodeCatalog& catalog, Allocator& allocator,
                                   nodegraph::NodePropertyWriter& writer) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const MaterialNodeDefinition* existing = catalog.Find(node.type);
            if (existing == nullptr || existing->type != DynamicParameterType) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(), existing->propertiesSchema());
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            auto index =
                reader.Value().ReadInteger(DynamicParameterIndexField, NewDynamicParameterIndex);
            if (!index) {
                return Result<void>::Failure(index.Error());
            }

            if (index.Value() != NewDynamicParameterIndex) {
                continue;
            }

            if (auto copied = writer.CopyField(DynamicParameterValueField, reader.Value());
                !copied) {
                return copied;
            }

            Array<StringView> recorded(allocator);
            if (auto read = reader.Value().ReadTextArray(DynamicParameterNamesField, recorded);
                !read) {
                return read;
            }

            StringView names[DynamicParameterNameCount];
            for (usize slot = 0; slot < DynamicParameterNameCount; ++slot) {
                names[slot] = slot < recorded.Size() ? recorded[slot] : DynamicParameterNames[slot];
            }

            return writer.WriteTextArray(DynamicParameterNamesField, names);
        }
    }

    return writer.WriteTextArray(DynamicParameterNamesField, DynamicParameterNames);
}

// 새 선언의 겹치지 않는 이름과 무작위 색을 쓴다(UE UMaterialExpressionNamedRerouteDeclaration::
// PostEditChangeProperty·PostCopyNode의 MakeNameUnique, 생성자의 MakeRandomColor).
Result<void> WriteNewReroute(const nodegraph::GraphReadView& view,
                             const MaterialNodeDefinition& definition,
                             nodegraph::GraphIdSource& ids, Allocator& allocator,
                             nodegraph::NodePropertyWriter& writer) noexcept {
    StringView base;
    for (const MaterialPropertyTextDefault& entry : definition.textDefaults) {
        if (entry.field == RerouteNameField) {
            base = entry.text;
        }
    }

    Array<MaterialRerouteDeclaration> declarations(allocator);
    if (auto collected = CollectMaterialReroutes(view, allocator, declarations); !collected) {
        return collected;
    }

    StringBuilder<> name(allocator);
    if (auto made = MakeMaterialRerouteName(declarations.View(), Guid{}, base, allocator, name);
        !made) {
        return made;
    }

    if (auto written = writer.WriteText(RerouteNameField, name.View()); !written) {
        return written;
    }

    const auto seed = ids.Next();
    if (!seed) {
        return Result<void>::Failure(seed.Error());
    }

    const LinearColor color = MaterialRerouteColor(seed.Value());
    const TypeSchema& schema = GeneratedType<LinearColor>::Schema();
    nodegraph::NodePropertyWriter record(allocator, schema);

    struct Channel {
        StringView field;
        float value = 0.0f;
    };

    const Channel channels[] = {{"r", color.r}, {"g", color.g}, {"b", color.b}, {"a", color.a}};
    for (const Channel& channel : channels) {
        if (auto written = record.WriteFloat(channel.field, channel.value); !written) {
            return written;
        }
    }

    auto bytes = record.Finish();
    return bytes ? writer.WriteRecord(RerouteColorField, schema, bytes.Value().View())
                 : Result<void>::Failure(bytes.Error());
}

} // namespace

Result<void> MakeMaterialParameterName(const nodegraph::GraphReadView& view,
                                       const MaterialNodeCatalog& catalog, StringView type,
                                       StringView base, Span<const String> taken,
                                       Allocator& allocator, StringBuilder<>& out) noexcept {
    const auto name = view.Registry().Names().TryFind(type);
    const MaterialNodeDefinition* definition = name ? catalog.Find(name.Value()) : nullptr;
    if (definition == nullptr || !HasNodeFlag(definition->flags, MaterialNodeFlags::Parameter)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (base.IsEmpty()) {
        base = ParameterDefaultName;
        for (const MaterialPropertyTextDefault& entry : definition->textDefaults) {
            if (entry.field == ParameterNameField) {
                base = entry.text;
            }
        }
    }

    Array<String> names(allocator);
    if (auto collected = CollectParameterNames(view, catalog, definition->type, allocator, names);
        !collected) {
        return collected;
    }

    for (const String& other : taken) {
        String copied(allocator);
        if (auto appended = copied.TryAppend(other.View()); !appended) {
            return appended;
        }

        if (auto pushed = names.TryPushBack(Move(copied)); !pushed) {
            return pushed;
        }
    }

    return nodegraph::MakeUniqueNodeName(names.View(), base, out);
}

Result<void> MaterialGraphSchema::WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                                         const nodegraph::NodeTypeDescriptor& type,
                                                         nodegraph::GraphIdSource* ids,
                                                         Allocator& allocator,
                                                         Array<uint8>& out) const noexcept {
    out.Clear();
    const MaterialNodeDefinition* definition = catalog_.Find(type.type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    const TypeSchema& schema = definition->propertiesSchema();
    nodegraph::NodePropertyWriter writer(allocator, schema);
    const bool parameter = HasNodeFlag(definition->flags, MaterialNodeFlags::Parameter);
    // 파라미터 이름은 겹침 피하기를 거쳐 따로 쓴다(문서에 넣는 노드만 — ids가 있을 때).
    const bool uniqueName = parameter && ids != nullptr;
    const bool isNewReroute =
        ids != nullptr && definition->type == MaterialRerouteDeclarationNodeTypeName;
    const StringView functionName =
        ids != nullptr ? MaterialFunctionPinNameField(definition->type) : StringView();
    for (const MaterialPropertyTextDefault& entry : definition->textDefaults) {
        if ((uniqueName && entry.field == ParameterNameField) ||
            (isNewReroute && entry.field == RerouteNameField) ||
            (!functionName.IsEmpty() && entry.field == functionName)) {
            continue;
        }

        if (auto written = writer.WriteText(entry.field, entry.text); !written) {
            return written;
        }
    }

    if (uniqueName) {
        StringBuilder<> name(allocator);
        if (auto made = MakeMaterialParameterName(view, catalog_, definition->type, StringView(),
                                                  {}, allocator, name);
            !made) {
            return made;
        }

        if (auto written = writer.WriteText(ParameterNameField, name.View()); !written) {
            return written;
        }

        auto id = ids->Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto written = writer.WriteGuid(ParameterIdField, id.Value()); !written) {
            return written;
        }
    }

    if (isNewReroute) {
        if (auto written = WriteNewReroute(view, *definition, *ids, allocator, writer); !written) {
            return written;
        }
    }

    if (!functionName.IsEmpty()) {
        StringBuilder<> name(allocator);
        if (auto made = MakeMaterialFunctionPinName(view, catalog_, definition->type, {}, Guid{},
                                                    {}, allocator, name);
            !made) {
            return made;
        }

        if (auto written = writer.WriteText(functionName, name.View()); !written) {
            return written;
        }

        auto id = ids->Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto written = writer.WriteGuid(FunctionIdField, id.Value()); !written) {
            return written;
        }
    }

    for (const MaterialNewNodeBool& entry : NewNodeBools) {
        if (entry.type != definition->type) {
            continue;
        }

        if (auto written = writer.WriteBool(entry.field, true); !written) {
            return written;
        }
    }

    if (auto written = WriteNewNodeElements(definition->type, allocator, writer); !written) {
        return written;
    }

    for (const StringView layered : LayerNodeTypes) {
        if (layered != definition->type) {
            continue;
        }

        if (auto written = WriteBackgroundLayer(allocator, writer); !written) {
            return written;
        }
    }

    if (definition->type == TransformPositionType) {
        if (auto written =
                writer.WriteEnum(TransformDestinationField, PositionTransformSpace::World);
            !written) {
            return written;
        }
    }

    if (definition->type == DynamicParameterType) {
        // 시험 노드와 되돌리기 기준(ids null)은 문서를 보지 않는다.
        auto written = ids != nullptr ? WriteDynamicParameter(view, catalog_, allocator, writer)
                                      : writer.WriteTextArray(DynamicParameterNamesField,
                                                              DynamicParameterNames);
        if (!written) {
            return written;
        }
    }

    if (ids != nullptr && definition->newProperties != nullptr) {
        if (auto written = definition->newProperties(writer, *ids, allocator); !written) {
            return written;
        }
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Result<void>::Success();
}

Result<void> MaterialGraphSchema::FitNewNodeToPin(const nodegraph::NodeTypeDescriptor& type,
                                                  const nodegraph::PinDescriptor& from,
                                                  Allocator& allocator,
                                                  Array<uint8>& properties) const noexcept {
    const MaterialNodeDefinition* definition = catalog_.Find(type.type);
    if (definition == nullptr || definition->type != MaterialFunctionInputNodeTypeName ||
        from.type >= MaterialPinTypeCount) {
        return Result<void>::Success();
    }

    const Optional<FunctionInputType> fitting =
        FunctionInputTypeForPin(static_cast<MaterialPinType>(from.type));
    if (!fitting) {
        return Result<void>::Success();
    }

    const TypeSchema& schema = GeneratedType<FunctionInputProperties>::Schema();
    auto reader = nodegraph::NodePropertyReader::Open(allocator, properties.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    const StringView changed[] = {FunctionInputTypeField};
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), changed); !copied) {
        return copied;
    }

    if (auto written = writer.WriteEnum(FunctionInputTypeField, *fitting); !written) {
        return written;
    }

    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    properties = Move(bytes.Value());
    return Result<void>::Success();
}

Span<const StringView>
MaterialGraphSchema::NodeIdentityFields(const nodegraph::NodeTypeDescriptor& type) const noexcept {
    // WriteNewNodeProperties가 ids로 정하는 필드다.
    static constexpr StringView ParameterFields[] = {ParameterNameField, ParameterIdField};
    static constexpr StringView InputFields[] = {"inputName", FunctionIdField};
    static constexpr StringView OutputFields[] = {"outputName", FunctionIdField};
    static constexpr StringView RerouteFields[] = {RerouteNameField, RerouteColorField};
    const MaterialNodeDefinition* definition = catalog_.Find(type.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return {};
    }

    if (HasNodeFlag(definition->flags, MaterialNodeFlags::Parameter)) {
        return ParameterFields;
    }

    if (definition->type == MaterialRerouteDeclarationNodeTypeName) {
        return RerouteFields;
    }

    if (!IsFunctionPinType(definition->type)) {
        return {};
    }

    return definition->type == MaterialFunctionInputNodeTypeName
               ? Span<const StringView>(InputFields)
               : Span<const StringView>(OutputFields);
}

} // namespace rocks::material
