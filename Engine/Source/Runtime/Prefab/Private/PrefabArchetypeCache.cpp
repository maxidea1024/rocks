#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabRevision.h>

// 해석된 프리팹 원형 캐시다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5절 PF2d).
namespace rocks {

PrefabArchetypeCache::PrefabArchetypeCache(Allocator& allocator) noexcept : entries_(allocator) {
}

SharedPtr<const PrefabArchetype>
PrefabArchetypeCache::Find(AssetId asset, const ContentHash& revision) const noexcept {
    const Entry* entry = entries_.Find(asset.value);
    if (entry == nullptr || !(entry->revision == revision) || entry->error != ErrorCode::None) {
        return SharedPtr<const PrefabArchetype>();
    }

    return entry->archetype;
}

ErrorCode PrefabArchetypeCache::FindFailure(AssetId asset, const ContentHash& revision,
                                            AssetDiagnosticCode* code) const noexcept {
    const Entry* entry = entries_.Find(asset.value);
    if (entry == nullptr || !(entry->revision == revision)) {
        return ErrorCode::None;
    }

    if (code != nullptr) {
        *code = entry->code;
    }

    return entry->error;
}

Result<void> PrefabArchetypeCache::Put(AssetId asset, Entry&& entry) noexcept {
    if (Entry* existing = entries_.Find(asset.value)) {
        *existing = Move(entry);
        return Result<void>::Success();
    }

    auto inserted = entries_.Insert(asset.value, Move(entry));
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    return Result<void>::Success();
}

Result<void> PrefabArchetypeCache::Insert(SharedPtr<const PrefabArchetype> archetype) noexcept {
    if (!archetype) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetId asset = archetype->Asset();
    Entry entry;
    entry.revision = archetype->ResolvedRevision();
    entry.archetype = Move(archetype);
    return Put(asset, Move(entry));
}

Result<void> PrefabArchetypeCache::RememberFailure(AssetId asset, const ContentHash& revision,
                                                   ErrorCode error,
                                                   AssetDiagnosticCode code) noexcept {
    if (error == ErrorCode::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Success();
    }

    Entry entry;
    entry.revision = revision;
    entry.error = error;
    entry.code = code;
    return Put(asset, Move(entry));
}

void PrefabArchetypeCache::Forget(AssetId asset) noexcept {
    (void)entries_.Erase(asset.value);
}

Result<SharedPtr<const PrefabArchetype>>
GetPrefabArchetype(PrefabArchetypeCache& cache, Allocator& allocator, TypeRegistry& types,
                   ClassDefaultsConfiguration configuration, const Package& package,
                   const PrefabAsset& asset, AssetId id, AssetDiagnostic* failure) noexcept {
    using Out = SharedPtr<const PrefabArchetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    auto fail = [&](ErrorCode error, AssetDiagnosticCode code) noexcept {
        if (failure != nullptr) {
            if (failure->error == ErrorCode::None) {
                failure->error = error;
            }

            if (failure->code == AssetDiagnosticCode::None) {
                failure->code = code;
            }

            if (failure->asset.IsNull()) {
                failure->asset = id;
            }
        }

        return Result<Out>::Failure(error);
    };

    auto key = ComputePrefabResolvedRevision(allocator, types, configuration, asset.contentRevision,
                                             asset.bodyTypes.View());
    if (!key) {
        return fail(key.Error(), AssetDiagnosticCode::None);
    }

    if (Out found = cache.Find(id, key.Value())) {
        return Result<Out>::Success(Move(found));
    }

    AssetDiagnosticCode remembered = AssetDiagnosticCode::None;
    if (const ErrorCode error = cache.FindFailure(id, key.Value(), &remembered);
        error != ErrorCode::None) {
        return fail(error, remembered);
    }

    PrefabArchetypeInput input(allocator);
    if (auto copied = CopyPrefabArchetypeInput(package, asset, id, key.Value(), input, failure);
        !copied) {
        return fail(copied.Error(), AssetDiagnosticCode::None);
    }

    auto resolved = ResolvePrefabArchetype(allocator, types, configuration, Move(input), failure);
    if (!resolved) {
        const AssetDiagnosticCode code =
            failure != nullptr ? failure->code : AssetDiagnosticCode::None;
        if (auto kept = cache.RememberFailure(id, key.Value(), resolved.Error(), code); !kept) {
            return fail(kept.Error(), AssetDiagnosticCode::None);
        }

        return fail(resolved.Error(), code);
    }

    if (auto inserted = cache.Insert(resolved.Value()); !inserted) {
        return fail(inserted.Error(), AssetDiagnosticCode::None);
    }

    return resolved;
}

} // namespace rocks
