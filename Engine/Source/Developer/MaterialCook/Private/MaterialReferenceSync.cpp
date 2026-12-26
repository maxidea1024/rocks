#include "MaterialCookLog.h"

#include <Base/Compiler.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/MaterialUnknownNodes.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/ToonProfile.generated.h>
#include <MaterialCompiler/MaterialGraphSnapshot.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/Texture.generated.h>

// 참조 동기화다(Docs/Design/MaterialSystem 12.8절 MS3c·6.14절 1항, Renderer 32.6.5절 — subsurface
// profile 테이블).
namespace rocks {

namespace {

using material::MaterialAssetReferenceRole;

// Material 참조 테이블 종류다(테이블마다 번호 공간이 따로다).
enum class ReferenceTable : uint8 {
    Textures,
    Collections,
    SubsurfaceProfiles,
    SparseVolumeTextures,
    ToonProfiles,
    SpecularProfiles
};

// role이 table에 드는가.
bool InTable(MaterialAssetReferenceRole role, ReferenceTable table) noexcept {
    switch (table) {
    case ReferenceTable::Textures:
        return role == MaterialAssetReferenceRole::Texture ||
               role == MaterialAssetReferenceRole::CurveAtlas;
    case ReferenceTable::Collections:
        return role == MaterialAssetReferenceRole::Collection;
    case ReferenceTable::SubsurfaceProfiles:
        return role == MaterialAssetReferenceRole::SubsurfaceProfile;
    case ReferenceTable::SparseVolumeTextures:
        return role == MaterialAssetReferenceRole::SparseVolumeTexture;
    case ReferenceTable::ToonProfiles:
        return role == MaterialAssetReferenceRole::ToonProfile;
    case ReferenceTable::SpecularProfiles:
        return role == MaterialAssetReferenceRole::SpecularProfile;
    }

    return false;
}

// sources에서 table에 드는 열린 참조의 handle을 out에 모은다((역할, AssetId) 순 — sources 순서,
// 같은 handle은 한 번).
Result<void> HandlesOf(const MaterialCookSources& sources, ReferenceTable table,
                       Array<ObjectHandle>& out) noexcept {
    for (const MaterialCookReference& reference : sources.References()) {
        if (!InTable(reference.role, table) || reference.object.IsNull()) {
            continue;
        }

        bool seen = false;
        for (ObjectHandle existing : out) {
            seen = seen || existing == reference.object;
        }

        if (!seen) {
            if (auto pushed = out.TryPushBack(reference.object); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// sources의 여섯 테이블 handle이다.
Result<void> HandlesOf(const MaterialCookSources& sources, MaterialReferenceTables& out) noexcept {
    if (auto collected = HandlesOf(sources, ReferenceTable::Textures, out.textures); !collected) {
        return collected;
    }

    if (auto collected = HandlesOf(sources, ReferenceTable::Collections, out.collections);
        !collected) {
        return collected;
    }

    if (auto collected =
            HandlesOf(sources, ReferenceTable::SubsurfaceProfiles, out.subsurfaceProfiles);
        !collected) {
        return collected;
    }

    if (auto collected =
            HandlesOf(sources, ReferenceTable::SparseVolumeTextures, out.sparseVolumeTextures);
        !collected) {
        return collected;
    }

    if (auto collected = HandlesOf(sources, ReferenceTable::ToonProfiles, out.toonProfiles);
        !collected) {
        return collected;
    }

    return HandlesOf(sources, ReferenceTable::SpecularProfiles, out.specularProfiles);
}

template <typename T>
bool SameHandles(const ObjectRefArray<T>& field, const Array<ObjectHandle>& wanted) noexcept {
    if (field.Size() != wanted.Size()) {
        return false;
    }

    for (usize index = 0; index < wanted.Size(); ++index) {
        if (!(field[index] == wanted[index])) {
            return false;
        }
    }

    return true;
}

template <typename T>
bool ReferenceFieldContains(const ObjectRefArray<T>& field, ObjectHandle handle) noexcept {
    for (usize index = 0; index < field.Size(); ++index) {
        if (field[index] == handle) {
            return true;
        }
    }

    return false;
}

template <typename T>
bool ContainsAll(const ObjectRefArray<T>& field, const Array<ObjectHandle>& wanted,
                 ObjectHandle& missing) noexcept {
    for (ObjectHandle handle : wanted) {
        if (!ReferenceFieldContains(field, handle)) {
            missing = handle;
            return false;
        }
    }

    return true;
}

// root와 모은 그래프 가운데 등록되지 않은 종류의 노드가 있는가다. 그 노드가 무엇을 참조하는지 알 수
// 없으므로 있던 참조를 지우면 안 된다(지형 14.6.1절). 오류: 이름 조회 오류, 할당 실패.
Result<bool> HasUnknownNodes(const MaterialCookGatherContext& context,
                             const nodegraph::GraphDocument& root,
                             const MaterialCookSources& sources) noexcept {
    NamePool& names = *context.registry->Names();
    auto unknown = FindUnknownMaterialNodes(*context.nodes, names, root);
    for (usize index = 0; unknown && unknown.Value().count == 0 && index < sources.GraphCount();
         ++index) {
        if (const nodegraph::GraphDocument* document = sources.Graph(index).document) {
            unknown = FindUnknownMaterialNodes(*context.nodes, names, *document);
        }
    }

    return unknown ? Result<bool>::Success(unknown.Value().count != 0)
                   : Result<bool>::Failure(unknown.Error());
}

// field를 wanted로 바꾼다. addOnly면 없는 것만 끝에 더하고 지우지 않는다. 바뀌면 changed를 켠다.
template <typename T>
Result<void> SyncField(const MaterialCookGatherContext& context, ObjectHandle owner,
                       ObjectRefArray<T>& field, const Array<ObjectHandle>& wanted, bool addOnly,
                       bool& changed) noexcept {
    if (addOnly) {
        for (ObjectHandle handle : wanted) {
            if (ReferenceFieldContains(field, handle)) {
                continue;
            }

            if (auto added = context.registry->AddReference(context.access, owner, field, handle);
                !added) {
                return added;
            }

            changed = true;
        }

        return Result<void>::Success();
    }

    if (SameHandles(field, wanted)) {
        return Result<void>::Success();
    }

    if (auto cleared = context.registry->ClearReferences(context.access, owner, field); !cleared) {
        return cleared;
    }

    for (ObjectHandle handle : wanted) {
        if (auto added = context.registry->AddReference(context.access, owner, field, handle);
            !added) {
            return added;
        }
    }

    changed = true;
    return Result<void>::Success();
}

} // namespace

Result<void> CollectMaterialReferenceTables(const MaterialCookSources& sources,
                                            MaterialReferenceTables& out) noexcept {
    out.textures.Clear();
    out.collections.Clear();
    out.subsurfaceProfiles.Clear();
    out.sparseVolumeTextures.Clear();
    out.toonProfiles.Clear();
    return HandlesOf(sources, out);
}

Result<void>
AddMaterialVariantReferences(Span<const material::MaterialLayerOverride> layers,
                             Span<const material::MaterialStaticLayerWeight> layerWeights,
                             Array<MaterialCookReference>& out) noexcept {
    for (const material::MaterialLayerOverride& layer : layers) {
        const Guid functions[] = {layer.layer, layer.blend};
        for (const Guid function : functions) {
            if (function == Guid{}) {
                continue;
            }

            if (auto pushed = out.TryPushBack(MaterialCookReference{
                    MaterialAssetReferenceRole::Function, AssetId{function}, {}});
                !pushed) {
                return pushed;
            }
        }
    }

    if (layerWeights.IsEmpty()) {
        return Result<void>::Success();
    }

    return out.TryPushBack(MaterialCookReference{
        MaterialAssetReferenceRole::Texture, material::EmptyWeightmapTextureId, {}});
}

Result<void> SyncMaterialReferences(const MaterialCookGatherContext& context, ObjectHandle material,
                                    bool& changed) noexcept {
    changed = false;
#if ROCKS_WITH_EDITOR_DATA
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.registry->ObjectAllocator();
    MaterialCookSources sources(allocator);
    bool addOnly = false;
    {
        auto borrow = context.registry->Resolve<Material>(context.access, material);
        auto pointer = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        if (auto gathered = sources.Gather(context, pointer.Value()->graph); !gathered) {
            return gathered;
        }

        auto unknown = HasUnknownNodes(context, pointer.Value()->graph, sources);
        if (!unknown) {
            return Result<void>::Failure(unknown.Error());
        }

        addOnly = unknown.Value();
    }

    MaterialReferenceTables wanted(allocator);
    if (auto collected = HandlesOf(sources, wanted); !collected) {
        return collected;
    }

    auto borrow = context.registry->Resolve<Material>(context.access, material);
    auto pointer = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    Material& value = *pointer.Value();
    if (auto synced = SyncField(context, material, value.referencedTextures, wanted.textures,
                                addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced = SyncField(context, material, value.parameterCollections, wanted.collections,
                                addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced = SyncField(context, material, value.subsurfaceProfiles,
                                wanted.subsurfaceProfiles, addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced = SyncField(context, material, value.referencedSparseVolumeTextures,
                                wanted.sparseVolumeTextures, addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced =
            SyncField(context, material, value.toonProfiles, wanted.toonProfiles, addOnly, changed);
        !synced) {
        return synced;
    }

    return SyncField(context, material, value.specularProfiles, wanted.specularProfiles, addOnly,
                     changed);
#else
    (void)context;
    (void)material;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<bool> MaterialReferencesInSync(const MaterialCookGatherContext& context,
                                      ObjectHandle material, const MaterialCookSources& sources,
                                      AssetId& missing) noexcept {
    Allocator& allocator = context.registry->ObjectAllocator();
    MaterialReferenceTables wanted(allocator);
    if (auto collected = HandlesOf(sources, wanted); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    auto borrow = context.registry->Resolve<Material>(context.access, material);
    auto pointer = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<bool>::Failure(pointer.Error());
    }

    ObjectHandle absent{};
    if (ContainsAll(pointer.Value()->referencedTextures, wanted.textures, absent) &&
        ContainsAll(pointer.Value()->parameterCollections, wanted.collections, absent) &&
        ContainsAll(pointer.Value()->subsurfaceProfiles, wanted.subsurfaceProfiles, absent) &&
        ContainsAll(pointer.Value()->toonProfiles, wanted.toonProfiles, absent) &&
        ContainsAll(pointer.Value()->specularProfiles, wanted.specularProfiles, absent) &&
        ContainsAll(pointer.Value()->referencedSparseVolumeTextures, wanted.sparseVolumeTextures,
                    absent)) {
        return Result<bool>::Success(true);
    }

    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.object == absent) {
            missing = reference.asset;
            break;
        }
    }

    return Result<bool>::Success(false);
}

namespace {

// handle 목록에 handle이 있는가.
bool HasHandle(Span<const ObjectHandle> list, ObjectHandle handle) noexcept {
    for (ObjectHandle item : list) {
        if (item == handle) {
            return true;
        }
    }

    return false;
}

// table 종류의 테이블이다(Tables는 MaterialReferenceTables — const 여부를 따른다).
template <typename Tables>
auto TableOf(Tables& tables, ReferenceTable table) noexcept -> decltype((tables.textures)) {
    switch (table) {
    case ReferenceTable::Textures:
        return tables.textures;
    case ReferenceTable::Collections:
        return tables.collections;
    case ReferenceTable::SubsurfaceProfiles:
        return tables.subsurfaceProfiles;
    case ReferenceTable::ToonProfiles:
        return tables.toonProfiles;
    case ReferenceTable::SpecularProfiles:
        return tables.specularProfiles;
    case ReferenceTable::SparseVolumeTextures:
        break;
    }

    return tables.sparseVolumeTextures;
}

constexpr ReferenceTable AllTables[] = {
    ReferenceTable::Textures,           ReferenceTable::Collections,
    ReferenceTable::SubsurfaceProfiles, ReferenceTable::SparseVolumeTextures,
    ReferenceTable::ToonProfiles,       ReferenceTable::SpecularProfiles};

// sources의 참조 가운데 tables에 없는 첫 것의 AssetId다(없으면 null).
AssetId FirstMissing(const MaterialCookSources& sources,
                     const MaterialReferenceTables& tables) noexcept {
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.object.IsNull()) {
            continue;
        }

        for (ReferenceTable table : AllTables) {
            if (InTable(reference.role, table) &&
                !HasHandle(TableOf(tables, table).View(), reference.object)) {
                return reference.asset;
            }
        }
    }

    return AssetId{};
}

#if ROCKS_WITH_EDITOR_DATA
// 칠 layer weight가 쓰는 엔진 텍스처가 열렸는가다. 열리지 않았는데 동기화하면 있던 참조를 지우고
// 성공해 버린다.
Result<void> CheckEmptyWeightmap(const MaterialCookSources& sources) noexcept {
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.asset == material::EmptyWeightmapTextureId && !reference.object.IsNull()) {
            return Result<void>::Success();
        }
    }

    Log::Error(LogMaterialCook,
               "The engine texture /Engine/Materials/T_EmptyWeightmap ({Asset}) could not be "
               "opened; a material instance with layer weights needs it",
               material::EmptyWeightmapTextureId);
    return Result<void>::Failure(ErrorCode::NotFound);
}
#endif

} // namespace

Result<void> SyncMaterialInstanceReferences(const MaterialCookGatherContext& context,
                                            ObjectHandle instance, bool& changed) noexcept {
    changed = false;
#if ROCKS_WITH_EDITOR_DATA
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    ObjectHandle parent{};
    bool variant = false;
    bool addOnly = false;
    {
        auto borrow = registry.Resolve<MaterialInstance>(context.access, instance);
        auto pointer =
            borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        parent = pointer.Value()->parent.Handle();
        variant =
            pointer.Value()->overridesLayerStack || !pointer.Value()->staticLayerWeights.IsEmpty();
    }

    MaterialReferenceTables wanted(allocator);
    // 유효 입력(레이어 스택·칠 layer weight·루트)은 한 번 푼다(덮지 않으면 테이블을 비운다).
    MaterialStaticVariantInputs inputs(allocator);
    if (variant) {
        if (auto resolved =
                ResolveMaterialStaticVariantInputs(registry, context.access, instance, inputs);
            !resolved) {
            return resolved;
        }
    }

    if (!inputs.layers.IsEmpty() || !inputs.layerWeights.IsEmpty()) {
        // 조상 번호 공간(루트 테이블 ++ 부모까지의 레이어 테이블)이다.
        MaterialReferenceTables ancestor(allocator);
        if (auto tables =
                ResolveMaterialReferenceTables(registry, context.access, parent, ancestor);
            !tables) {
            return tables;
        }

        Array<MaterialCookReference> extra(allocator);
        if (auto added = AddMaterialVariantReferences(inputs.layers.View(),
                                                      inputs.layerWeights.View(), extra);
            !added) {
            return added;
        }

        MaterialCookSources sources(allocator);
        {
            auto borrow = registry.Resolve<Material>(context.access, inputs.root);
            auto pointer =
                borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
            if (!pointer) {
                return Result<void>::Failure(pointer.Error());
            }

            if (auto gathered = sources.Gather(context, pointer.Value()->graph, extra.View());
                !gathered) {
                return gathered;
            }

            auto unknown = HasUnknownNodes(context, pointer.Value()->graph, sources);
            if (!unknown) {
                return Result<void>::Failure(unknown.Error());
            }

            addOnly = unknown.Value();
        }

        if (!inputs.layerWeights.IsEmpty()) {
            if (auto checked = CheckEmptyWeightmap(sources); !checked) {
                return checked;
            }
        }

        Array<ObjectHandle> all(allocator);
        for (ReferenceTable table : AllTables) {
            all.Clear();
            if (auto collected = HandlesOf(sources, table, all); !collected) {
                return collected;
            }

            for (ObjectHandle handle : all) {
                if (!HasHandle(TableOf(ancestor, table).View(), handle)) {
                    if (auto pushed = TableOf(wanted, table).TryPushBack(handle); !pushed) {
                        return pushed;
                    }
                }
            }
        }
    }

    auto borrow = registry.Resolve<MaterialInstance>(context.access, instance);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    MaterialInstance& value = *pointer.Value();
    if (auto synced =
            SyncField(context, instance, value.layerTextures, wanted.textures, addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced = SyncField(context, instance, value.layerCollections, wanted.collections,
                                addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced = SyncField(context, instance, value.layerSubsurfaceProfiles,
                                wanted.subsurfaceProfiles, addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced = SyncField(context, instance, value.layerSparseVolumeTextures,
                                wanted.sparseVolumeTextures, addOnly, changed);
        !synced) {
        return synced;
    }

    if (auto synced = SyncField(context, instance, value.layerToonProfiles, wanted.toonProfiles,
                                addOnly, changed);
        !synced) {
        return synced;
    }

    return SyncField(context, instance, value.layerSpecularProfiles, wanted.specularProfiles,
                     addOnly, changed);
#else
    (void)context;
    (void)instance;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<bool> MaterialInstanceReferencesInSync(const MaterialCookGatherContext& context,
                                              ObjectHandle instance,
                                              const MaterialCookSources& sources,
                                              AssetId& missing) noexcept {
    Allocator& allocator = context.registry->ObjectAllocator();
    MaterialReferenceTables tables(allocator);
    if (auto resolved =
            ResolveMaterialReferenceTables(*context.registry, context.access, instance, tables);
        !resolved) {
        return Result<bool>::Failure(resolved.Error());
    }

    missing = FirstMissing(sources, tables);
    return Result<bool>::Success(missing == AssetId{});
}

} // namespace rocks
