#include <Core/Diagnostics/Log.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialReferenceTables.h>
#include <Object/ObjectRegistry.h>

// 텍스처·컬렉션·profile·SVT 번호 공간과 profile override 사슬이다(Docs/Design/MaterialSystem
// 12.10절 MS7a 5항·6.14절 1항, Renderer 32.6.5절).
namespace rocks {

namespace {

constexpr LogCategory LogMaterialReferences{"Material.References"};

template <typename T>
Result<void> AppendHandles(const ObjectRefArray<T>& field, Array<ObjectHandle>& out) noexcept {
    for (usize index = 0; index < field.Size(); ++index) {
        if (auto pushed = out.TryPushBack(field[index]); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 인스턴스 하나의 profile override다. 켜지지 않았으면 false다.
using ProfileOverrideReader = bool (*)(const MaterialInstance& instance,
                                       ObjectHandle& out) noexcept;

bool ReadSubsurfaceProfileOverride(const MaterialInstance& instance, ObjectHandle& out) noexcept {
    out = instance.subsurfaceProfileOverride.Handle();
    return instance.overrideSubsurfaceProfile;
}

bool ReadToonProfileOverride(const MaterialInstance& instance, ObjectHandle& out) noexcept {
    out = instance.toonProfileOverride.Handle();
    return instance.overrideToonProfile;
}

bool ReadSpecularProfileOverride(const MaterialInstance& instance, ObjectHandle& out) noexcept {
    out = instance.specularProfileOverride.Handle();
    return instance.overrideSpecularProfile;
}

// material부터 부모 쪽으로 처음 켜진 override다(없으면 null).
Result<ObjectHandle> ResolveProfileOverride(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            ObjectHandle material,
                                            ProfileOverrideReader read) noexcept {
    using HandleResult = Result<ObjectHandle>;
    if (material.IsNull()) {
        return HandleResult::Failure(ErrorCode::InvalidArgument);
    }

    ObjectHandle current = material;
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return HandleResult::Failure(ErrorCode::NotFound);
        }

        // 루트 머티리얼에는 override가 없다.
        if (auto root = registry.Resolve<Material>(access, current)) {
            return HandleResult::Success(ObjectHandle{});
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return HandleResult::Failure(root.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            Log::Error(LogMaterialReferences,
                       "Material instance parent chain exceeds {Limit} steps",
                       static_cast<uint64>(MaxMaterialInstanceChain));
            return HandleResult::Failure(ErrorCode::CorruptData);
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        auto value = instance ? instance.Value().Get()
                              : Result<MaterialInstance*>::Failure(instance.Error());
        if (!value) {
            return HandleResult::Failure(value.Error());
        }

        ObjectHandle profile{};
        if (read(*value.Value(), profile)) {
            return HandleResult::Success(profile);
        }

        current = value.Value()->parent.Handle();
    }

    return HandleResult::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> ResolveMaterialReferenceTables(ObjectRegistry& registry,
                                            const ObjectAccessContext& access, ObjectHandle owner,
                                            MaterialReferenceTables& out) noexcept {
    out.textures.Clear();
    out.collections.Clear();
    out.subsurfaceProfiles.Clear();
    out.sparseVolumeTextures.Clear();
    out.virtualTextures.Clear();
    out.toonProfiles.Clear();
    out.specularProfiles.Clear();
    if (owner.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 주인 → 루트 인스턴스다.
    ObjectHandle chain[MaxMaterialInstanceChain];
    usize depth = 0;
    ObjectHandle current = owner;
    ObjectHandle root{};
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto found = registry.Resolve<Material>(access, current)) {
            root = current;
            break;
        } else if (found.Error() != ErrorCode::TypeMismatch) {
            return Result<void>::Failure(found.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            Log::Error(LogMaterialReferences,
                       "Material instance parent chain exceeds {Limit} steps",
                       static_cast<uint64>(MaxMaterialInstanceChain));
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        auto value = instance ? instance.Value().Get()
                              : Result<MaterialInstance*>::Failure(instance.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        chain[depth++] = current;
        current = value.Value()->parent.Handle();
    }

    {
        auto lease = registry.Resolve<Material>(access, root);
        auto value = lease ? lease.Value().Get() : Result<Material*>::Failure(lease.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto appended = AppendHandles(value.Value()->referencedTextures, out.textures);
            !appended) {
            return appended;
        }

        if (auto appended = AppendHandles(value.Value()->parameterCollections, out.collections);
            !appended) {
            return appended;
        }

        if (auto appended =
                AppendHandles(value.Value()->subsurfaceProfiles, out.subsurfaceProfiles);
            !appended) {
            return appended;
        }

        if (auto appended = AppendHandles(value.Value()->referencedSparseVolumeTextures,
                                          out.sparseVolumeTextures);
            !appended) {
            return appended;
        }

        if (auto appended =
                AppendHandles(value.Value()->referencedVirtualTextures, out.virtualTextures);
            !appended) {
            return appended;
        }

        if (auto appended = AppendHandles(value.Value()->toonProfiles, out.toonProfiles);
            !appended) {
            return appended;
        }

        if (auto appended = AppendHandles(value.Value()->specularProfiles, out.specularProfiles);
            !appended) {
            return appended;
        }
    }

    // 루트 쪽 → 주인 순이다.
    for (usize at = depth; at-- > 0;) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain[at]);
        auto value =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto appended = AppendHandles(value.Value()->layerTextures, out.textures); !appended) {
            return appended;
        }

        if (auto appended = AppendHandles(value.Value()->layerCollections, out.collections);
            !appended) {
            return appended;
        }

        if (auto appended =
                AppendHandles(value.Value()->layerSubsurfaceProfiles, out.subsurfaceProfiles);
            !appended) {
            return appended;
        }

        if (auto appended =
                AppendHandles(value.Value()->layerSparseVolumeTextures, out.sparseVolumeTextures);
            !appended) {
            return appended;
        }

        if (auto appended = AppendHandles(value.Value()->layerVirtualTextures, out.virtualTextures);
            !appended) {
            return appended;
        }

        if (auto appended = AppendHandles(value.Value()->layerToonProfiles, out.toonProfiles);
            !appended) {
            return appended;
        }

        if (auto appended =
                AppendHandles(value.Value()->layerSpecularProfiles, out.specularProfiles);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> ResolveMaterialSubsurfaceProfileOverride(ObjectRegistry& registry,
                                                              const ObjectAccessContext& access,
                                                              ObjectHandle material) noexcept {
    return ResolveProfileOverride(registry, access, material, &ReadSubsurfaceProfileOverride);
}

Result<ObjectHandle> ResolveMaterialToonProfileOverride(ObjectRegistry& registry,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle material) noexcept {
    return ResolveProfileOverride(registry, access, material, &ReadToonProfileOverride);
}

Result<ObjectHandle> ResolveMaterialSpecularProfileOverride(ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle material) noexcept {
    return ResolveProfileOverride(registry, access, material, &ReadSpecularProfileOverride);
}

} // namespace rocks
