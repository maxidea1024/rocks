#include "MaterialReferenceCell.h"

#include "EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAtlas/ColorCurveAtlas.generated.h>
#include <CurveAtlas/ColorCurveAtlas.h>
#include <EditorMaterial/MaterialInstanceObject.generated.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <EditorMaterial/MaterialParameterObject.generated.h>
#include <EditorMaterial/MaterialParameterObject.h>
#include <Inspector/InspectorAssetReferenceCell.h>
#include <Inspector/InspectorValueEditors.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialAggregate.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionBase.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialPreviewSettings.generated.h>
#include <Material/MaterialPreviewSettings.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/SubsurfaceProfile.h>
#include <Material/ToonProfile.generated.h>
#include <Material/ToonProfile.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialAssetReferencePath.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>

namespace rocks::editor {

namespace {

using material::MaterialAssetReference;
using material::MaterialAssetReferenceField;
using material::MaterialAssetReferenceRole;
using material::MaterialNodeDefinition;

// MaterialAssetReference의 멤버 도구 이름이다.
constexpr StringView ReferenceAssetMember = "assetId";
constexpr StringView ReferenceClassMember = "expectedClass";
constexpr StringView PreviewMeshField = "mesh";
constexpr StringView InstancePreviewMeshField = "previewMesh";

// 노드 정의가 역할로 선언하지 않는 참조 필드 하나다(머티리얼 에셋의 필드, 역할을 선언할 수 없는
// 배열, 쿠킹 입력이 아닌 곡선, 인스턴스 창의 대리 객체).
struct ReferenceField {
    const TypeSchema& (*schema)() noexcept;
    StringView field;
    TypeId type;
};

// schema의 필드 name이 id인지다.
bool IsField(const TypeSchema& schema, StringView name, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return StringView(field.name.Data(), field.name.Size()) == name;
        }
    }

    return false;
}

// 선언 declared가 가리키는 필드가 id인지다. 배열 원소의 참조는 원소 struct의 필드다.
bool IsDeclaredField(const TypeSchema& properties, const MaterialAssetReferenceField& declared,
                     const Guid& id) noexcept {
    const Optional<material::MaterialAssetReferencePath> path =
        material::ResolveMaterialAssetReference(properties, declared);
    if (!path) {
        return false;
    }

    return IsField(path->list.IsEmpty() ? properties : declared.elementSchema(), path->field, id);
}

Result<InspectorValueCell> MakeReferenceCell(const InspectorValueArgs& args) noexcept {
    const FieldSchema* field = args.handle.Field();
    const Optional<TypeId> type =
        field != nullptr ? MaterialReferenceType(field->id) : Optional<TypeId>{};
    return MakeAssetReferenceCell(
        args, {.assetMember = ReferenceAssetMember,
               .classMember = ReferenceClassMember,
               .allowedType = type ? type.Value() : TypeId{},
               .filters = field != nullptr ? MaterialReferenceFilters(field->id) : nullptr,
               .readOnly = !type});
}

} // namespace

TypeId MaterialReferenceRoleType(MaterialAssetReferenceRole role) noexcept {
    switch (role) {
    case MaterialAssetReferenceRole::Texture:
        return GeneratedType<Texture>::Id();
    case MaterialAssetReferenceRole::Function:
        return GeneratedType<MaterialFunctionBase>::Id();
    case MaterialAssetReferenceRole::Material:
        return GeneratedType<Material>::Id();
    case MaterialAssetReferenceRole::ColorCurve:
        return GeneratedType<ColorCurveAsset>::Id();
    case MaterialAssetReferenceRole::CurveAtlas:
        return GeneratedType<ColorCurveAtlas>::Id();
    case MaterialAssetReferenceRole::Collection:
        return GeneratedType<ParameterCollection>::Id();
    case MaterialAssetReferenceRole::Aggregate:
        return GeneratedType<MaterialAggregate>::Id();
    case MaterialAssetReferenceRole::SubsurfaceProfile:
        return GeneratedType<SubsurfaceProfile>::Id();
    case MaterialAssetReferenceRole::SparseVolumeTexture:
        return GeneratedType<SparseVolumeTexture>::Id();
    case MaterialAssetReferenceRole::VirtualTexture:
        return GeneratedType<RuntimeVirtualTexture>::Id();
    case MaterialAssetReferenceRole::ToonProfile:
        return GeneratedType<ToonProfile>::Id();
    case MaterialAssetReferenceRole::PhysicalMaterial:
        return GeneratedType<PhysicalMaterial>::Id();
    case MaterialAssetReferenceRole::SpecularProfile:
        return GeneratedType<SpecularProfile>::Id();
    case MaterialAssetReferenceRole::Opaque:
        break;
    }

    return TypeId{};
}

TypeId MaterialReferenceAssetType(const MaterialAssetReferenceField& reference) noexcept {
    return reference.role == MaterialAssetReferenceRole::Opaque
               ? reference.assetType()
               : MaterialReferenceRoleType(reference.role);
}

Optional<TypeId> MaterialReferenceType(const Guid& field) noexcept {
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        Log::Error(LogEditorMaterial,
                   "The registered material nodes could not be read ({Error}); the asset reference "
                   "is shown read-only",
                   ErrorCodeName(nodes.Error()));
        return {};
    }

    for (const material::MaterialNodeGroup& group : nodes.Value()->Groups()) {
        for (const Span<const MaterialNodeDefinition> list : group.definitions) {
            for (const MaterialNodeDefinition& definition : list) {
                if (definition.propertiesSchema == nullptr) {
                    continue;
                }

                for (const MaterialAssetReferenceField& reference : definition.assetReferences) {
                    if (IsDeclaredField(definition.propertiesSchema(), reference, field)) {
                        return Optional<TypeId>(MaterialReferenceAssetType(reference));
                    }
                }
            }
        }
    }

    const ReferenceField fields[] = {
        {&GeneratedType<material::CurveAtlasRowParameterProperties>::Schema, "curve",
         GeneratedType<ColorCurveAsset>::Id()},
        {&GeneratedType<material::LayerStackProperties>::Schema, "availableLayers",
         GeneratedType<MaterialFunctionBase>::Id()},
        {&GeneratedType<material::LayerStackProperties>::Schema, "availableBlends",
         GeneratedType<MaterialFunctionBase>::Id()},
        {&GeneratedType<MaterialPreviewSettings>::Schema, PreviewMeshField,
         GeneratedType<Asset>::Id()},
        {&GeneratedType<Material>::Schema, "virtualizedGeometryOverride",
         GeneratedType<MaterialBase>::Id()},
        {&GeneratedType<MaterialInstance>::Schema, "virtualizedGeometryOverride",
         GeneratedType<MaterialBase>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, "parent",
         GeneratedType<MaterialBase>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, "physicalMaterial",
         GeneratedType<PhysicalMaterial>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, "subsurfaceProfile",
         GeneratedType<SubsurfaceProfile>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, "specularProfile",
         GeneratedType<SpecularProfile>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, "toonProfile",
         GeneratedType<ToonProfile>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, "polyteMaterial",
         GeneratedType<MaterialBase>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, InstancePreviewMeshField,
         GeneratedType<Asset>::Id()},
        {&GeneratedType<MaterialInstanceObject>::Schema, "functionParent",
         GeneratedType<MaterialFunctionBase>::Id()},
        {&GeneratedType<MaterialParameterObject>::Schema, "texture", GeneratedType<Texture>::Id()},
        {&GeneratedType<MaterialParameterObject>::Schema, "sparseVolumeTexture",
         GeneratedType<SparseVolumeTexture>::Id()},
        {&GeneratedType<MaterialParameterObject>::Schema, "virtualTexture",
         GeneratedType<RuntimeVirtualTexture>::Id()},
        {&GeneratedType<MaterialParameterObject>::Schema, "curve",
         GeneratedType<ColorCurveAsset>::Id()},
    };
    for (const ReferenceField& entry : fields) {
        if (IsField(entry.schema(), entry.field, field)) {
            return Optional<TypeId>(entry.type);
        }
    }

    return {};
}

const FieldEditorMeta* MaterialReferenceFilters(const Guid& field) noexcept {
    static const Guid meshes[] = {GeneratedType<StaticMesh>::Id(),
                                  GeneratedType<SkeletalMesh>::Id()};
    static const FieldEditorMeta filters{.allowedTypes = Span<const Guid>(meshes)};
    const bool takesMesh =
        IsField(GeneratedType<MaterialPreviewSettings>::Schema(), PreviewMeshField, field) ||
        IsField(GeneratedType<MaterialInstanceObject>::Schema(), InstancePreviewMeshField, field);
    return takesMesh ? &filters : nullptr;
}

Result<void> RegisterMaterialReferenceCell(InspectorValueEditors& editors) noexcept {
    return editors.RegisterStruct(
        GeneratedType<MaterialAssetReference>::Id(), MaterialReferenceCellOwner, &MakeReferenceCell,
        {.showMembers = false, .valueWidth = ui::PropertyGridAssetValueWidth});
}

} // namespace rocks::editor
