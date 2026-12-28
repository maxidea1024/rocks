#include "NamedAssetReader.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Material/Material.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialScalarParameterNames.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <MeshTools/MorphTargetEditing.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace named_asset_reader_file {

namespace {

// 부모를 따라가는 상한이다. 서로 가리키는 인스턴스에서 멈춘다.
constexpr uint32 MaxMaterialParents = 64;

bool HoldsNames(TypeId type, AnimationNameKind kind) noexcept {
    return type == TypeIdOf<AnimationClip>() ||
           (type == TypeIdOf<AnimationComposition>() && kind != AnimationNameKind::SyncMarker) ||
           (kind == AnimationNameKind::Curve &&
            (type == TypeIdOf<Skeleton>() || type == TypeIdOf<SkeletalMesh>()));
}

bool IsMaterialType(TypeId type) noexcept {
    return type == TypeIdOf<Material>() || type == TypeIdOf<MaterialInstance>();
}

Result<void> AddMaterial(Array<AssetId>& materials, AssetId material) noexcept {
    if (material.IsNull()) {
        return Result<void>::Success();
    }

    for (const AssetId known : materials) {
        if (known == material) {
            return Result<void>::Success();
        }
    }

    return materials.TryPushBack(material);
}

} // namespace

} // namespace named_asset_reader_file

using namespace named_asset_reader_file;

NamePool& NamedAssetReader::Names() const noexcept {
    return *packages_.Registry().Names();
}

Result<void> NamedAssetReader::ReadTags(const AssetIndexEntry& entry, StringView key,
                                        Array<NameTextId>& out) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != key) {
            continue;
        }

        const auto text = texts_.Add(tag.value.View());
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = out.TryPushBack(text.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NamedAssetReader::AddTexts(Span<const Name> names, Array<NameTextId>& out) noexcept {
    for (const Name name : names) {
        const auto lease = Names().Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const auto text = texts_.Add(lease.Value().View());
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto added = out.TryPushBack(text.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NamedAssetReader::ReadIndexed(const AssetIndexEntry& entry, AnimationNameKind kind,
                                           NamedAsset& out) noexcept {
    out.type = {};
    if (!HoldsNames(entry.type, kind)) {
        return Result<void>::Success();
    }

    out.id = entry.id;
    const bool mesh = entry.type == TypeIdOf<SkeletalMesh>();
    out.skeleton = entry.type == TypeIdOf<Skeleton>() ? entry.id : AssetId{};
    const AssetIndex& index = *packages_.Index();
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        // 색인에 없거나 같은 id가 둘인 대상은 형식을 모른다.
        const auto target = index.FindById(dependency.asset);
        if (!target) {
            continue;
        }

        const TypeId type = target.Value()->type;
        if (out.skeleton.IsNull() && type == TypeIdOf<Skeleton>()) {
            out.skeleton = dependency.asset;
        } else if (mesh && IsMaterialType(type)) {
            if (auto added = AddMaterial(out.materials, dependency.asset); !added) {
                return added;
            }
        }
    }

    auto read = ReadTags(entry, AnimationNameTagKey(kind), out.names);
    if (read && mesh) {
        read = ReadTags(entry, MorphTargetTagKey, out.morphs);
    }

    if (read) {
        out.type = entry.type;
    }

    return read;
}

Result<void> NamedAssetReader::ReadOpen(const EditorPackageInfo& info, AnimationNameKind kind,
                                        NamedAsset& out) noexcept {
    out.type = {};
    ObjectRegistry& registry = packages_.Registry();
    const auto object = registry.FindChild(packages_.Access(), info.package, StringView());
    if (!object) {
        return object.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                     : Result<void>::Failure(object.Error());
    }

    const auto lease = registry.AcquireType(packages_.Access(), object.Value());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const TypeId type = lease.Value().Schema().id;
    if (!HoldsNames(type, kind)) {
        return Result<void>::Success();
    }

    out.id = info.id;
    auto read = type == TypeIdOf<Skeleton>()       ? ReadSkeleton(object.Value(), out)
                : type == TypeIdOf<SkeletalMesh>() ? ReadMesh(object.Value(), out)
                                                   : ReadAnimation(object.Value(), type, kind, out);
    if (read) {
        out.type = type;
    }

    return read;
}

Result<void> NamedAssetReader::ReadSkeleton(ObjectHandle object, NamedAsset& out) noexcept {
    out.skeleton = out.id;
    Array<Name> names(allocator_);
    auto read = ReadObject<Skeleton>(packages_.Registry(), packages_.Access(), object,
                                     [&names](const Skeleton& value) noexcept {
                                         return CollectCurveInfoNames(value.curves.View(), names);
                                     });
    return read ? AddTexts(names.View(), out.names) : Move(read);
}

Result<void> NamedAssetReader::ReadMesh(ObjectHandle object, NamedAsset& out) noexcept {
    // 값을 빌린 동안에는 다른 객체를 찾지 않는다.
    ObjectHandle skeleton{};
    Array<ObjectHandle> materials(allocator_);
    Array<Name> names(allocator_);
    Array<Name> morphs(allocator_);
    auto read = ReadObject<SkeletalMesh>(
        packages_.Registry(), packages_.Access(), object,
        [&](const SkeletalMesh& mesh) noexcept -> Result<void> {
            skeleton = mesh.skeleton.Handle();
            for (usize index = 0; index < mesh.materialSlots.Size(); ++index) {
                const MeshMaterialSlot& slot = mesh.materialSlots[index];
                if (!materials.TryPushBack(slot.material.Handle()) ||
                    !materials.TryPushBack(slot.overlayMaterial.Handle())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            auto collected = CollectCurveInfoNames(mesh.curves.View(), names);
            return collected ? CollectMorphTargetNames(mesh, Names(), morphs) : Move(collected);
        });
    if (read) {
        read = AddTexts(names.View(), out.names);
    }

    if (read) {
        read = AddTexts(morphs.View(), out.morphs);
    }

    if (!read) {
        return read;
    }

    const auto skeletonId = PackageOf(skeleton);
    if (!skeletonId) {
        return Result<void>::Failure(skeletonId.Error());
    }

    out.skeleton = skeletonId.Value();
    for (const ObjectHandle material : materials) {
        const auto id = PackageOf(material);
        auto added =
            id ? AddMaterial(out.materials, id.Value()) : Result<void>::Failure(id.Error());
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NamedAssetReader::ReadAnimation(ObjectHandle object, TypeId type,
                                             AnimationNameKind kind, NamedAsset& out) noexcept {
    ObjectHandle skeleton{};
    Array<Name> names(allocator_);
    auto read = type == TypeIdOf<AnimationComposition>()
                    ? ReadObject<AnimationComposition>(
                          packages_.Registry(), packages_.Access(), object,
                          [&](const AnimationComposition& composition) noexcept {
                              skeleton = composition.skeleton.Handle();
                              return CollectCompositionNames(composition, kind, names);
                          })
                    : ReadObject<AnimationClip>(packages_.Registry(), packages_.Access(), object,
                                                [&](const AnimationClip& clip) noexcept {
                                                    skeleton = clip.skeleton.Handle();
                                                    return CollectClipNames(clip, kind, names);
                                                });
    if (read) {
        read = AddTexts(names.View(), out.names);
    }

    if (!read) {
        return read;
    }

    const auto id = PackageOf(skeleton);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    out.skeleton = id.Value();
    return Result<void>::Success();
}

Result<AssetId> NamedAssetReader::PackageOf(ObjectHandle object) noexcept {
    return object.IsNull() ? Result<AssetId>::Success(AssetId{})
                           : OutermostPackageId(packages_.Registry(), packages_.Access(), object);
}

Result<AssetId> NamedAssetReader::FindBaseMaterial(AssetId material) noexcept {
    ObjectRegistry& registry = packages_.Registry();
    const AssetIndex& index = *packages_.Index();
    for (uint32 step = 0; step < MaxMaterialParents && !material.IsNull(); ++step) {
        AssetId parent{};
        if (const EditorPackageInfo* const info = packages_.Find(material)) {
            const auto object = registry.FindChild(packages_.Access(), info->package, StringView());
            const auto lease = object ? registry.AcquireType(packages_.Access(), object.Value())
                                      : Result<TypeLease>::Failure(object.Error());
            if (!lease) {
                return Result<AssetId>::Failure(lease.Error());
            }

            const TypeId type = lease.Value().Schema().id;
            if (type != TypeIdOf<MaterialInstance>()) {
                return Result<AssetId>::Success(type == TypeIdOf<Material>() ? material
                                                                             : AssetId{});
            }

            ObjectHandle target{};
            if (auto read = ReadObject<MaterialInstance>(
                    packages_.Registry(), packages_.Access(), object.Value(),
                    [&target](const MaterialInstance& instance) noexcept {
                        target = instance.parent.Handle();
                        return Result<void>::Success();
                    });
                !read) {
                return Result<AssetId>::Failure(read.Error());
            }

            const auto id = PackageOf(target);
            if (!id) {
                return Result<AssetId>::Failure(id.Error());
            }

            parent = id.Value();
        } else {
            const auto entry = index.FindById(material);
            if (!entry) {
                return Result<AssetId>::Success(AssetId{});
            }

            if (entry.Value()->type != TypeIdOf<MaterialInstance>()) {
                return Result<AssetId>::Success(
                    entry.Value()->type == TypeIdOf<Material>() ? material : AssetId{});
            }

            // 인스턴스가 기대는 머티리얼은 부모뿐이다(레이어는 머티리얼 함수다).
            for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
                const auto target = index.FindById(dependency.asset);
                if (target && IsMaterialType(target.Value()->type)) {
                    parent = dependency.asset;
                    break;
                }
            }
        }

        material = parent;
    }

    return Result<AssetId>::Success(AssetId{});
}

Result<void> NamedAssetReader::ReadParameters(AssetId material, Array<NameTextId>& out) noexcept {
    const auto base = FindBaseMaterial(material);
    if (!base || base.Value().IsNull()) {
        return base ? Result<void>::Success() : Result<void>::Failure(base.Error());
    }

    const EditorPackageInfo* const info = packages_.Find(base.Value());
    if (info == nullptr) {
        const auto entry = packages_.Index()->FindById(base.Value());
        return entry ? ReadTags(*entry.Value(), MaterialScalarParameterTagKey, out)
                     : Result<void>::Failure(entry.Error());
    }

    const auto object =
        packages_.Registry().FindChild(packages_.Access(), info->package, StringView());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    Array<Name> names(allocator_);
    auto read = ReadObject<Material>(packages_.Registry(), packages_.Access(), object.Value(),
                                     [&](const Material& value) noexcept {
                                         return CollectMaterialScalarParameterNames(
                                             Names(), value.graph, names);
                                     });
    return read ? AddTexts(names.View(), out) : Move(read);
}

} // namespace rocks::editor
