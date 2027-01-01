#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MaterialReferenceCell.h"

#include <Core/Memory/SystemAllocator.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <EditorMaterial/MaterialFontValue.generated.h>
#include <EditorMaterial/MaterialFontValue.h>
#include <EditorMaterial/MaterialInstanceObject.generated.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <EditorMaterial/MaterialParameterObject.generated.h>
#include <EditorMaterial/MaterialParameterObject.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Inspector/InspectorValueEditors.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionBase.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Material/MaterialPreviewSettings.generated.h>
#include <Material/MaterialPreviewSettings.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/EditorMetadata.h>
#include <Meta/TypeSchema.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>

// 머티리얼 에셋 참조 칸의 형식 표와 등록 시험이다(Docs/Design/MaterialEditor MED24). 칸의
// 읽기·쓰기· 끌어 놓기는 Inspector 시험(InspectorAssetRef_StructCell·_Drop)이 본다.
namespace material_reference_cell_tests_file {

using namespace rocks;
using editor::MaterialReferenceType;

Guid FieldId(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 노드 정의가 선언한 참조 필드는 모두 형식이 있다. 머티리얼 에셋의 필드는 표를 따르고, 대상 형식이
// 아직 없는 필드와 모르는 필드는 빈 값이다.
TEST(MaterialReferenceCell_Types) {
    usize references = 0;
    for (const Span<const material::MaterialNodeDefinition> group :
         material::BuiltinMaterialNodeGroups()) {
        for (const material::MaterialNodeDefinition& definition : group) {
            for (const material::MaterialAssetReferenceField& reference :
                 definition.assetReferences) {
                const Optional<TypeId> type =
                    MaterialReferenceType(FieldId(definition.propertiesSchema(), reference.field));
                CHECK(type && type.Value() != TypeId{});
                if (reference.role == material::MaterialAssetReferenceRole::Texture) {
                    CHECK(type && type.Value() == GeneratedType<Texture>::Id());
                }

                ++references;
            }
        }
    }

    CHECK(references > 0);

    // 편집할 수 있는 참조 필드(배열 원소 포함) 가운데 형식이 없는 것은 대상 에셋이 아직 없는
    // 것뿐이다. 다른 이름이 나오면 그 칸은 이유 없이 잠긴 것이다.
    const StringView waiting[] = {"enumeration", "tag", "textureCollection",
                                  "textureCollectionObject"};
    const TypeId reference = GeneratedType<material::MaterialAssetReference>::Id();
    usize typed = 0;
    for (const Span<const material::MaterialNodeDefinition> group :
         material::BuiltinMaterialNodeGroups()) {
        for (const material::MaterialNodeDefinition& definition : group) {
            if (definition.propertiesSchema == nullptr) {
                continue;
            }

            for (const FieldSchema& field : definition.propertiesSchema().fields) {
                if (field.value.type != reference && field.element.type != reference) {
                    continue;
                }

                const StringView name(field.name.Data(), field.name.Size());
                bool known = false;
                for (const StringView entry : waiting) {
                    known = known || entry == name;
                }

                const bool found = MaterialReferenceType(field.id).HasValue();
                CHECK(found != known);
                typed += found ? 1u : 0u;
            }
        }
    }

    CHECK(typed > references);
    const Optional<TypeId> mesh =
        MaterialReferenceType(FieldId(GeneratedType<MaterialPreviewSettings>::Schema(), "mesh"));
    CHECK(mesh && mesh.Value() == GeneratedType<Asset>::Id());
    const FieldEditorMeta* filters = editor::MaterialReferenceFilters(
        FieldId(GeneratedType<MaterialPreviewSettings>::Schema(), "mesh"));
    REQUIRE(filters != nullptr && filters->allowedTypes.Size() == 2);
    CHECK(filters->allowedTypes[0] == GeneratedType<StaticMesh>::Id());
    CHECK(filters->allowedTypes[1] == GeneratedType<SkeletalMesh>::Id());
    CHECK(editor::MaterialReferenceFilters(Guid{}) == nullptr);
    CHECK(!MaterialReferenceType(
        FieldId(GeneratedType<Material>::Schema(), "referencedPhysicalMaterials")));
    CHECK(!MaterialReferenceType(Guid{}));
}

// 인스턴스 창의 대리 객체가 가진 참조 필드는 모두 형식이 있다. 미리보기 메시는 메시만 받는다.
TEST(MaterialReferenceCell_InstanceTypes) {
    const TypeId reference = GeneratedType<material::MaterialAssetReference>::Id();
    const TypeSchema* const schemas[] = {&GeneratedType<editor::MaterialInstanceObject>::Schema(),
                                         &GeneratedType<editor::MaterialParameterObject>::Schema()};
    usize count = 0;
    for (const TypeSchema* schema : schemas) {
        for (const FieldSchema& field : schema->fields) {
            if (field.value.type == reference) {
                CHECK(MaterialReferenceType(field.id).HasValue());
                ++count;
            }
        }
    }

    CHECK(count == 12);
    const Optional<TypeId> ground = MaterialReferenceType(
        FieldId(GeneratedType<editor::MaterialParameterObject>::Schema(), "virtualTexture"));
    CHECK(ground && ground.Value() == GeneratedType<RuntimeVirtualTexture>::Id());
    const Optional<TypeId> font =
        MaterialReferenceType(FieldId(GeneratedType<editor::MaterialFontValue>::Schema(), "font"));
    CHECK(font && font.Value() == GeneratedType<Font>::Id());
    const Optional<TypeId> function = MaterialReferenceType(
        FieldId(GeneratedType<editor::MaterialInstanceObject>::Schema(), "functionParent"));
    CHECK(function && function.Value() == GeneratedType<MaterialFunctionBase>::Id());
    const Optional<TypeId> profile = MaterialReferenceType(
        FieldId(GeneratedType<editor::MaterialInstanceObject>::Schema(), "specularProfile"));
    CHECK(profile && profile.Value() == GeneratedType<SpecularProfile>::Id());
    const Optional<TypeId> curve = MaterialReferenceType(
        FieldId(GeneratedType<editor::MaterialParameterObject>::Schema(), "curve"));
    CHECK(curve && curve.Value() == GeneratedType<ColorCurveAsset>::Id());
    const FieldEditorMeta* filters = editor::MaterialReferenceFilters(
        FieldId(GeneratedType<editor::MaterialInstanceObject>::Schema(), "previewMesh"));
    REQUIRE(filters != nullptr);
    CHECK(filters->allowedTypes.Size() == 2);
}

// 모듈이 등록한 노드의 참조는 등록한 동안 형식이 있다. 배열 원소의 필드도 선언을 따른다.
TEST(MaterialReferenceCell_RegisteredNodes) {
    const Guid blend = FieldId(GeneratedType<material::LayerStackLayer>::Schema(), "blend");
    const Guid layer = FieldId(GeneratedType<material::LayerStackLayer>::Schema(), "layer");
    REQUIRE(blend != Guid{} && layer != Guid{});
    CHECK(!MaterialReferenceType(blend));
    // 역할이 형식을 모르는 참조는 선언이 준 형식이다.
    const material::MaterialAssetReferenceField references[] = {
        {"layers[].blend", material::MaterialAssetReferenceRole::PhysicalMaterial,
         &GeneratedType<material::LayerStackLayer>::Schema},
        {"layers[].layer", material::MaterialAssetReferenceRole::Opaque,
         &GeneratedType<material::LayerStackLayer>::Schema, &GeneratedType<StaticMesh>::Id}};
    const material::MaterialNodeDefinition definitions[] = {
        material::MaterialNode("Test.ElementReferences")
            .Properties(&GeneratedType<material::LayerStackDefaults>::Schema)
            .AssetReferences(references)
            .Menu("Element References", "Test", "", "A test node.")};
    const Span<const material::MaterialNodeDefinition> lists[] = {definitions};
    auto registered = material::MaterialNodeLibrary::Get().Register(
        material::MaterialNodeGroup{"ElementReferences", lists, {}, nullptr, {}});
    REQUIRE(registered);
    const Optional<TypeId> type = MaterialReferenceType(blend);
    CHECK(type && type.Value() == GeneratedType<PhysicalMaterial>::Id());
    const Optional<TypeId> declared = MaterialReferenceType(layer);
    CHECK(declared && declared.Value() == GeneratedType<StaticMesh>::Id());
    registered.Value().Reset();
    CHECK(!MaterialReferenceType(blend) && !MaterialReferenceType(layer));
}

// 등록하면 MaterialAssetReference 행은 멤버 행이 없는 에셋 칸이다. 두 번은 AlreadyRegistered다.
TEST(MaterialReferenceCell_Registers) {
    SystemAllocator allocator;
    editor::InspectorValueEditors editors(allocator);
    const TypeId type = GeneratedType<material::MaterialAssetReference>::Id();
    CHECK(editors.StructOptions(type).showMembers);
    REQUIRE(editor::RegisterMaterialReferenceCell(editors).IsOk());
    CHECK(!editors.StructOptions(type).showMembers);
    CHECK(editors.StructOptions(type).valueWidth == ui::PropertyGridAssetValueWidth);
    CHECK(editors.Find(ValueType{.kind = ValueKind::Struct, .type = type}) != nullptr);
    CHECK(editor::RegisterMaterialReferenceCell(editors).Error() == ErrorCode::AlreadyRegistered);
    CHECK(editors.UnregisterOwner(editor::MaterialReferenceCellOwner) == 1);
    CHECK(editors.StructOptions(type).showMembers);
}

} // namespace material_reference_cell_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
