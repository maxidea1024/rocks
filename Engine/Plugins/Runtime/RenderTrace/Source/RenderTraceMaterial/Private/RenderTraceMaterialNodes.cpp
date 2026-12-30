#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialCustomOutputKind.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialPinType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <RenderTraceMaterial/RenderTraceMaterialNodes.h>
#include <RenderTraceMaterial/RenderTracePhysicalMaterialInput.generated.h>
#include <RenderTraceMaterial/RenderTracePhysicalMaterialOutputProperties.generated.h>

// RenderTrace.PhysicalMaterialOutput의 정의와 핀이다(Docs/Design/MaterialSystem 21.4절). 입력 수,
// 빈 재질, 연결 없는 입력은 번역의 공통 규칙이 진단하므로 노드의 검사는 없다.
namespace rocks {

namespace {

constexpr StringView RenderTraceMenuCategory = "Render Trace";
constexpr StringView RenderTraceInputsField = "inputs";
constexpr StringView RenderTraceMaterialField = "inputs[].physicalMaterial";
constexpr StringView RenderTraceMaterialPinPrefix = "M_";
// 출력 하나의 성분 수다(재질의 값).
constexpr uint8 RenderTraceOutputWidth = 1;

// inputs의 원소마다 float 핀 하나다. 키가 원소의 id라서 순서를 옮겨도 연결이 남는다. 물리 재질의
// 이름은 에셋을 읽어야 안다. 핀 계산은 에셋을 읽지 않으므로 이름은 번호다(지형 출력과 같다).
// 편집기는 에셋의 이름을 보인다(MaterialPinElementField::assetField).
Result<void> AddRenderTraceInputPin(const nodegraph::DynamicPinsInput& input,
                                    nodegraph::PinList& out, Guid id, usize index) noexcept {
    if (id == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto key = material::MaterialGuidPinKey(input.names, RenderTraceMaterialPinPrefix, id);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    SystemAllocator scratch;
    StringBuilder<> number(scratch);
    number << static_cast<uint32>(index + 1);
    if (auto status = number.Status(); !status) {
        return status;
    }

    nodegraph::PinDescriptor pin = nodegraph::InputPin(
        key.Value(), material::ToPinTypeId(material::MaterialPinType::Float1), StringView());
    pin.valuePolicy = nodegraph::PinValuePolicy::Hidden;
    const StringView name[] = {"Input ", number.View()};
    return out.AddWithName(pin, name);
}

Result<void> RenderTraceOutputPins(const nodegraph::DynamicPinsInput& input,
                                   nodegraph::PinList& out) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, input.node.properties.bytes.View(),
        GeneratedType<RenderTracePhysicalMaterialOutputProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto list = reader.Value().OpenStructArray(
        RenderTraceInputsField, GeneratedType<RenderTracePhysicalMaterialInput>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto item = list.Value().Element(index);
        auto id = item ? item.Value().ReadGuid("id", Guid{}) : Result<Guid>::Failure(item.Error());
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto added = AddRenderTraceInputPin(input, out, id.Value(), index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

constexpr material::MaterialAssetReferenceField RenderTraceReferences[] = {
    {RenderTraceMaterialField, material::MaterialAssetReferenceRole::PhysicalMaterial,
     &GeneratedType<RenderTracePhysicalMaterialInput>::Schema},
};

constexpr material::MaterialPinElementField RenderTraceElements[] = {
    {.field = RenderTraceInputsField,
     .elementSchema = &GeneratedType<RenderTracePhysicalMaterialInput>::Schema,
     .assetField = "physicalMaterial",
     .pinPrefix = RenderTraceMaterialPinPrefix},
};

constexpr material::MaterialNodeDefinition RenderTraceNodeDefinitions[] = {
    material::MaterialNode(RenderTracePhysicalMaterialOutputNodeType)
        .Properties(&GeneratedType<RenderTracePhysicalMaterialOutputProperties>::Schema)
        .DynamicPins(&RenderTraceOutputPins)
        .AssetReferences(RenderTraceReferences)
        .PinElements(RenderTraceElements)
        .Menu("Physical Material Output", RenderTraceMenuCategory, "Surface",
              "Outputs one value per physical material. A render trace returns the physical "
              "material with the largest value."),
};
constexpr Span<const material::MaterialNodeDefinition> RenderTraceNodeLists[] = {
    RenderTraceNodeDefinitions};

constexpr material::MaterialCustomOutputKind RenderTraceCustomOutputs[] = {
    material::MaterialDynamicCustomOutput(RenderTracePhysicalMaterialOutputNodeType,
                                          RenderTracePhysicalMaterialOutputName,
                                          "RENDER_TRACE_PHYSICAL_MATERIAL", RenderTraceOutputWidth,
                                          material::MaterialCustomOutputMissing::Error)
        .PhysicalMaterials(RenderTraceMaterialField),
};

} // namespace

material::MaterialNodeModuleDesc RenderTraceMaterialNodes(ModuleLease lease) noexcept {
    material::MaterialNodeModuleDesc desc;
    desc.name = "RenderTraceMaterial";
    desc.definitions = RenderTraceNodeLists;
    desc.customOutputs = RenderTraceCustomOutputs;
    desc.lease = Move(lease);
    return desc;
}

} // namespace rocks
