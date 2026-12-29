#pragma once

#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../Private/Instances/MaterialInstanceEditing.h"
#include "../Private/MaterialEditorCreate.h"
#include "AppliedAssetReaderFake.h"
#include "EditorMaterialTestTypes.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorMaterial/MaterialInstanceObject.generated.h>
#include <EditorMaterial/MaterialInstanceObject.h>
#include <EditorMaterial/MaterialParameterObject.generated.h>
#include <EditorMaterial/MaterialParameterObject.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/ScalarParameterOverride.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 머티리얼 인스턴스 편집의 시험대다: 머티리얼 셋과 부모·자식 인스턴스, 인스턴스 하나를 고치는
// MaterialInstanceEditing.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::nodegraph;
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::CommandHeader;
using editor::CommandResult;
using editor::EditCommands;
using editor::EditDocuments;
using editor::MaterialInstanceCell;
using editor::MaterialInstanceEditing;
using editor::MaterialInstanceObject;
using editor::MaterialInstanceRow;
using editor::MaterialInstanceRowKind;
using editor::MaterialParameterObject;

inline constexpr uint64 OldTextureId = 4700;
inline constexpr uint64 NewTextureId = 4701;
inline constexpr uint64 BaseMaterialId = 4702;
// Gloss의 이름만 같은(대소문자가 다른) 파라미터를 가진 머티리얼이다.
inline constexpr uint64 NextMaterialId = 4703;
inline constexpr uint64 PostMaterialId = 4704;
inline constexpr uint64 ParentInstanceId = 4705;
inline constexpr uint64 ChildInstanceId = 4706;

inline constexpr Guid GlossParameter{0x4d49, 1};
inline constexpr Guid ShadeParameter{0x4d49, 2};
inline constexpr Guid DetailParameter{0x4d49, 3};
inline constexpr Guid AlbedoParameter{0x4d49, 4};
inline constexpr Guid NextGlossParameter{0x4d49, 5};
inline constexpr Guid MissingParameter{0x4d49, 6};

inline constexpr float BaseGloss = 0.25f;
inline constexpr float ParentGloss = 0.5f;
inline constexpr float NextGloss = 0.125f;
inline constexpr float EditedGloss = 0.75f;
inline constexpr StringView TestTitle = "Change Gloss";

struct MaterialInstanceBench {
    MaterialInstanceBench() noexcept
        : root("material-instances"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), registrations(env.allocator),
          catalog(env.allocator, env.names), documents(env.allocator),
          commands(env.allocator, documents), preSave(env.allocator) {
        ok = Make();
    }

    ~MaterialInstanceBench() {
        instances.Reset();
        applied.Release();
        editing.Reset();
        set.Reset();
    }

    bool Make() noexcept {
        Allocator& allocator = env.allocator;
        if (!env.Ready() || !project.ready || !project.files.Ready() || !project.Rebuild() ||
            !root.made || !RegisterMaterialTypes(env.modules) ||
            !editor_material_types_test::RegisterEditorMaterialTypes(env.modules) ||
            !catalog.Initialize() || !RegisterMaterialAssetHooks(hooks, registrations)) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto packages = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!packages || !packages.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(packages.Value());
        applied.Watch(*set);
        if (!MakeAsset<Texture2D>("T_Old", OldTextureId) ||
            !MakeAsset<Texture2D>("T_New", NewTextureId) ||
            !MakeAsset<Material>("M_Base", BaseMaterialId) ||
            !MakeAsset<Material>("M_Next", NextMaterialId) ||
            !MakeAsset<Material>("M_Post", PostMaterialId) ||
            !MakeAsset<MaterialInstance>("MI_Parent", ParentInstanceId) ||
            !MakeAsset<MaterialInstance>("MI_Child", ChildInstanceId) || !FillMaterials() ||
            !SetParent(ParentInstanceId, BaseMaterialId) ||
            !SetParent(ChildInstanceId, ParentInstanceId) ||
            !AddScalarOverride(ParentInstanceId, BaseMaterialId, GlossParameter, ParentGloss)) {
            return false;
        }

        auto made = UniquePtr<AssetEditing>::TryMake(allocator, allocator, *set, documents,
                                                     editor::TransactionLimits{}, &preSave);
        if (!made) {
            return false;
        }

        editing = Move(made.Value());
        return editing->Start().IsOk();
    }

    // instance를 고치기 시작한다.
    bool Start(uint64 instance = ChildInstanceId) noexcept {
        auto opened = editing->OpenDocument(FixedId(instance));
        if (!opened) {
            return false;
        }

        document = opened.Value();
        auto made = UniquePtr<MaterialInstanceEditing>::TryMake(env.allocator, env.allocator, *set,
                                                                catalog, commands, &applied);
        if (!made) {
            return false;
        }

        instances = Move(made.Value());
        return instances->Start(*document, RepresentativeOf(*set, instance)).IsOk() &&
               instances->ListError() == ErrorCode::None;
    }

    template <class T>
    bool MakeAsset(StringView name, uint64 id) noexcept {
        String text(env.allocator);
        auto path = text.TryAssign("/Game/Instances/") && text.TryAppend(name)
                        ? ParseLogicalPath(env.allocator, text.View())
                        : Result<LogicalPath>::Failure(ErrorCode::OutOfMemory);
        return path && set->Create(path.Value(), GeneratedType<T>::Id(), FixedId(id)) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{});
    }

    Name Intern(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    bool FillMaterials() noexcept {
        return Fill(BaseMaterialId,
                    [&](Material& material) noexcept {
                        return AddScalar(material, "Gloss", GlossParameter, BaseGloss) &&
                               AddScalar(material, "Shade", ShadeParameter, 1.0f) &&
                               AddParameter(material, "Material.StaticSwitchParameter",
                                            "Use Detail", DetailParameter,
                                            [](NodePropertyWriter&) noexcept { return true; }) &&
                               AddParameter(material, "Material.TextureSampleParameter2D", "Albedo",
                                            AlbedoParameter, [&](NodePropertyWriter& out) noexcept {
                                                return WriteTexture(out, OldTextureId);
                                            });
                    }) &&
               Fill(NextMaterialId,
                    [&](Material& material) noexcept {
                        return AddScalar(material, "gloss", NextGlossParameter, NextGloss);
                    }) &&
               Fill(PostMaterialId, [&](Material& material) noexcept {
                   material.traits.domain = MaterialDomain::PostProcess;
                   return AddNode(material, "Material.UserSceneTexture", Guid{0x4d4a, 1},
                                  [](NodePropertyWriter& out) noexcept {
                                      return out.WriteText("userSceneTexture", "Glow").IsOk();
                                  });
               });
    }

    template <class Body>
    bool Fill(uint64 id, Body&& body) noexcept {
        return WithBorrow<Material>(
            set->Registry(), RepresentativeOf(*set, id), [&](Material& material) noexcept {
                return editor::FillNewMaterialGraph(catalog.Registry(), material.graph,
                                                    material.layout) &&
                       body(material);
            });
    }

    // 이어지지 않은 노드 하나를 더한다. Owner는 Material이나 MaterialFunction이다.
    template <class Owner, class Body>
    bool AddNode(Owner& material, StringView type, Guid id, Body&& write) noexcept {
        const material::MaterialNodeDefinition* definition = catalog.Catalog().Find(Intern(type));
        if (definition == nullptr || material.graph.graphs.IsEmpty()) {
            return false;
        }

        NodePropertyWriter writer(env.allocator, definition->propertiesSchema());
        if (!write(writer)) {
            return false;
        }

        auto bytes = writer.Finish();
        GraphNode node(set->Registry().ObjectAllocator());
        node.id = id;
        node.type = Intern(type);
        node.typeSchemaVersion = 1;
        return bytes && node.properties.bytes.TryAppend(bytes.Value().View()) &&
               material.graph.graphs[0].nodes.TryPushBack(Move(node));
    }

    template <class Owner, class Body>
    bool AddParameter(Owner& material, StringView type, StringView name, Guid id,
                      Body&& write) noexcept {
        return AddNode(material, type, id, [&](NodePropertyWriter& out) noexcept {
            return out.WriteText("parameterName", name) && out.WriteGuid("parameterId", id) &&
                   write(out);
        });
    }

    template <class Owner>
    bool AddScalar(Owner& material, StringView name, Guid id, float value) noexcept {
        return AddParameter(material, "Material.ScalarParameter", name, id,
                            [&](NodePropertyWriter& out) noexcept {
                                return out.WriteFloat("defaultValue", value).IsOk();
                            });
    }

    bool WriteTexture(NodePropertyWriter& out, uint64 texture) noexcept {
        return WriteAsset(out, "texture", texture);
    }

    // 에셋 id 하나를 노드 속성 field에 쓴다.
    bool WriteAsset(NodePropertyWriter& out, StringView field, uint64 asset) noexcept {
        const TypeSchema& schema = GeneratedType<material::MaterialAssetReference>::Schema();
        NodePropertyWriter reference(env.allocator, schema);
        auto bytes = reference.WriteGuid("assetId", FixedId(asset).value)
                         ? reference.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes && out.WriteRecord(field, schema, bytes.Value().View());
    }

    // 이미 그래프가 있는 머티리얼을 고친다.
    template <class Body>
    bool WithMaterial(uint64 id, Body&& body) noexcept {
        return WithBorrow<Material>(set->Registry(), RepresentativeOf(*set, id),
                                    static_cast<Body&&>(body));
    }

    template <class Body>
    bool With(uint64 instance, Body&& body) noexcept {
        return WithBorrow<MaterialInstance>(set->Registry(), RepresentativeOf(*set, instance),
                                            static_cast<Body&&>(body));
    }

    bool SetParent(uint64 instance, uint64 parent) noexcept {
        return With(instance, [&](MaterialInstance& value) noexcept {
            return set->Registry()
                .SetReference(set->Access(), RepresentativeOf(*set, instance), value.parent,
                              RepresentativeOf(*set, parent))
                .IsOk();
        });
    }

    // 기록 없이 override를 넣는다.
    bool AddScalarOverride(uint64 instance, uint64 owner, Guid parameter, float number) noexcept {
        return With(instance, [&](MaterialInstance& value) noexcept {
            material::ScalarParameterOverride item(set->Registry().ObjectAllocator());
            item.key.ownerAssetId = FixedId(owner);
            item.key.parameterId = parameter;
            item.value = number;
            return value.scalarOverrides.TryPushBack(Move(item)).IsOk();
        });
    }

    // instance가 스스로 덮은 스칼라다. 덮지 않았으면 비어 있다.
    Optional<float> Stored(Guid parameter, uint64 instance = ChildInstanceId) noexcept {
        Optional<float> found;
        CHECK(With(instance, [&](MaterialInstance& value) noexcept {
            for (const material::ScalarParameterOverride& item : value.scalarOverrides) {
                if (item.key.parameterId == parameter) {
                    found = item.value;
                }
            }

            return true;
        }));
        return found;
    }

    uint64 ParentOf(uint64 instance) noexcept {
        uint64 found = 0;
        CHECK(With(instance, [&](MaterialInstance& value) noexcept {
            const uint64 candidates[] = {BaseMaterialId, NextMaterialId, PostMaterialId,
                                         ParentInstanceId, ChildInstanceId};
            for (const uint64 candidate : candidates) {
                if (value.parent.Handle() == RepresentativeOf(*set, candidate)) {
                    found = candidate;
                }
            }

            return true;
        }));
        return found;
    }

    // 이름이 name인 파라미터의 줄 번호다.
    usize RowOf(StringView name) noexcept {
        const Span<const MaterialInstanceRow> rows = instances->Rows();
        for (usize index = 0; index < rows.Size(); ++index) {
            if (rows[index].kind == MaterialInstanceRowKind::Parameter &&
                rows[index].parameter.name.View() == name) {
                return index;
            }
        }

        return IndexNone;
    }

    usize RowOf(MaterialInstanceRowKind kind, Name key) noexcept {
        const Span<const MaterialInstanceRow> rows = instances->Rows();
        for (usize index = 0; index < rows.Size(); ++index) {
            if (rows[index].kind == kind && rows[index].key == key) {
                return index;
            }
        }

        return IndexNone;
    }

    // row의 값 객체에 look을 부른다.
    template <class Look>
    bool Show(usize row, Look&& look) noexcept {
        ObjectRegistry& objects = instances->Document().History().Registry();
        return row != IndexNone &&
               WithBorrow<MaterialParameterObject>(objects, instances->RowObject(row),
                                                   static_cast<Look&&>(look));
    }

    template <class Look>
    bool ShowSettings(Look&& look) noexcept {
        ObjectRegistry& objects = instances->Document().History().Registry();
        return WithBorrow<MaterialInstanceObject>(objects, instances->Settings(),
                                                  static_cast<Look&&>(look));
    }

    // row의 화면 값이 이런가다.
    bool Shows(usize row, bool isOverridden, float scalar) noexcept {
        return Show(row, [&](MaterialParameterObject& value) noexcept {
            return value.isOverridden == isOverridden && value.scalar == scalar;
        });
    }

    CommandHeader Header(const editor::EditDocument& target) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = target.Id();
        header.expectedRevision = AnyRevision;
        return header;
    }

    bool PathOf(ObjectHandle object, StringView text, PropertyPathBuffer& out) noexcept {
        ObjectRegistry& objects = instances->Document().History().Registry();
        return ParsePropertyPath(objects, objects.OwnerAccess(), object, text, out).IsOk();
    }

    // 화면의 칸 하나를 고친다(Inspector가 하는 것과 같다).
    CommandResult Set(ObjectHandle object, StringView path, const FieldValue& value) noexcept {
        PropertyPathBuffer parsed;
        CHECK(PathOf(object, path, parsed));
        return instances->Commands().SetProperty(Header(instances->Document()),
                                                 Span<const ObjectHandle>(&object, 1),
                                                 parsed.View(), value, nullptr, TestTitle);
    }

    FieldValue Bool(bool value) noexcept {
        FieldValue field(env.allocator);
        field.kind = ValueKind::Bool;
        field.boolean = value;
        return field;
    }

    FieldValue Float(float value) noexcept {
        FieldValue field(env.allocator);
        field.kind = ValueKind::Float32;
        field.float32 = value;
        return field;
    }

    FieldValue Asset(uint64 id) noexcept {
        FieldValue field(env.allocator);
        field.kind = ValueKind::AssetId;
        field.guid = FixedId(id).value;
        return field;
    }

    FieldValue Named(StringView value) noexcept {
        FieldValue field(env.allocator);
        field.kind = ValueKind::Name;
        field.name = Intern(value);
        return field;
    }

    bool Override(usize row, bool isOverridden) noexcept {
        const bool written =
            Set(instances->RowObject(row), "isOverridden", Bool(isOverridden)).IsSuccess();
        instances->Flush();
        return written;
    }

    bool SetScalar(usize row, float value) noexcept {
        const bool written = Set(instances->RowObject(row), "scalar", Float(value)).IsSuccess();
        instances->Flush();
        return written;
    }

    bool SetSetting(StringView path, const FieldValue& value) noexcept {
        const bool written = Set(instances->Settings(), path, value).IsSuccess();
        instances->Flush();
        return written;
    }

    bool Undo() noexcept {
        const bool undone = commands.Undo(Header(*document)).IsSuccess();
        instances->Flush();
        return undone;
    }

    bool Redo() noexcept {
        const bool redone = commands.Redo(Header(*document)).IsSuccess();
        instances->Flush();
        return redone;
    }

    usize UndoCount() noexcept {
        return editing->History().UndoCount();
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> registrations;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    MaterialCookCatalog catalog;
    EditDocuments documents;
    EditCommands commands;
    editor::AssetPreSaveHooks preSave;
    UniquePtr<AssetEditing> editing;
    material_editor_test::AppliedAssetReaderFake applied;
    UniquePtr<MaterialInstanceEditing> instances;
    AssetDocument* document = nullptr;
    uint64 requests = 0;
    bool ok = false;
};

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
