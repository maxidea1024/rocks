#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeAssets.h"

#include "EditorMaterialLog.h"
#include "Functions/MaterialCallGuard.h"
#include "Layers/MaterialLayerStackInputs.h"
#include "MaterialFunctionRelink.h"
#include "MaterialReferenceCell.h"
#include "Parameters/MaterialParameterList.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionBase.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <MaterialCompiler/MaterialFunctionCallPins.h>
#include <MaterialCompiler/MaterialTextureSamplerType.h>
#include <MaterialCook/MaterialTextureKind.h>
#include <MaterialCook/ReadMaterialTextureFacts.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallInput.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallOutput.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <Object/TypeRegistry.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

namespace rocks::editor {

namespace {

using material::IrTextureKind;
using material::MaterialAssetReference;
using material::MaterialAssetReferenceField;
using material::MaterialAssetReferenceRole;
using material::MaterialNodeDefinition;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

constexpr StringView NodeAssetIdField = "assetId";
constexpr StringView NodeAssetClassField = "expectedClass";
constexpr StringView NodeSamplerTypeField = "samplerType";
// 가상 텍스처가 정하는 노드 필드다.
constexpr StringView NodeVirtualContentField = "materialType";
constexpr StringView NodeVirtualAdaptiveField = "adaptive";
// 텍스처를 받는 입력 핀이다. 이어져 있으면 노드의 텍스처는 쓰이지 않는다.
constexpr StringView NodeTextureInput = "TextureObject";
constexpr StringView NodeFunctionInputsField = "inputs";
constexpr StringView NodeFunctionOutputsField = "outputs";
// 입출력 사본의 필드다.
constexpr StringView NodePinIdField = "id";
constexpr StringView NodePinInputNameField = "inputName";
constexpr StringView NodePinOutputNameField = "outputName";
constexpr StringView NodePinTypeField = "inputType";
constexpr StringView NodePinPreviewField = "usePreviewValueAsDefault";
// 함수 인스턴스 사슬의 한도다. 이만큼 이어지면 거절한다(순환 보호 — 쿠킹의 모으기와 같다).
constexpr uint32 MaxFunctionParents = 64;

// 한 모양의 텍스처만 받는 노드다(번역의 텍스처 검사와 같다). 없는 종류는 모든 모양을 받는다.
struct NodeTextureKind {
    StringView type;
    IrTextureKind kind;
};

constexpr NodeTextureKind NodeTextureKinds[] = {
    {"Material.TextureSampleParameter2D", IrTextureKind::Texture2D},
    {"Material.TextureSampleParameterSubUv", IrTextureKind::Texture2D},
    {"Material.AntialiasedTextureMask", IrTextureKind::Texture2D},
    {"Material.TextureSampleParameter2DArray", IrTextureKind::Texture2DArray},
    {"Material.TextureSampleParameterCube", IrTextureKind::TextureCube},
    {"Material.TextureSampleParameterCubeArray", IrTextureKind::TextureCubeArray},
    {"Material.TextureSampleParameterVolume", IrTextureKind::Texture3D},
};

bool NodeTakesTexture(StringView type, IrTextureKind kind) noexcept {
    for (const NodeTextureKind& entry : NodeTextureKinds) {
        if (entry.type == type) {
            return entry.kind == kind;
        }
    }

    return true;
}

// 에셋을 그래프에 놓으면 생기는 노드다.
struct DroppedAssetNode {
    MaterialAssetReferenceRole role;
    StringView type;
};

constexpr DroppedAssetNode DroppedAssetNodes[] = {
    {MaterialAssetReferenceRole::Function, material::MaterialFunctionCallNodeTypeName},
    {MaterialAssetReferenceRole::Texture, "Material.TextureSample"},
    {MaterialAssetReferenceRole::SparseVolumeTexture, "Material.SparseVolumeTextureSample"},
    {MaterialAssetReferenceRole::VirtualTexture, "Material.RuntimeVirtualTextureSample"},
    {MaterialAssetReferenceRole::Collection, "Material.ParameterCollectionValue"},
};

// 참조 field에 asset을 쓴다.
Result<void> WriteReference(Allocator& allocator, StringView field, AssetId asset,
                            StringView typeName, NodePropertyWriter& writer) noexcept {
    const TypeSchema& schema = GeneratedType<MaterialAssetReference>::Schema();
    NodePropertyWriter reference(allocator, schema);
    if (auto written = reference.WriteGuid(NodeAssetIdField, asset.value); !written) {
        return written;
    }

    if (auto written = reference.WriteText(NodeAssetClassField, typeName); !written) {
        return written;
    }

    auto record = reference.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    return writer.WriteRecord(field, schema, record.Value().View());
}

// except가 아닌 필드를 properties에서 writer로 옮긴다.
Result<void> CopyOtherFields(Allocator& allocator, const MaterialNodeDefinition& definition,
                             Span<const uint8> properties, Span<const StringView> except,
                             NodePropertyWriter& writer) noexcept {
    auto reader = NodePropertyReader::Open(allocator, properties, definition.propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return writer.CopyFieldsExcept(reader.Value(), except);
}

// 도는 호출이면 DependencyFailed다. 판정만 하고 거절을 적지 않는다.
Result<void> RefuseCycle(const Result<bool>& callsBack) noexcept {
    if (!callsBack) {
        return Result<void>::Failure(callsBack.Error());
    }

    return callsBack.Value() ? Result<void>::Failure(ErrorCode::DependencyFailed)
                             : Result<void>::Success();
}

Result<void> FinishProperties(const NodePropertyWriter& writer, Array<uint8>& properties) noexcept {
    auto record = writer.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    properties = Move(record.Value());
    return Result<void>::Success();
}

// properties가 정하는 동적 핀을 만들 수 있는지다. 함수의 핀 id가 겹치거나 0이거나 입력 종류를
// 모르거나 핀이 너무 많으면 실패다 — 그대로 문서에 쓰면 노드 전체가 거절된다.
Result<void> CheckCallPins(Allocator& allocator, NamePool& names,
                           const MaterialNodeDefinition& definition,
                           Span<const uint8> properties) noexcept {
    if (definition.dynamicPins == nullptr) {
        return Result<void>::Success();
    }

    // 함수 호출의 핀은 속성만으로 정해진다.
    const nodegraph::GraphDocument document(allocator);
    const nodegraph::Graph graph(allocator);
    nodegraph::GraphNode node(allocator);
    if (auto copied = node.properties.bytes.TryAppend(properties); !copied) {
        return copied;
    }

    nodegraph::PinList pins(allocator);
    return definition.dynamicPins(nodegraph::DynamicPinsInput{document, graph, node, names}, pins);
}

// 두 호출의 field 목록이 같은 핀을 같은 차례로 담는지다. 기본값을 적지 않은 Record도 있으므로
// 바이트가 아니라 값을 견준다.
Result<bool> HaveSamePinList(NodePropertyReader& left, NodePropertyReader& right, StringView field,
                             const TypeSchema& element, StringView nameField,
                             bool isInput) noexcept {
    auto leftList = left.OpenStructArray(field, element);
    auto rightList = right.OpenStructArray(field, element);
    if (!leftList || !rightList) {
        return Result<bool>::Failure(!leftList ? leftList.Error() : rightList.Error());
    }

    if (leftList.Value().Count() != rightList.Value().Count()) {
        return Result<bool>::Success(false);
    }

    const material::FunctionCallInput defaults;
    for (usize index = 0; index < leftList.Value().Count(); ++index) {
        auto leftPin = leftList.Value().Element(index);
        auto rightPin = rightList.Value().Element(index);
        if (!leftPin || !rightPin) {
            return Result<bool>::Failure(!leftPin ? leftPin.Error() : rightPin.Error());
        }

        auto leftId = leftPin.Value().ReadGuid(NodePinIdField, Guid{});
        auto rightId = rightPin.Value().ReadGuid(NodePinIdField, Guid{});
        auto leftName = leftPin.Value().ReadText(nameField);
        auto rightName = rightPin.Value().ReadText(nameField);
        if (!leftId || !rightId || !leftName || !rightName) {
            return Result<bool>::Failure(!leftId     ? leftId.Error()
                                         : !rightId  ? rightId.Error()
                                         : !leftName ? leftName.Error()
                                                     : rightName.Error());
        }

        if (!(leftId.Value() == rightId.Value()) || leftName.Value() != rightName.Value()) {
            return Result<bool>::Success(false);
        }

        if (!isInput) {
            continue;
        }

        const int64 type = static_cast<int64>(defaults.inputType);
        auto leftType = leftPin.Value().ReadInteger(NodePinTypeField, type);
        auto rightType = rightPin.Value().ReadInteger(NodePinTypeField, type);
        auto leftPreview =
            leftPin.Value().ReadBool(NodePinPreviewField, defaults.usePreviewValueAsDefault);
        auto rightPreview =
            rightPin.Value().ReadBool(NodePinPreviewField, defaults.usePreviewValueAsDefault);
        if (!leftType || !rightType || !leftPreview || !rightPreview) {
            return Result<bool>::Failure(!leftType      ? leftType.Error()
                                         : !rightType   ? rightType.Error()
                                         : !leftPreview ? leftPreview.Error()
                                                        : rightPreview.Error());
        }

        if (leftType.Value() != rightType.Value() || leftPreview.Value() != rightPreview.Value()) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// 두 호출 속성의 입출력 사본이 같은지다.
Result<bool> HaveSameCallPins(Allocator& allocator, const MaterialNodeDefinition& definition,
                              Span<const uint8> left, Span<const uint8> right) noexcept {
    auto leftReader = NodePropertyReader::Open(allocator, left, definition.propertiesSchema());
    auto rightReader = NodePropertyReader::Open(allocator, right, definition.propertiesSchema());
    if (!leftReader || !rightReader) {
        return Result<bool>::Failure(!leftReader ? leftReader.Error() : rightReader.Error());
    }

    const auto inputs = HaveSamePinList(
        leftReader.Value(), rightReader.Value(), NodeFunctionInputsField,
        GeneratedType<material::FunctionCallInput>::Schema(), NodePinInputNameField, true);
    if (!inputs || !inputs.Value()) {
        return inputs ? Result<bool>::Success(false) : Result<bool>::Failure(inputs.Error());
    }

    return HaveSamePinList(leftReader.Value(), rightReader.Value(), NodeFunctionOutputsField,
                           GeneratedType<material::FunctionCallOutput>::Schema(),
                           NodePinOutputNameField, false);
}

// 그래프를 가진 함수 객체의 문서를 use에 넘긴다. 오류: 함수가 사라짐, use의 오류.
template <class Use>
Result<void> WithFunctionGraph(EditorPackageSet& packages, ObjectHandle function,
                               Use&& use) noexcept {
    auto borrow = packages.Registry().Resolve<MaterialFunction>(packages.Access(), function);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialFunction*>::Failure(borrow.Error());
    return pointer ? use(pointer.Value()->graph) : Result<void>::Failure(pointer.Error());
}

// 함수들이 주는 입력을 가리는 값이다(0이 아니다). 이름의 대소문자는 가리지 않는다.
Result<uint64> HashLayerStackInputs(NamePool& names,
                                    Span<const material::LayerStackInput> inputs) noexcept {
    uint64 hash = 1;
    for (const material::LayerStackInput& input : inputs) {
        uint64 name = 0;
        if (!input.inputName.IsNone()) {
            const auto text = names.Acquire(input.inputName);
            if (!text) {
                return Result<uint64>::Failure(text.Error());
            }

            name = HashStringBytesIgnoringAsciiCase(text.Value().View());
        }

        hash = HashCombine(hash, HashCombine(name, static_cast<uint64>(input.inputType)));
    }

    return Result<uint64>::Success(hash != 0 ? hash : 1);
}

} // namespace

const MaterialAssetReferenceField*
MaterialNodeAssets::FilledReference(const MaterialNodeDefinition* definition) noexcept {
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return nullptr;
    }

    for (const MaterialAssetReferenceField& reference : definition->assetReferences) {
        // 배열 원소의 참조는 새 노드에 채울 자리가 없다.
        if (reference.elementSchema != nullptr) {
            continue;
        }

        if (reference.role == MaterialAssetReferenceRole::Texture ||
            reference.role == MaterialAssetReferenceRole::VirtualTexture ||
            reference.role == MaterialAssetReferenceRole::Function ||
            reference.role == MaterialAssetReferenceRole::Collection) {
            return &reference;
        }
    }

    return nullptr;
}

Result<Optional<TypeLease>> MaterialNodeAssets::AcquireAssetType(AssetId asset) noexcept {
    using Out = Result<Optional<TypeLease>>;
    auto entry = sources_.index.FindById(asset);
    if (!entry || entry.Value()->duplicateId) {
        return !entry && entry.Error() == ErrorCode::OutOfMemory ? Out::Failure(entry.Error())
                                                                 : Out::Success({});
    }

    auto type = sources_.packages.Registry().Types().Acquire(entry.Value()->type);
    if (!type) {
        return type.Error() == ErrorCode::OutOfMemory ? Out::Failure(type.Error())
                                                      : Out::Success({});
    }

    return Out::Success(Optional<TypeLease>(Move(type.Value())));
}

Result<bool> MaterialNodeAssets::Fits(const MaterialNodeDefinition& definition,
                                      const MaterialAssetReferenceField& reference, AssetId asset,
                                      StringView& typeName) noexcept {
    // 고른 뒤 사라졌거나 id가 겹친 에셋은 넣지 않는다.
    auto acquired = AcquireAssetType(asset);
    if (!acquired) {
        return Result<bool>::Failure(acquired.Error());
    }

    if (!acquired.Value() || !acquired.Value()->IsA(MaterialReferenceAssetType(reference))) {
        return Result<bool>::Success(false);
    }

    const TypeLease& type = *acquired.Value();

    if (reference.role == MaterialAssetReferenceRole::Texture) {
        IrTextureKind kind = IrTextureKind::Texture2D;
        if (!MaterialTextureKindOf(type, kind) || !NodeTakesTexture(definition.type, kind)) {
            return Result<bool>::Success(false);
        }
    }

    const TypeSchema& schema = type.Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    typeName = StringView(name.Data(), name.Size());
    return Result<bool>::Success(true);
}

Result<ObjectHandle> MaterialNodeAssets::OpenAsset(AssetId asset) noexcept {
    EditorPackageSet& packages = sources_.packages;
    if (sources_.applied != nullptr && !(asset == sources_.edited)) {
        auto applied = sources_.applied->OpenApplied(asset);
        if (!applied) {
            return applied;
        }

        if (!applied.Value().IsNull()) {
            return packages.Registry().FindChild(packages.Access(), applied.Value(), StringView());
        }
    }

    Array<EditorWarning> warnings(allocator_);
    auto package = packages.Open(asset, &warnings);
    for (const EditorWarning& warning : warnings) {
        Log::Warning(LogEditorMaterial, "Opening asset {Asset} for a material node reported {Code}",
                     asset.value, AssetDiagnosticName(warning.diagnostic.code));
    }

    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return packages.Registry().FindChild(packages.Access(), package.Value(), StringView());
}

Result<AssetId> MaterialNodeAssets::ReadReference(nodegraph::NodePropertyReader& properties,
                                                  StringView field) noexcept {
    auto reference = properties.OpenStruct(field, GeneratedType<MaterialAssetReference>::Schema());
    if (!reference) {
        return Result<AssetId>::Failure(reference.Error());
    }

    auto asset = reference.Value().ReadGuid(NodeAssetIdField, Guid{});
    return asset ? Result<AssetId>::Success(AssetId{asset.Value()})
                 : Result<AssetId>::Failure(asset.Error());
}

Result<AssetId> MaterialNodeAssets::ReadNodeReference(const MaterialNodeDefinition& definition,
                                                      StringView field,
                                                      Span<const uint8> properties) noexcept {
    auto reader = NodePropertyReader::Open(allocator_, properties, definition.propertiesSchema());
    return reader ? ReadReference(reader.Value(), field) : Result<AssetId>::Failure(reader.Error());
}

Result<Optional<material::SamplerType>>
MaterialNodeAssets::ReadSamplerType(AssetId texture) noexcept {
    using Out = Result<Optional<material::SamplerType>>;
    auto object = OpenAsset(texture);
    if (!object) {
        return Out::Failure(object.Error());
    }

    EditorPackageSet& packages = sources_.packages;
    material::MaterialTextureFacts facts;
    auto read = ReadMaterialTextureFacts(packages.Registry(), packages.Access(), texture.value,
                                         object.Value(), facts);
    if (!read) {
        return Out::Failure(read.Error());
    }

    return read.Value() ? Out::Success(MaterialTextureSamplerType(facts)) : Out::Success({});
}

Result<bool> MaterialNodeAssets::WriteSamplerType(AssetId texture,
                                                  NodePropertyWriter& writer) noexcept {
    const auto type = ReadSamplerType(texture);
    if (!type || !type.Value()) {
        return type ? Result<bool>::Success(false) : Result<bool>::Failure(type.Error());
    }

    if (auto written = writer.WriteEnum(NodeSamplerTypeField, *type.Value()); !written) {
        return Result<bool>::Failure(written.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> MaterialNodeAssets::WriteVirtualTexture(AssetId texture,
                                                     NodePropertyWriter& writer) noexcept {
    auto object = OpenAsset(texture);
    if (!object) {
        return Result<bool>::Failure(object.Error());
    }

    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    auto type = registry.AcquireType(access, object.Value());
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    if (!type.Value().IsA(TypeIdOf<RuntimeVirtualTexture>())) {
        return Result<bool>::Success(false);
    }

    auto borrow = registry.Resolve<RuntimeVirtualTexture>(access, object.Value());
    auto pointer =
        borrow ? borrow.Value().Get() : Result<RuntimeVirtualTexture*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<bool>::Failure(pointer.Error());
    }

    Result<void> written = writer.WriteEnum(NodeVirtualContentField, pointer.Value()->content);
    if (written) {
        // 에셋의 adaptive 페이지 테이블은 아직 없다(Docs/Design/VirtualTexture VT8).
        written = writer.WriteBool(NodeVirtualAdaptiveField, false);
    }

    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

Result<void> MaterialNodeAssets::CollectSamplerFixes(const nodegraph::GraphReadView& view,
                                                     Array<PropertyFix>& out) noexcept {
    out.Clear();
    const auto textureInput = view.Registry().Names().TryFind(NodeTextureInput);
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
            const MaterialAssetReferenceField* reference = FilledReference(definition);
            if (reference == nullptr || reference->role != MaterialAssetReferenceRole::Texture) {
                continue;
            }

            bool takesTexture = false;
            for (const nodegraph::GraphEdge& edge : view.EdgesInto(graph, node.id)) {
                takesTexture = takesTexture || (textureInput && edge.toPin == textureInput.Value());
            }

            if (takesTexture) {
                continue;
            }

            const Span<const uint8> properties = node.properties.bytes.View();
            auto reader =
                NodePropertyReader::Open(allocator_, properties, definition->propertiesSchema());
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            auto texture = ReadReference(reader.Value(), reference->field);
            auto used = reader.Value().ReadInteger(NodeSamplerTypeField, 0);
            if (!texture || !used) {
                return Result<void>::Failure(texture ? used.Error() : texture.Error());
            }

            if (texture.Value().IsNull()) {
                continue;
            }

            const auto expected = ReadSamplerType(texture.Value());
            if (!expected) {
                if (expected.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(expected.Error());
                }

                Log::Warning(LogEditorMaterial,
                             "The texture {Asset} could not be read ({Error}); the sampler type of "
                             "the {Node} node was not checked",
                             texture.Value(), ErrorCodeName(expected.Error()), definition->type);
                continue;
            }

            if (!expected.Value() || static_cast<int64>(*expected.Value()) == used.Value()) {
                continue;
            }

            PropertyFix fix(allocator_);
            fix.graph = graph.id;
            fix.node = node.id;
            NodePropertyWriter writer(allocator_, definition->propertiesSchema());
            const StringView replaced[] = {NodeSamplerTypeField};
            Result<void> made = writer.WriteEnum(NodeSamplerTypeField, *expected.Value());
            if (made) {
                made = CopyOtherFields(allocator_, *definition, properties, replaced, writer);
            }

            if (made) {
                made = FinishProperties(writer, fix.properties);
            }

            if (made) {
                made = out.TryPushBack(Move(fix));
            }

            if (!made) {
                return made;
            }
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> MaterialNodeAssets::OpenFunction(AssetId function) noexcept {
    auto object = OpenAsset(function);
    if (!object) {
        return object;
    }

    ObjectHandle source = object.Value();
    for (uint32 depth = 0; depth < MaxFunctionParents; ++depth) {
        auto parent = ReadFunctionParent(source);
        if (!parent) {
            return Result<ObjectHandle>::Failure(parent.Error());
        }

        if (parent.Value().IsNull()) {
            return Result<ObjectHandle>::Success(source);
        }

        source = parent.Value();
    }

    return Result<ObjectHandle>::Failure(ErrorCode::CapacityExceeded);
}

Result<ObjectHandle> MaterialNodeAssets::ReadFunctionParent(ObjectHandle function) noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    auto type = registry.AcquireType(access, function);
    if (!type) {
        return Result<ObjectHandle>::Failure(type.Error());
    }

    if (!type.Value().IsA(TypeIdOf<MaterialFunctionInstance>())) {
        return Result<ObjectHandle>::Success(ObjectHandle());
    }

    auto instance = registry.Resolve<MaterialFunctionInstance>(access, function);
    auto pointer = instance ? instance.Value().Get()
                            : Result<MaterialFunctionInstance*>::Failure(instance.Error());
    if (!pointer) {
        return Result<ObjectHandle>::Failure(pointer.Error());
    }

    // 부모가 없거나 사라졌으면 그래프를 알 수 없다.
    const ObjectHandle parent = pointer.Value()->parent.Handle();
    if (parent.IsNull()) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(sources_.packages, opens, sources_.applied, sources_.edited);
    return opener.Substitute(parent);
}

Result<void> MaterialNodeAssets::ReadFunctionChain(AssetId function, Array<AssetId>& out) noexcept {
    out.Clear();
    if (auto added = out.TryPushBack(function); !added) {
        return added;
    }

    auto source = OpenAsset(function);
    for (uint32 depth = 0; source && depth < MaxFunctionParents; ++depth) {
        source = ReadFunctionParent(source.Value());
        if (!source || source.Value().IsNull()) {
            break;
        }

        auto parent = sources_.packages.Registry().Resolve<MaterialFunctionBase>(
            sources_.packages.Access(), source.Value());
        auto pointer =
            parent ? parent.Value().Get() : Result<MaterialFunctionBase*>::Failure(parent.Error());
        if (!pointer) {
            source = Result<ObjectHandle>::Failure(pointer.Error());
            break;
        }

        if (auto added = out.TryPushBack(pointer.Value()->Id()); !added) {
            return added;
        }
    }

    // 열지 못한 까닭은 핀을 읽을 때 알린다.
    return !source && source.Error() == ErrorCode::OutOfMemory
               ? Result<void>::Failure(source.Error())
               : Result<void>::Success();
}

Result<void> MaterialNodeAssets::WriteFunctionPins(AssetId function,
                                                   NodePropertyWriter& writer) noexcept {
    if (function.IsNull()) {
        // 함수를 비웠으면 핀도 없다(기본값 — 쓰지 않는다).
        return Result<void>::Success();
    }

    auto source = OpenFunction(function);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    return WithFunctionGraph(sources_.packages, source.Value(),
                             [&](const nodegraph::GraphDocument& graph) noexcept -> Result<void> {
                                 return material::WriteMaterialFunctionCallPins(
                                     allocator_, *sources_.packages.Registry().Names(),
                                     sources_.catalog, graph, writer);
                             });
}

Result<void> MaterialNodeAssets::FillNew(const nodegraph::GraphNodePrepareArgs& args,
                                         Array<uint8>& properties) noexcept {
    const AssetId item{args.hostItem};
    if (item.IsNull()) {
        return FillSelected(args.type.type, properties, args.checking);
    }

    Result<void> filled = SetAsset(args.type.type, item, properties, args.checking);
    if (!filled && !args.checking) {
        Log::Error(LogEditorMaterial,
                   "The asset {Asset} could not be used ({Error}); no node was created", item.value,
                   ErrorCodeName(filled.Error()));
    }

    return filled;
}

Result<StringView> MaterialNodeAssets::DroppedNodeType(AssetId asset) noexcept {
    using Out = Result<StringView>;
    const auto type =
        asset.IsNull() ? Result<Optional<TypeLease>>::Success({}) : AcquireAssetType(asset);
    if (!type || !type.Value()) {
        return type ? Out::Success({}) : Out::Failure(type.Error());
    }

    for (const DroppedAssetNode& entry : DroppedAssetNodes) {
        if (type.Value()->IsA(MaterialReferenceRoleType(entry.role))) {
            return Out::Success(entry.type);
        }
    }

    return Out::Success({});
}

Result<bool> MaterialNodeAssets::TakesTexture(Name type, AssetId asset) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(type);
    const MaterialAssetReferenceField* reference = TextureReference(definition);
    if (reference == nullptr) {
        // 가상 텍스처는 텍스처 메뉴(Use Current Texture)에는 없지만 노드에 놓을 수 있다.
        const MaterialAssetReferenceField* filled = FilledReference(definition);
        if (filled != nullptr && filled->role == MaterialAssetReferenceRole::VirtualTexture) {
            reference = filled;
        }
    }

    StringView typeName;
    return reference == nullptr || asset.IsNull() ? Result<bool>::Success(false)
                                                  : Fits(*definition, *reference, asset, typeName);
}

Result<void> MaterialNodeAssets::SetAsset(Name type, AssetId asset, Array<uint8>& properties,
                                          bool checking) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(type);
    const MaterialAssetReferenceField* reference = FilledReference(definition);
    if (reference == nullptr) {
        reference = TextureReference(definition);
    }

    if (reference == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringView typeName;
    const auto fits = Fits(*definition, *reference, asset, typeName);
    if (!fits || !fits.Value()) {
        return Result<void>::Failure(!fits ? fits.Error() : ErrorCode::NotFound);
    }

    if (callGuard_ != nullptr && reference->role == MaterialAssetReferenceRole::Function) {
        if (auto allowed =
                checking ? RefuseCycle(callGuard_->CallsBack(asset)) : callGuard_->Check(asset);
            !allowed) {
            return allowed;
        }
    }

    return FillAsset(*definition, *reference, asset, typeName, properties);
}

Result<void> MaterialNodeAssets::FillSelected(Name type, Array<uint8>& properties,
                                              bool checking) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(type);
    const MaterialAssetReferenceField* reference = FilledReference(definition);
    if (reference == nullptr || sources_.browsing == nullptr) {
        return Result<void>::Success();
    }

    Array<AssetId> selected(allocator_);
    if (auto read = sources_.browsing->SelectedAssets(selected); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (!checking) {
            Log::Warning(LogEditorMaterial,
                         "The selected assets could not be read ({Error}); the new {Node} node is "
                         "left empty",
                         ErrorCodeName(read.Error()), definition->type);
        }

        return Result<void>::Success();
    }

    AssetId asset{};
    StringView typeName;
    for (const AssetId candidate : selected) {
        auto fits = Fits(*definition, *reference, candidate, typeName);
        if (!fits) {
            return Result<void>::Failure(fits.Error());
        }

        if (fits.Value() && callGuard_ != nullptr &&
            reference->role == MaterialAssetReferenceRole::Function) {
            // 고른 것이 여럿일 수 있으므로 거절하지 않고 건너뛴다.
            const auto back = callGuard_->CallsBack(candidate);
            if (!back) {
                return Result<void>::Failure(back.Error());
            }

            fits = Result<bool>::Success(!back.Value());
        }

        if (fits.Value()) {
            asset = candidate;
            break;
        }
    }

    if (asset.IsNull()) {
        return Result<void>::Success();
    }

    auto filled = FillAsset(*definition, *reference, asset, typeName, properties);
    if (filled || filled.Error() == ErrorCode::OutOfMemory) {
        return filled;
    }

    if (!checking) {
        Log::Warning(LogEditorMaterial,
                     "The selected asset {Asset} could not be used ({Error}); the new {Node} node "
                     "is left empty",
                     asset.value, ErrorCodeName(filled.Error()), definition->type);
    }

    return Result<void>::Success();
}

Result<void> MaterialNodeAssets::FillAsset(const MaterialNodeDefinition& definition,
                                           const MaterialAssetReferenceField& reference,
                                           AssetId asset, StringView typeName,
                                           Array<uint8>& properties) noexcept {
    NodePropertyWriter writer(allocator_, definition.propertiesSchema());
    const StringView textureFields[] = {reference.field, NodeSamplerTypeField};
    const StringView virtualTextureFields[] = {reference.field, NodeVirtualContentField,
                                               NodeVirtualAdaptiveField};
    const StringView functionFields[] = {reference.field, NodeFunctionInputsField,
                                         NodeFunctionOutputsField};
    const StringView assetFields[] = {reference.field};
    Span<const StringView> replaced = assetFields;
    if (reference.role == MaterialAssetReferenceRole::Texture) {
        replaced = textureFields;
        if (auto sampled = WriteSamplerType(asset, writer); !sampled) {
            return Result<void>::Failure(sampled.Error());
        }
    } else if (reference.role == MaterialAssetReferenceRole::VirtualTexture) {
        replaced = virtualTextureFields;
        if (auto described = WriteVirtualTexture(asset, writer); !described) {
            return Result<void>::Failure(described.Error());
        }
    } else if (reference.role == MaterialAssetReferenceRole::Function) {
        replaced = functionFields;
        if (auto written = WriteFunctionPins(asset, writer); !written) {
            return written;
        }
    }

    if (auto written = WriteReference(allocator_, reference.field, asset, typeName, writer);
        !written) {
        return written;
    }

    if (auto copied = CopyOtherFields(allocator_, definition, properties.View(), replaced, writer);
        !copied) {
        return copied;
    }

    Array<uint8> filled(allocator_);
    if (auto finished = FinishProperties(writer, filled); !finished) {
        return finished;
    }

    if (reference.role == MaterialAssetReferenceRole::Function) {
        if (auto checked = CheckCallPins(allocator_, *sources_.packages.Registry().Names(),
                                         definition, filled.View());
            !checked) {
            return checked;
        }
    }

    properties = Move(filled);
    return Result<void>::Success();
}

Result<void> MaterialNodeAssets::AdjustTexture(const MaterialNodeDefinition& definition,
                                               AssetId texture, Array<uint8>& properties) noexcept {
    NodePropertyWriter writer(allocator_, definition.propertiesSchema());
    auto sampled = WriteSamplerType(texture, writer);
    if (!sampled) {
        Log::Warning(LogEditorMaterial,
                     "The texture {Asset} could not be read ({Error}); the sampler type of the "
                     "{Node} node is unchanged",
                     texture.value, ErrorCodeName(sampled.Error()), definition.type);
        return Result<void>::Success();
    }

    if (!sampled.Value()) {
        return Result<void>::Success();
    }

    const StringView replaced[] = {NodeSamplerTypeField};
    if (auto copied = CopyOtherFields(allocator_, definition, properties.View(), replaced, writer);
        !copied) {
        return copied;
    }

    return FinishProperties(writer, properties);
}

Result<void> MaterialNodeAssets::AdjustVirtualTexture(const MaterialNodeDefinition& definition,
                                                      AssetId texture,
                                                      Array<uint8>& properties) noexcept {
    NodePropertyWriter writer(allocator_, definition.propertiesSchema());
    const auto described = WriteVirtualTexture(texture, writer);
    if (!described) {
        Log::Warning(LogEditorMaterial,
                     "The runtime virtual texture {Asset} could not be read ({Error}); the content "
                     "of the {Node} node is unchanged",
                     texture.value, ErrorCodeName(described.Error()), definition.type);
        return Result<void>::Success();
    }

    if (!described.Value()) {
        return Result<void>::Success();
    }

    const StringView replaced[] = {NodeVirtualContentField, NodeVirtualAdaptiveField};
    if (auto copied = CopyOtherFields(allocator_, definition, properties.View(), replaced, writer);
        !copied) {
        return copied;
    }

    return FinishProperties(writer, properties);
}

const MaterialAssetReferenceField*
MaterialNodeAssets::TextureReference(const MaterialNodeDefinition* definition) noexcept {
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return nullptr;
    }

    for (const MaterialAssetReferenceField& reference : definition->assetReferences) {
        if (reference.role == MaterialAssetReferenceRole::Texture ||
            reference.role == MaterialAssetReferenceRole::SparseVolumeTexture) {
            return &reference;
        }
    }

    return nullptr;
}

Result<Optional<IrTextureKind>> MaterialNodeAssets::TextureKind(AssetId texture) noexcept {
    using Out = Result<Optional<IrTextureKind>>;
    if (texture.IsNull()) {
        return Out::Success({});
    }

    auto type = AcquireAssetType(texture);
    if (!type) {
        return Out::Failure(type.Error());
    }

    IrTextureKind kind = IrTextureKind::Texture2D;
    return type.Value() && MaterialTextureKindOf(*type.Value(), kind)
               ? Out::Success(Optional<IrTextureKind>(kind))
               : Out::Success({});
}

Result<void> MaterialNodeAssets::MatchSampler(const MaterialNodeDefinition& definition,
                                              Array<uint8>& properties) noexcept {
    const MaterialAssetReferenceField* reference = FilledReference(&definition);
    if (reference == nullptr || reference->role != MaterialAssetReferenceRole::Texture) {
        return Result<void>::Success();
    }

    const auto texture = ReadNodeReference(definition, reference->field, properties.View());
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    return texture.Value().IsNull() ? Result<void>::Success()
                                    : AdjustTexture(definition, texture.Value(), properties);
}

bool MaterialNodeAssets::HasSelectedTexture() noexcept {
    Array<AssetId> selected(allocator_);
    if (sources_.browsing == nullptr || !sources_.browsing->SelectedAssets(selected)) {
        return false;
    }

    for (const AssetId asset : selected) {
        const auto type = AcquireAssetType(asset);
        if (type && type.Value() &&
            (type.Value()->IsA(MaterialReferenceRoleType(MaterialAssetReferenceRole::Texture)) ||
             type.Value()->IsA(
                 MaterialReferenceRoleType(MaterialAssetReferenceRole::SparseVolumeTexture)))) {
            return true;
        }
    }

    return false;
}

bool MaterialNodeAssets::TakesTexture(Name type) const noexcept {
    return TextureReference(sources_.catalog.Find(type)) != nullptr;
}

Result<bool> MaterialNodeAssets::UseSelectedTexture(Name type, Array<uint8>& properties) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(type);
    const MaterialAssetReferenceField* reference = TextureReference(definition);
    if (reference == nullptr || sources_.browsing == nullptr) {
        return Result<bool>::Success(false);
    }

    Array<AssetId> selected(allocator_);
    if (auto read = sources_.browsing->SelectedAssets(selected); !read) {
        return Result<bool>::Failure(read.Error());
    }

    for (const AssetId asset : selected) {
        StringView typeName;
        const auto fits = Fits(*definition, *reference, asset, typeName);
        if (!fits) {
            return Result<bool>::Failure(fits.Error());
        }

        if (fits.Value()) {
            const Result<void> filled =
                FillAsset(*definition, *reference, asset, typeName, properties);
            return filled ? Result<bool>::Success(true) : Result<bool>::Failure(filled.Error());
        }
    }

    return Result<bool>::Success(false);
}

Result<void> MaterialNodeAssets::RewriteFunctionPins(const MaterialNodeDefinition& definition,
                                                     AssetId function,
                                                     Array<uint8>& properties) noexcept {
    NodePropertyWriter writer(allocator_, definition.propertiesSchema());
    Result<void> made = WriteFunctionPins(function, writer);
    if (made) {
        const StringView replaced[] = {NodeFunctionInputsField, NodeFunctionOutputsField};
        made = CopyOtherFields(allocator_, definition, properties.View(), replaced, writer);
    }

    Array<uint8> rewritten(allocator_);
    if (made) {
        made = FinishProperties(writer, rewritten);
    }

    if (made) {
        made = CheckCallPins(allocator_, *sources_.packages.Registry().Names(), definition,
                             rewritten.View());
    }

    if (made) {
        properties = Move(rewritten);
    }

    return made;
}

Result<void> MaterialNodeAssets::AdjustFunction(const MaterialNodeDefinition& definition,
                                                AssetId function,
                                                Array<uint8>& properties) noexcept {
    const Result<void> made = RewriteFunctionPins(definition, function, properties);
    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The inputs and outputs of the material function {Asset} could not be used "
                   "({Error}); the function call is unchanged",
                   function.value, ErrorCodeName(made.Error()));
        return Result<void>::Failure(made.Error());
    }

    return Result<void>::Success();
}

Result<void> MaterialNodeAssets::CollectCalls(const nodegraph::GraphReadView& view,
                                              Array<FunctionCall>& out) noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            FunctionCall call(allocator_);
            call.graph = graph.id;
            call.node = node.id;
            const auto found = ReadCalledFunctions(node, call);
            if (!found) {
                if (found.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(found.Error());
                }

                continue;
            }

            if (!found.Value()) {
                continue;
            }

            if (auto added = out.TryPushBack(Move(call)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> MaterialNodeAssets::ReadCalledFunctions(const nodegraph::GraphNode& node,
                                                     FunctionCall& out) noexcept {
    using Out = Result<bool>;
    const Span<const uint8> properties = node.properties.bytes.View();
    const MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
    if (definition != nullptr && IsLayerStackNode(*definition)) {
        // 고른 것이 없는 Layer Stack도 낸다. 남은 입력이 있으면 비워야 한다.
        const auto read = ReadLayerStackFunctions(allocator_, properties, out.functions);
        return read ? Out::Success(true) : Out::Failure(read.Error());
    }

    const MaterialAssetReferenceField* reference = FilledReference(definition);
    if (reference == nullptr || reference->role != MaterialAssetReferenceRole::Function ||
        !HasMaterialNodeField(definition->propertiesSchema(), NodeFunctionInputsField)) {
        return Out::Success(false);
    }

    const auto function = ReadNodeReference(*definition, reference->field, properties);
    if (!function || function.Value().IsNull()) {
        return function ? Out::Success(false) : Out::Failure(function.Error());
    }

    const auto added = out.functions.TryPushBack(function.Value());
    return added ? Out::Success(true) : Out::Failure(added.Error());
}

Result<void> MaterialNodeAssets::CompareCallPins(const nodegraph::GraphReadView& view,
                                                 const Array<AssetId>& functions,
                                                 Array<CallPins>& out) noexcept {
    out.Clear();
    Array<FunctionCall> calls(allocator_);
    if (auto collected = CollectCalls(view, calls); !collected) {
        return collected;
    }

    const auto usesAny = [](const FunctionCall& call, const Array<AssetId>& of) noexcept {
        for (const AssetId function : call.functions) {
            if (of.Contains(function)) {
                return true;
            }
        }

        return false;
    };
    Array<AssetId> unreadable(allocator_);
    for (FunctionCall& call : calls) {
        if (!call.functions.IsEmpty() && !usesAny(call, functions)) {
            continue;
        }

        CallPins pins(allocator_);
        pins.call = Move(call);
        if (!usesAny(pins.call, unreadable)) {
            const nodegraph::Graph& graph = *view.FindGraph(pins.call.graph);
            const nodegraph::GraphNode& node = *view.FindNode(graph, pins.call.node);
            AssetId failed{};
            const Result<void> compared = ComparePins(view, graph, node, pins, failed);
            if (!compared && compared.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(compared.Error());
            }

            if (!compared && failed.IsNull()) {
                Log::Warning(LogEditorMaterial,
                             "The inputs of a {Node} node could not be updated ({Error}); they are "
                             "unchanged",
                             sources_.catalog.Find(node.type)->type,
                             ErrorCodeName(compared.Error()));
            } else if (!compared) {
                Log::Warning(LogEditorMaterial,
                             "The inputs and outputs of the material function {Asset} could not be "
                             "read ({Error}); the nodes that use it are unchanged",
                             failed.value, ErrorCodeName(compared.Error()));
                if (auto kept = unreadable.TryPushBack(failed); !kept) {
                    return kept;
                }
            }
        }

        if (auto added = out.TryPushBack(Move(pins)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialNodeAssets::ComparePins(const nodegraph::GraphReadView& view,
                                             const nodegraph::Graph& graph,
                                             const nodegraph::GraphNode& node, CallPins& out,
                                             AssetId& failed) noexcept {
    const MaterialNodeDefinition& definition = *sources_.catalog.Find(node.type);
    const Span<const uint8> properties = node.properties.bytes.View();
    Array<uint8> rewritten(allocator_);
    if (auto copied = rewritten.TryAppend(properties); !copied) {
        return copied;
    }

    if (IsLayerStackNode(definition)) {
        uint64 signature = 0;
        const auto changed =
            MatchLayerStack(definition, out.call.functions.View(), rewritten, signature, failed);
        if (!changed) {
            return Result<void>::Failure(changed.Error());
        }

        if (changed.Value()) {
            if (auto found = AppendLostLayerStackEdges(
                    allocator_, *sources_.packages.Registry().Names(), definition, rewritten.View(),
                    view.EdgesInto(graph, node.id), out.lostEdges);
                !found) {
                return found;
            }

            out.properties = Move(rewritten);
        }

        out.signature = signature;
        return Result<void>::Success();
    }

    const AssetId function = out.call.functions[0];
    failed = function;
    // 핀만 쓴 기록의 해시다(함수가 같으면 노드의 다른 속성과 무관하게 같다).
    NodePropertyWriter pins(allocator_, definition.propertiesSchema());
    Array<uint8> written(allocator_);
    Result<void> made = WriteFunctionPins(function, pins);
    if (made) {
        made = FinishProperties(pins, written);
    }

    if (made) {
        made = RewriteFunctionPins(definition, function, rewritten);
    }

    if (!made) {
        return made;
    }

    auto same = HaveSameCallPins(allocator_, definition, properties, rewritten.View());
    if (!same) {
        return Result<void>::Failure(same.Error());
    }

    const uint64 hash =
        HashStringBytes(StringView(reinterpret_cast<const char*>(written.Data()), written.Size()));
    out.signature = hash != 0 ? hash : 1;
    if (!same.Value()) {
        out.properties = Move(rewritten);
    }

    return Result<void>::Success();
}

Result<bool> MaterialNodeAssets::MatchLayerStack(const MaterialNodeDefinition& definition,
                                                 Span<const AssetId> functions,
                                                 Array<uint8>& properties, uint64& signature,
                                                 AssetId& failed) noexcept {
    using Out = Result<bool>;
    NamePool& names = *sources_.packages.Registry().Names();
    Array<material::LayerStackInput> inputs(allocator_);
    for (const AssetId function : functions) {
        auto source = OpenFunction(function);
        const Result<void> collected =
            source ? WithFunctionGraph(
                         sources_.packages, source.Value(),
                         [&](const nodegraph::GraphDocument& graph) noexcept -> Result<void> {
                             return material::CollectLayerStackInputs(
                                 allocator_, names, sources_.catalog, graph, inputs);
                         })
                   : Result<void>::Failure(source.Error());
        if (!collected) {
            failed = function;
            return Out::Failure(collected.Error());
        }
    }

    const auto hash = HashLayerStackInputs(names, inputs.View());
    if (!hash) {
        return Out::Failure(hash.Error());
    }

    Array<uint8> matched(allocator_);
    if (auto copied = matched.TryAppend(properties.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    auto changed = UpdateLayerStackInputs(allocator_, names, inputs.View(), matched);
    if (!changed) {
        return changed;
    }

    if (changed.Value()) {
        if (auto checked = CheckCallPins(allocator_, names, definition, matched.View()); !checked) {
            return Out::Failure(checked.Error());
        }

        properties = Move(matched);
    }

    signature = hash.Value();
    return changed;
}

Result<void> MaterialNodeAssets::AdjustLayerStack(const MaterialNodeDefinition& definition,
                                                  const nodegraph::Graph& graph,
                                                  const nodegraph::GraphNode& node,
                                                  GraphNodePropertyEdit& edit,
                                                  GraphNodePropertyChange& change) noexcept {
    Array<AssetId> before(allocator_);
    if (auto read = ReadLayerStackFunctions(allocator_, node.properties.bytes.View(), before);
        !read) {
        return read;
    }

    Array<AssetId> after(allocator_);
    if (auto read = ReadLayerStackFunctions(allocator_, edit.properties.View(), after); !read) {
        return read;
    }

    bool isSame = before.Size() == after.Size();
    for (const AssetId function : after) {
        if (before.Contains(function)) {
            continue;
        }

        isSame = false;
        if (callGuard_ != nullptr) {
            if (auto allowed = callGuard_->Check(function); !allowed) {
                return allowed;
            }
        }
    }

    if (isSame) {
        return Result<void>::Success();
    }

    uint64 signature = 0;
    AssetId failed{};
    const auto matched =
        MatchLayerStack(definition, after.View(), edit.properties, signature, failed);
    if (!matched || !matched.Value()) {
        return !matched && matched.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(matched.Error())
                   : Result<void>::Success();
    }

    Array<nodegraph::GraphEdge> lost(allocator_);
    if (auto found = AppendLostLayerStackEdges(allocator_, change.view.Registry().Names(),
                                               definition, edit.properties.View(),
                                               change.view.EdgesInto(graph, node.id), lost);
        !found) {
        return found;
    }

    for (const nodegraph::GraphEdge& edge : lost) {
        if (auto cut = change.before.Disconnect(graph.id, edge); !cut) {
            return cut;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialNodeAssets::Adjust(GraphNodePropertyChange& change) noexcept {
    Array<usize> calls(allocator_);
    for (usize index = 0; index < change.nodes.Size(); ++index) {
        GraphNodePropertyEdit& edit = change.nodes[index];
        const nodegraph::Graph* graph = change.view.FindGraph(edit.place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
        const MaterialNodeDefinition* definition =
            node != nullptr ? sources_.catalog.Find(node->type) : nullptr;
        if (definition != nullptr && IsLayerStackNode(*definition)) {
            if (auto adjusted = AdjustLayerStack(*definition, *graph, *node, edit, change);
                !adjusted) {
                return adjusted;
            }

            continue;
        }

        const MaterialAssetReferenceField* reference = FilledReference(definition);
        if (reference == nullptr) {
            continue;
        }

        auto before =
            ReadNodeReference(*definition, reference->field, node->properties.bytes.View());
        if (!before) {
            return Result<void>::Failure(before.Error());
        }

        auto after = ReadNodeReference(*definition, reference->field, edit.properties.View());
        if (!after) {
            return Result<void>::Failure(after.Error());
        }

        if (before.Value() == after.Value()) {
            continue;
        }

        if (reference->role == MaterialAssetReferenceRole::Texture) {
            // 텍스처를 비우면 샘플러 종류는 그대로다(UE와 같다).
            if (after.Value().IsNull()) {
                continue;
            }

            if (auto adjusted = AdjustTexture(*definition, after.Value(), edit.properties);
                !adjusted) {
                return adjusted;
            }
        } else if (reference->role == MaterialAssetReferenceRole::VirtualTexture) {
            // 비우면 내용 종류는 그대로다(UE InitVirtualTextureDependentSettings).
            if (after.Value().IsNull()) {
                continue;
            }

            if (auto adjusted = AdjustVirtualTexture(*definition, after.Value(), edit.properties);
                !adjusted) {
                return adjusted;
            }
        } else if (reference->role == MaterialAssetReferenceRole::Function) {
            if (callGuard_ != nullptr) {
                if (auto allowed = callGuard_->Check(after.Value()); !allowed) {
                    return allowed;
                }
            }

            if (auto adjusted = AdjustFunction(*definition, after.Value(), edit.properties);
                !adjusted) {
                return adjusted;
            }

            if (auto added = calls.TryPushBack(index); !added) {
                return added;
            }
        }
    }

    if (calls.IsEmpty()) {
        return Result<void>::Success();
    }

    return RelinkMaterialFunctionCalls(allocator_, change.view.Registry().Names(), change,
                                       calls.View());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
