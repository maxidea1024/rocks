#include "MaterialCookLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialReferenceTables.h>
#include <Material/MaterialUnknownNodes.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SubsurfaceProfile.generated.h>
#include <Material/ToonProfile.generated.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/Texture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>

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
    VirtualTextures,
    ToonProfiles,
    SpecularProfiles,
    PhysicalMaterials
};

constexpr ReferenceTable AllTables[] = {
    ReferenceTable::Textures,           ReferenceTable::Collections,
    ReferenceTable::SubsurfaceProfiles, ReferenceTable::SparseVolumeTextures,
    ReferenceTable::VirtualTextures,    ReferenceTable::ToonProfiles,
    ReferenceTable::SpecularProfiles,   ReferenceTable::PhysicalMaterials};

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
    case ReferenceTable::VirtualTextures:
        return role == MaterialAssetReferenceRole::VirtualTexture;
    case ReferenceTable::ToonProfiles:
        return role == MaterialAssetReferenceRole::ToonProfile;
    case ReferenceTable::SpecularProfiles:
        return role == MaterialAssetReferenceRole::SpecularProfile;
    case ReferenceTable::PhysicalMaterials:
        return role == MaterialAssetReferenceRole::PhysicalMaterial;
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

// field를 values로 채운다(전의 값은 지운다).
template <typename T>
Result<void> FillField(const MaterialCookGatherContext& context, ObjectHandle owner,
                       ObjectRefArray<T>& field, const Array<ObjectHandle>& values) noexcept {
    if (auto cleared = context.registry->ClearReferences(context.access, owner, field); !cleared) {
        return cleared;
    }

    for (ObjectHandle handle : values) {
        if (auto added = context.registry->AddReference(context.access, owner, field, handle);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// field를 values로 바꾸고 values에는 전의 값을 남긴다. 다르면 changed를 켠다. 실패하면 field를 전의
// 값으로 되돌리고 values는 그대로다.
template <typename T>
Result<void> ExchangeField(const MaterialCookGatherContext& context, ObjectHandle owner,
                           ObjectRefArray<T>& field, Array<ObjectHandle>& values,
                           bool& changed) noexcept {
    if (SameHandles(field, values)) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> previous(values.GetAllocator());
    for (usize index = 0; index < field.Size(); ++index) {
        if (auto pushed = previous.TryPushBack(field[index]); !pushed) {
            return pushed;
        }
    }

    if (auto filled = FillField(context, owner, field, values); !filled) {
        if (auto restored = FillField(context, owner, field, previous); !restored) {
            Log::Error(LogMaterialCook, "Material reference table could not be restored: {Error}",
                       restored.Error());
        }

        return filled;
    }

    values = Move(previous);
    changed = true;
    return Result<void>::Success();
}

// 여덟 테이블을 필드와 맞바꾼다(ExchangeField). 하나라도 실패하면 이미 바꾼 테이블도 되돌린다: 반만
// 바뀐 테이블이 에셋에 남으면 그다음 저장이 그것을 디스크에 쓴다.
template <typename TextureField, typename CollectionField, typename SubsurfaceField,
          typename VolumeField, typename VirtualField, typename ToonField, typename SpecularField,
          typename PhysicalField>
Result<void> ExchangeFields(const MaterialCookGatherContext& context, ObjectHandle owner,
                            TextureField& textures, CollectionField& collections,
                            SubsurfaceField& subsurfaceProfiles, VolumeField& volumes,
                            VirtualField& virtualTextures, ToonField& toonProfiles,
                            SpecularField& specularProfiles, PhysicalField& physicalMaterials,
                            MaterialReferenceTables& own, bool& changed) noexcept {
    const auto exchange = [&](ReferenceTable table) noexcept -> Result<void> {
        switch (table) {
        case ReferenceTable::Textures:
            return ExchangeField(context, owner, textures, own.textures, changed);
        case ReferenceTable::Collections:
            return ExchangeField(context, owner, collections, own.collections, changed);
        case ReferenceTable::SubsurfaceProfiles:
            return ExchangeField(context, owner, subsurfaceProfiles, own.subsurfaceProfiles,
                                 changed);
        case ReferenceTable::SparseVolumeTextures:
            return ExchangeField(context, owner, volumes, own.sparseVolumeTextures, changed);
        case ReferenceTable::VirtualTextures:
            return ExchangeField(context, owner, virtualTextures, own.virtualTextures, changed);
        case ReferenceTable::ToonProfiles:
            return ExchangeField(context, owner, toonProfiles, own.toonProfiles, changed);
        case ReferenceTable::SpecularProfiles:
            return ExchangeField(context, owner, specularProfiles, own.specularProfiles, changed);
        case ReferenceTable::PhysicalMaterials:
            break;
        }

        return ExchangeField(context, owner, physicalMaterials, own.physicalMaterials, changed);
    };

    for (usize at = 0; at < sizeof(AllTables) / sizeof(AllTables[0]); ++at) {
        auto done = exchange(AllTables[at]);
        if (done) {
            continue;
        }

        while (at-- > 0) {
            if (auto restored = exchange(AllTables[at]); !restored) {
                Log::Error(LogMaterialCook,
                           "Material reference table could not be restored: {Error}",
                           restored.Error());
            }
        }

        changed = false;
        return done;
    }

    return Result<void>::Success();
}

// handle 목록에 handle이 있는가.
bool HasHandle(Span<const ObjectHandle> list, ObjectHandle handle) noexcept {
    for (ObjectHandle item : list) {
        if (item == handle) {
            return true;
        }
    }

    return false;
}

Array<ObjectHandle>& TableOf(MaterialReferenceTables& tables, ReferenceTable table) noexcept {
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
    case ReferenceTable::PhysicalMaterials:
        return tables.physicalMaterials;
    case ReferenceTable::VirtualTextures:
        return tables.virtualTextures;
    case ReferenceTable::SparseVolumeTextures:
        break;
    }

    return tables.sparseVolumeTextures;
}

void ClearTables(MaterialReferenceTables& tables) noexcept {
    for (ReferenceTable table : AllTables) {
        TableOf(tables, table).Clear();
    }
}

// field에 있고 values에 없는 것을 values의 앞에 둔다(있던 번호를 지킨다).
template <typename T>
Result<void> KeepExisting(const ObjectRefArray<T>& field, Array<ObjectHandle>& values) noexcept {
    Array<ObjectHandle> kept(values.GetAllocator());
    for (usize index = 0; index < field.Size(); ++index) {
        if (auto pushed = kept.TryPushBack(field[index]); !pushed) {
            return pushed;
        }
    }

    for (ObjectHandle handle : values) {
        if (HasHandle(kept.View(), handle)) {
            continue;
        }

        if (auto pushed = kept.TryPushBack(handle); !pushed) {
            return pushed;
        }
    }

    values = Move(kept);
    return Result<void>::Success();
}

// 여덟 필드에 있던 참조를 own에 더한다.
template <typename TextureField, typename CollectionField, typename SubsurfaceField,
          typename VolumeField, typename VirtualField, typename ToonField, typename SpecularField,
          typename PhysicalField>
Result<void>
KeepExistingFields(const TextureField& textures, const CollectionField& collections,
                   const SubsurfaceField& subsurfaceProfiles, const VolumeField& volumes,
                   const VirtualField& virtualTextures, const ToonField& toonProfiles,
                   const SpecularField& specularProfiles, const PhysicalField& physicalMaterials,
                   MaterialReferenceTables& own) noexcept {
    Result<void> kept = KeepExisting(textures, own.textures);
    kept = kept ? KeepExisting(collections, own.collections) : Move(kept);
    kept = kept ? KeepExisting(subsurfaceProfiles, own.subsurfaceProfiles) : Move(kept);
    kept = kept ? KeepExisting(volumes, own.sparseVolumeTextures) : Move(kept);
    kept = kept ? KeepExisting(virtualTextures, own.virtualTextures) : Move(kept);
    kept = kept ? KeepExisting(toonProfiles, own.toonProfiles) : Move(kept);
    kept = kept ? KeepExisting(specularProfiles, own.specularProfiles) : Move(kept);
    return kept ? KeepExisting(physicalMaterials, own.physicalMaterials) : Move(kept);
}

#if ROCKS_WITH_EDITOR_DATA
// 부모 사슬이다(주인 → 루트 쪽 인스턴스, 끝은 루트 Material).
struct InstanceChain {
    ObjectHandle instances[MaxMaterialInstanceChain];
    // 그 인스턴스가 레이어 스택이나 칠 layer weight를 덮는가다(자기 몫이 생긴다).
    bool overridesInputs[MaxMaterialInstanceChain]{};
    // 그 인스턴스에 칠 layer weight가 있는가다.
    bool hasLayerWeights[MaxMaterialInstanceChain]{};
    usize depth = 0;
    ObjectHandle root{};
};

Result<void> ReadChain(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle object, CookDependencyOpener* opener,
                       InstanceChain& out) noexcept {
    ObjectHandle current = object;
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return Result<void>::Failure(step == 0 ? ErrorCode::InvalidArgument
                                                   : ErrorCode::NotFound);
        }

        if (auto found = registry.Resolve<Material>(access, current)) {
            out.root = current;
            return Result<void>::Success();
        } else if (found.Error() != ErrorCode::TypeMismatch) {
            return Result<void>::Failure(found.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            break;
        }

        auto borrow = registry.Resolve<MaterialInstance>(access, current);
        auto pointer =
            borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        out.instances[out.depth] = current;
        out.hasLayerWeights[out.depth] = !pointer.Value()->staticLayerWeights.IsEmpty();
        out.overridesInputs[out.depth] =
            pointer.Value()->overridesLayerStack || out.hasLayerWeights[out.depth];
        ++out.depth;
        auto parent = FollowMaterialAsset(opener, pointer.Value()->parent.Handle());
        if (!parent) {
            return Result<void>::Failure(parent.Error());
        }

        current = parent.Value();
    }

    Log::Error(LogMaterialCook, "Material instance parent chain exceeds {Limit} steps",
               static_cast<uint64>(MaxMaterialInstanceChain));
    return Result<void>::Failure(ErrorCode::CorruptData);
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

// 칠 layer weight가 쓰는 엔진 텍스처가 열렸는가다. 열리지 않았는데 테이블을 만들면 있던 참조를
// 지우고 성공해 버린다.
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

// root의 그래프와 layers의 함수, 칠 layer weight가 닿는 참조를 모은다. 모르는 노드가 있으면
// hasUnknownNodes를 켠다.
Result<void> GatherRoot(const MaterialCookGatherContext& context, ObjectHandle root,
                        Span<const material::MaterialLayerOverride> layers,
                        Span<const material::MaterialStaticLayerWeight> layerWeights,
                        MaterialCookSources& sources, bool& hasUnknownNodes) noexcept {
    Array<MaterialCookReference> extra(context.registry->ObjectAllocator());
    if (auto added = AddMaterialVariantReferences(layers, layerWeights, extra); !added) {
        return added;
    }

    auto borrow = context.registry->Resolve<Material>(context.access, root);
    auto pointer = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    if (auto gathered = sources.Gather(context, pointer.Value()->graph, extra.View()); !gathered) {
        return gathered;
    }

    auto unknown = HasUnknownNodes(context, pointer.Value()->graph, sources);
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    hasUnknownNodes = hasUnknownNodes || unknown.Value();
    return Result<void>::Success();
}

// sources의 참조 가운데 out.all에 없는 것을 out.all 뒤와 out.own에 더한다.
Result<void> AppendNew(const MaterialCookSources& sources,
                       MaterialCookReferenceTables& out) noexcept {
    Array<ObjectHandle> found(out.all.textures.GetAllocator());
    for (ReferenceTable table : AllTables) {
        found.Clear();
        if (auto collected = HandlesOf(sources, table, found); !collected) {
            return collected;
        }

        Array<ObjectHandle>& all = TableOf(out.all, table);
        for (ObjectHandle handle : found) {
            if (HasHandle(all.View(), handle)) {
                continue;
            }

            if (auto pushed = all.TryPushBack(handle); !pushed) {
                return pushed;
            }

            if (auto pushed = TableOf(out.own, table).TryPushBack(handle); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}
#endif

} // namespace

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

Result<void> CollectMaterialReferenceTables(const MaterialCookGatherContext& context,
                                            ObjectHandle object,
                                            const MaterialCookSources* gathered,
                                            MaterialCookReferenceTables& out) noexcept {
    ClearTables(out.all);
    ClearTables(out.own);
    out.hasUnknownNodes = false;
#if ROCKS_WITH_EDITOR_DATA
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    InstanceChain chain;
    if (auto read = ReadChain(registry, context.access, object, context.opener, chain); !read) {
        return read;
    }

    // 테이블을 더하는 인스턴스 가운데 object에 가장 가까운 것이다(없으면 depth). object의 유효
    // 레이어 스택과 칠 layer weight는 그 인스턴스의 것과 같으므로 gathered는 그 단계의 모으기
    // 결과다.
    usize last = 0;
    while (last < chain.depth && !chain.overridesInputs[last]) {
        ++last;
    }

    Allocator& allocator = registry.ObjectAllocator();
    {
        MaterialCookSources sources(allocator);
        const bool usesGathered = gathered != nullptr && last == chain.depth;
        if (!usesGathered) {
            if (auto done = GatherRoot(context, chain.root, {}, {}, sources, out.hasUnknownNodes);
                !done) {
                return done;
            }
        }

        if (auto added = AppendNew(usesGathered ? *gathered : sources, out); !added) {
            return added;
        }
    }

    // 루트 쪽부터 본 가장 가까운 목록이 칠 layer weight를 정한다. 하나라도 있으면 비지 않는다.
    bool hasLayerWeights = false;
    for (usize at = chain.depth; at-- > 0;) {
        ClearTables(out.own);
        hasLayerWeights = hasLayerWeights || chain.hasLayerWeights[at];
        if (!chain.overridesInputs[at]) {
            continue;
        }

        MaterialCookSources sources(allocator);
        const bool usesGathered = gathered != nullptr && at == last;
        if (!usesGathered) {
            MaterialStaticVariantInputs inputs(allocator);
            if (auto resolved = ResolveMaterialStaticVariantInputs(
                    registry, context.access, chain.instances[at], inputs, context.opener);
                !resolved) {
                return resolved;
            }

            if (auto done = GatherRoot(context, chain.root, inputs.layers.View(),
                                       inputs.layerWeights.View(), sources, out.hasUnknownNodes);
                !done) {
                return done;
            }
        }

        const MaterialCookSources& found = usesGathered ? *gathered : sources;
        if (hasLayerWeights) {
            if (auto checked = CheckEmptyWeightmap(found); !checked) {
                return checked;
            }
        }

        if (auto added = AppendNew(found, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
#else
    (void)context;
    (void)object;
    (void)gathered;
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> ExchangeMaterialReferences(const MaterialCookGatherContext& context,
                                        ObjectHandle object, MaterialReferenceTables& own,
                                        bool& changed) noexcept {
    changed = false;
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    if (auto borrow = registry.Resolve<Material>(context.access, object)) {
        auto pointer = borrow.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        Material& value = *pointer.Value();
        return ExchangeFields(context, object, value.referencedTextures, value.parameterCollections,
                              value.subsurfaceProfiles, value.referencedSparseVolumeTextures,
                              value.referencedVirtualTextures, value.toonProfiles,
                              value.specularProfiles, value.referencedPhysicalMaterials, own,
                              changed);
    } else if (borrow.Error() != ErrorCode::TypeMismatch) {
        return Result<void>::Failure(borrow.Error());
    }

    auto borrow = registry.Resolve<MaterialInstance>(context.access, object);
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    MaterialInstance& value = *pointer.Value();
    return ExchangeFields(context, object, value.layerTextures, value.layerCollections,
                          value.layerSubsurfaceProfiles, value.layerSparseVolumeTextures,
                          value.layerVirtualTextures, value.layerToonProfiles,
                          value.layerSpecularProfiles, value.layerPhysicalMaterials, own, changed);
}

namespace {

// 만든 테이블로 필드를 바꾼다. 모르는 노드가 있으면 있던 참조를 지우지 않는다.
Result<void> ApplyReferenceTables(const MaterialCookGatherContext& context, ObjectHandle object,
                                  MaterialCookReferenceTables& tables, bool& changed) noexcept {
    if (!tables.hasUnknownNodes) {
        return ExchangeMaterialReferences(context, object, tables.own, changed);
    }

    ObjectRegistry& registry = *context.registry;
    Result<void> kept = Result<void>::Success();
    if (auto material = registry.Resolve<Material>(context.access, object)) {
        auto pointer = material.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        const Material& value = *pointer.Value();
        kept = KeepExistingFields(value.referencedTextures, value.parameterCollections,
                                  value.subsurfaceProfiles, value.referencedSparseVolumeTextures,
                                  value.referencedVirtualTextures, value.toonProfiles,
                                  value.specularProfiles, value.referencedPhysicalMaterials,
                                  tables.own);
    } else {
        auto instance = registry.Resolve<MaterialInstance>(context.access, object);
        auto pointer = instance ? instance.Value().Get()
                                : Result<MaterialInstance*>::Failure(instance.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        const MaterialInstance& value = *pointer.Value();
        kept = KeepExistingFields(
            value.layerTextures, value.layerCollections, value.layerSubsurfaceProfiles,
            value.layerSparseVolumeTextures, value.layerVirtualTextures, value.layerToonProfiles,
            value.layerSpecularProfiles, value.layerPhysicalMaterials, tables.own);
    }

    return kept ? ExchangeMaterialReferences(context, object, tables.own, changed) : Move(kept);
}

} // namespace

Result<void> SyncMaterialReferences(const MaterialCookGatherContext& context, ObjectHandle material,
                                    bool& changed) noexcept {
    changed = false;
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Material이 아니면 TypeMismatch다.
    if (auto borrow = context.registry->Resolve<Material>(context.access, material); !borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    MaterialCookReferenceTables tables(context.registry->ObjectAllocator());
    if (auto collected = CollectMaterialReferenceTables(context, material, nullptr, tables);
        !collected) {
        return collected;
    }

    return ApplyReferenceTables(context, material, tables, changed);
}

Result<void> SyncMaterialInstanceReferences(const MaterialCookGatherContext& context,
                                            ObjectHandle instance, bool& changed) noexcept {
    changed = false;
    if (context.registry == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MaterialCookReferenceTables tables(context.registry->ObjectAllocator());
    bool variant = false;
    {
        auto borrow = context.registry->Resolve<MaterialInstance>(context.access, instance);
        auto pointer =
            borrow ? borrow.Value().Get() : Result<MaterialInstance*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        variant =
            pointer.Value()->overridesLayerStack || !pointer.Value()->staticLayerWeights.IsEmpty();
    }

    // 레이어 스택도 칠 layer weight도 덮지 않으면 자기 몫이 없다(부모를 읽지 않고 비운다).
    if (variant) {
        if (auto collected = CollectMaterialReferenceTables(context, instance, nullptr, tables);
            !collected) {
            return collected;
        }
    }

    return ApplyReferenceTables(context, instance, tables, changed);
}

} // namespace rocks
