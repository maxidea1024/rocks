#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeAssets.h"

#include "EditorMaterialLog.h"
#include "MaterialFunctionRelink.h"
#include "MaterialReferenceCell.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <MaterialCompiler/MaterialFunctionCallPins.h>
#include <MaterialCompiler/MaterialTextureSamplerType.h>
#include <MaterialCook/MaterialTextureKind.h>
#include <MaterialCook/ReadMaterialTextureFacts.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <Object/TypeRegistry.h>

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
// 텍스처를 받는 입력 핀이다. 이어져 있으면 노드의 텍스처는 쓰이지 않는다.
constexpr StringView NodeTextureInput = "TextureObject";
constexpr StringView NodeFunctionInputsField = "inputs";
constexpr StringView NodeFunctionOutputsField = "outputs";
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

} // namespace

const MaterialAssetReferenceField*
MaterialNodeAssets::FilledReference(const MaterialNodeDefinition* definition) noexcept {
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return nullptr;
    }

    for (const MaterialAssetReferenceField& reference : definition->assetReferences) {
        if (reference.role == MaterialAssetReferenceRole::Texture ||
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

    if (!acquired.Value() || !acquired.Value()->IsA(MaterialReferenceRoleType(reference.role))) {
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

Result<void> MaterialNodeAssets::CollectSamplerFixes(const nodegraph::GraphReadView& view,
                                                     Array<SamplerFix>& out) noexcept {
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

            SamplerFix fix(allocator_);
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

    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    ObjectHandle source = object.Value();
    for (uint32 depth = 0; depth < MaxFunctionParents; ++depth) {
        auto type = registry.AcquireType(access, source);
        if (!type) {
            return Result<ObjectHandle>::Failure(type.Error());
        }

        if (!type.Value().IsA(TypeIdOf<MaterialFunctionInstance>())) {
            return Result<ObjectHandle>::Success(source);
        }

        auto instance = registry.Resolve<MaterialFunctionInstance>(access, source);
        auto pointer = instance ? instance.Value().Get()
                                : Result<MaterialFunctionInstance*>::Failure(instance.Error());
        if (!pointer) {
            return Result<ObjectHandle>::Failure(pointer.Error());
        }

        source = pointer.Value()->parent.Handle();
        if (source.IsNull()) {
            // 부모가 없거나 사라졌다. 그래프를 알 수 없다.
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }
    }

    return Result<ObjectHandle>::Failure(ErrorCode::CapacityExceeded);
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

    ObjectRegistry& registry = sources_.packages.Registry();
    auto borrow = registry.Resolve<MaterialFunction>(sources_.packages.Access(), source.Value());
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialFunction*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return material::WriteMaterialFunctionCallPins(allocator_, *registry.Names(), sources_.catalog,
                                                   pointer.Value()->graph, writer);
}

Result<void> MaterialNodeAssets::FillNew(const nodegraph::GraphNodePrepareArgs& args,
                                         Array<uint8>& properties) noexcept {
    const AssetId item{args.hostItem};
    if (item.IsNull()) {
        return FillSelected(args.type.type, properties, args.checking);
    }

    const MaterialNodeDefinition* definition = sources_.catalog.Find(args.type.type);
    const MaterialAssetReferenceField* reference = FilledReference(definition);
    if (reference == nullptr || reference->role != MaterialAssetReferenceRole::Function) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StringView typeName;
    auto fits = Fits(*definition, *reference, item, typeName);
    if (!fits) {
        return Result<void>::Failure(fits.Error());
    }

    Result<void> filled = fits.Value()
                              ? FillAsset(*definition, *reference, item, typeName, properties)
                              : Result<void>::Failure(ErrorCode::NotFound);
    if (!filled && !args.checking) {
        Log::Error(
            LogEditorMaterial,
            "The material function {Asset} could not be used ({Error}); no function call was "
            "created",
            item.value, ErrorCodeName(filled.Error()));
    }

    return filled;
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
    const StringView functionFields[] = {reference.field, NodeFunctionInputsField,
                                         NodeFunctionOutputsField};
    const StringView assetFields[] = {reference.field};
    Span<const StringView> replaced = assetFields;
    if (reference.role == MaterialAssetReferenceRole::Texture) {
        replaced = textureFields;
        if (auto sampled = WriteSamplerType(asset, writer); !sampled) {
            return Result<void>::Failure(sampled.Error());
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

Result<void> MaterialNodeAssets::AdjustFunction(const MaterialNodeDefinition& definition,
                                                AssetId function,
                                                Array<uint8>& properties) noexcept {
    NodePropertyWriter writer(allocator_, definition.propertiesSchema());
    Result<void> made = WriteFunctionPins(function, writer);
    if (made) {
        const StringView replaced[] = {NodeFunctionInputsField, NodeFunctionOutputsField};
        made = CopyOtherFields(allocator_, definition, properties.View(), replaced, writer);
    }

    if (made) {
        made = FinishProperties(writer, properties);
    }

    if (made) {
        made = CheckCallPins(allocator_, *sources_.packages.Registry().Names(), definition,
                             properties.View());
    }

    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The inputs and outputs of the material function {Asset} could not be used "
                   "({Error}); the function call is unchanged",
                   function.value, ErrorCodeName(made.Error()));
    }

    return made;
}

Result<void> MaterialNodeAssets::Adjust(GraphNodePropertyChange& change) noexcept {
    const nodegraph::Graph* graph = change.view.FindGraph(change.graph);
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<usize> calls(allocator_);
    for (usize index = 0; index < change.nodes.Size(); ++index) {
        GraphNodePropertyEdit& edit = change.nodes[index];
        const nodegraph::GraphNode* node = change.view.FindNode(*graph, edit.node);
        const MaterialNodeDefinition* definition =
            node != nullptr ? sources_.catalog.Find(node->type) : nullptr;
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
        } else if (reference->role == MaterialAssetReferenceRole::Function) {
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
