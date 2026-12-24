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
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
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
constexpr StringView NodeFunctionInputsField = "inputs";
constexpr StringView NodeFunctionOutputsField = "outputs";
// 함수 인스턴스의 부모를 따라가는 한도다(순환 보호 — 쿠킹의 모으기와 같은 값).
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

// 속성 Record의 field 참조가 가리키는 에셋이다.
Result<AssetId> ReadReference(Allocator& allocator, const MaterialNodeDefinition& definition,
                              StringView field, Span<const uint8> properties) noexcept {
    auto reader = NodePropertyReader::Open(allocator, properties, definition.propertiesSchema());
    if (!reader) {
        return Result<AssetId>::Failure(reader.Error());
    }

    auto reference =
        reader.Value().OpenStruct(field, GeneratedType<MaterialAssetReference>::Schema());
    if (!reference) {
        return Result<AssetId>::Failure(reference.Error());
    }

    auto asset = reference.Value().ReadGuid(NodeAssetIdField, Guid{});
    return asset ? Result<AssetId>::Success(AssetId{asset.Value()})
                 : Result<AssetId>::Failure(asset.Error());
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

Result<bool> MaterialNodeAssets::Fits(const MaterialNodeDefinition& definition,
                                      const MaterialAssetReferenceField& reference, AssetId asset,
                                      StringView& typeName) noexcept {
    // 고른 뒤 사라졌거나 id가 겹친 에셋은 넣지 않는다.
    auto entry = sources_.index.FindById(asset);
    if (!entry || entry.Value()->duplicateId) {
        return !entry && entry.Error() == ErrorCode::OutOfMemory
                   ? Result<bool>::Failure(entry.Error())
                   : Result<bool>::Success(false);
    }

    auto type = sources_.packages.Registry().Types().Acquire(entry.Value()->type);
    if (!type) {
        return type.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(type.Error())
                                                      : Result<bool>::Success(false);
    }

    if (!type.Value().IsA(MaterialReferenceRoleType(reference.role))) {
        return Result<bool>::Success(false);
    }

    if (reference.role == MaterialAssetReferenceRole::Texture) {
        IrTextureKind kind = IrTextureKind::Texture2D;
        if (!MaterialTextureKindOf(type.Value(), kind) ||
            !NodeTakesTexture(definition.type, kind)) {
            return Result<bool>::Success(false);
        }
    }

    const TypeSchema& schema = type.Value().Schema();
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

Result<bool> MaterialNodeAssets::WriteSamplerType(AssetId texture,
                                                  NodePropertyWriter& writer) noexcept {
    auto object = OpenAsset(texture);
    if (!object) {
        return Result<bool>::Failure(object.Error());
    }

    EditorPackageSet& packages = sources_.packages;
    material::MaterialTextureFacts facts;
    auto read = ReadMaterialTextureFacts(packages.Registry(), packages.Access(), texture.value,
                                         object.Value(), facts);
    if (!read || !read.Value()) {
        return read;
    }

    if (auto written = writer.WriteEnum(NodeSamplerTypeField, MaterialTextureSamplerType(facts));
        !written) {
        return Result<bool>::Failure(written.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> MaterialNodeAssets::WriteFunctionPins(AssetId function,
                                                   NodePropertyWriter& writer) noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    ObjectHandle source{};
    if (!function.IsNull()) {
        auto object = OpenAsset(function);
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        source = object.Value();
    }

    // 함수 인스턴스는 부모를 따라간다.
    for (uint32 depth = 0; !source.IsNull(); ++depth) {
        auto type = registry.AcquireType(access, source);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (!type.Value().IsA(TypeIdOf<MaterialFunctionInstance>())) {
            break;
        }

        if (depth == MaxFunctionParents) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto instance = registry.Resolve<MaterialFunctionInstance>(access, source);
        auto pointer = instance ? instance.Value().Get()
                                : Result<MaterialFunctionInstance*>::Failure(instance.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        source = pointer.Value()->parent.Handle();
    }

    if (source.IsNull()) {
        // 함수가 없으면 핀도 없다(기본값 — 쓰지 않는다).
        return Result<void>::Success();
    }

    auto borrow = registry.Resolve<MaterialFunction>(access, source);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialFunction*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return material::WriteMaterialFunctionCallPins(allocator_, *registry.Names(), sources_.catalog,
                                                   pointer.Value()->graph, writer);
}

Result<void> MaterialNodeAssets::FillSelected(Name type, Array<uint8>& properties) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(type);
    const MaterialAssetReferenceField* reference = FilledReference(definition);
    if (reference == nullptr || sources_.browsing == nullptr) {
        return Result<void>::Success();
    }

    Array<AssetId> selected(allocator_);
    if (auto read = sources_.browsing->SelectedAssets(selected); !read) {
        return read;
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

    NodePropertyWriter writer(allocator_, definition->propertiesSchema());
    const StringView textureFields[] = {reference->field, NodeSamplerTypeField};
    const StringView functionFields[] = {reference->field, NodeFunctionInputsField,
                                         NodeFunctionOutputsField};
    const StringView assetFields[] = {reference->field};
    Span<const StringView> replaced = assetFields;
    Result<void> filled = Result<void>::Success();
    if (reference->role == MaterialAssetReferenceRole::Texture) {
        replaced = textureFields;
        auto sampled = WriteSamplerType(asset, writer);
        filled = sampled ? Result<void>::Success() : Result<void>::Failure(sampled.Error());
    } else if (reference->role == MaterialAssetReferenceRole::Function) {
        replaced = functionFields;
        filled = WriteFunctionPins(asset, writer);
    }

    if (!filled) {
        if (filled.Error() == ErrorCode::OutOfMemory) {
            return filled;
        }

        Log::Warning(LogEditorMaterial,
                     "The selected asset {Asset} could not be read ({Error}); the new {Node} node "
                     "is left empty",
                     asset.value, ErrorCodeName(filled.Error()), definition->type);
        return Result<void>::Success();
    }

    if (auto written = WriteReference(allocator_, reference->field, asset, typeName, writer);
        !written) {
        return written;
    }

    if (auto copied = CopyOtherFields(allocator_, *definition, properties.View(), replaced, writer);
        !copied) {
        return copied;
    }

    return FinishProperties(writer, properties);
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

Result<void> MaterialNodeAssets::AdjustFunction(const MaterialNodeDefinition& definition,
                                                AssetId function,
                                                Array<uint8>& properties) noexcept {
    NodePropertyWriter writer(allocator_, definition.propertiesSchema());
    if (auto written = WriteFunctionPins(function, writer); !written) {
        Log::Error(LogEditorMaterial,
                   "The inputs and outputs of the material function {Asset} could not be read "
                   "({Error}); the function call is unchanged",
                   function.value, ErrorCodeName(written.Error()));
        return written;
    }

    const StringView replaced[] = {NodeFunctionInputsField, NodeFunctionOutputsField};
    if (auto copied = CopyOtherFields(allocator_, definition, properties.View(), replaced, writer);
        !copied) {
        return copied;
    }

    return FinishProperties(writer, properties);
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
            ReadReference(allocator_, *definition, reference->field, node->properties.bytes.View());
        if (!before) {
            return Result<void>::Failure(before.Error());
        }

        auto after =
            ReadReference(allocator_, *definition, reference->field, edit.properties.View());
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
