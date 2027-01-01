#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabVanished.h>

// 해석된 프리팹 원형 캐시다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5절 PF2d).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabArchetypeCache{"Prefab"};

} // namespace

PrefabArchetypeCache::PrefabArchetypeCache(Allocator& allocator) noexcept
    : entries_(allocator), memos_(allocator), loggedFailures_(allocator) {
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

    // 층 원형은 기준 (asset, 키)를 지니지만 층 노드가 더 있다 — 넣으면 같은 키의 평범한 기준
    // 원형을 가린다(Docs/Design/Prefab 15.29.16절 R2, 계약 위반).
    if (!archetype->LayeredNested().IsEmpty()) {
        Log::Error(LogPrefabArchetypeCache,
                   "Prefab {Prefab} layered archetype cannot enter the archetype cache",
                   archetype->Asset().value);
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

    if (error == ErrorCode::OutOfMemory || error == ErrorCode::WrongContext ||
        error == ErrorCode::Busy) {
        return Result<void>::Success();
    }

    Entry entry;
    entry.revision = revision;
    entry.error = error;
    entry.code = code;
    return Put(asset, Move(entry));
}

const PrefabKeyMemo*
PrefabArchetypeCache::FindKeyMemo(AssetId asset,
                                  ClassDefaultsConfiguration configuration) const noexcept {
    const PrefabKeyMemo* memo = memos_.Find(asset.value);
    return memo != nullptr && memo->configuration == configuration ? memo : nullptr;
}

Result<void> PrefabArchetypeCache::RememberKeyMemo(AssetId asset, PrefabKeyMemo&& memo) noexcept {
    bool self = false;
    for (const PrefabKeyMemoDependency& dependency : memo.dependencies) {
        self = self || dependency.asset == asset;
    }

    if (!self) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stored = memos_.InsertOrAssign(asset.value, Move(memo));
    if (!stored) {
        return Result<void>::Failure(stored.Error());
    }

    return Result<void>::Success();
}

bool PrefabArchetypeCache::NoteFirstFailure(AssetId asset, AssetDiagnosticCode code,
                                            AssetId related) noexcept {
    for (const LoggedFailure& logged : loggedFailures_) {
        if (logged.asset == asset && logged.code == code && logged.related == related) {
            return false;
        }
    }

    (void)loggedFailures_.TryPushBack(LoggedFailure{asset, code, related});
    return true;
}

void PrefabArchetypeCache::ForgetFailureLog(AssetId asset) noexcept {
    for (usize index = loggedFailures_.Size(); index > 0; --index) {
        if (loggedFailures_[index - 1].asset == asset) {
            (void)loggedFailures_.TryRemoveAt(index - 1);
        }
    }
}

void PrefabArchetypeCache::Forget(AssetId asset) noexcept {
    (void)entries_.Erase(asset.value);
    // 메모 지우기는 순회 중이 아니므로 Busy가 나지 않는다.
    (void)memos_.EraseIf([&](const Guid& owner, const PrefabKeyMemo& memo) noexcept {
        if (owner == asset.value) {
            return true;
        }

        for (const PrefabKeyMemoDependency& dependency : memo.dependencies) {
            if (dependency.asset == asset) {
                return true;
            }
        }

        return false;
    });
    for (usize index = loggedFailures_.Size(); index > 0; --index) {
        if (loggedFailures_[index - 1].asset == asset ||
            loggedFailures_[index - 1].related == asset) {
            (void)loggedFailures_.TryRemoveAt(index - 1);
        }
    }
}

void PrefabArchetypeCache::Clear() noexcept {
    entries_.Clear();
    memos_.Clear();
    loggedFailures_.Clear();
}

PrefabArchetypeCache::~PrefabArchetypeCache() {
    DetachDiscardObserver();
}

void PrefabArchetypeCache::OnDiscard(Span<const AssetId> assets, void* user) noexcept {
    auto* self = static_cast<PrefabArchetypeCache*>(user);
    for (const AssetId asset : assets) {
        self->Forget(asset);
    }
}

Result<void> PrefabArchetypeCache::AttachDiscardObserver(AssetManager& manager) noexcept {
    if (manager_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto added = manager.AddDiscardObserver(&PrefabArchetypeCache::OnDiscard, this);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    manager_ = &manager;
    observer_ = added.Value();
    return Result<void>::Success();
}

void PrefabArchetypeCache::DetachDiscardObserver() noexcept {
    if (manager_ == nullptr) {
        return;
    }

    // 해제하지 못하면 관찰자가 사라진 캐시를 가리킨다 — 조용히 넘기지 않는다.
    if (auto removed = manager_->RemoveDiscardObserver(observer_); !removed) {
        Log::Error(LogPrefabArchetypeCache,
                   "Prefab archetype cache could not detach its discard observer: {Error}",
                   ErrorCodeName(removed.Error()));
        platform::Fatal("PrefabArchetypeCache could not detach its discard observer");
    }

    manager_ = nullptr;
    observer_ = AssetDiscardObserverId{};
}

Result<SharedPtr<const PrefabArchetype>>
GetPrefabArchetype(PrefabArchetypeCache& cache, Allocator& allocator, TypeRegistry& types,
                   ClassDefaultsConfiguration configuration, const Package& package,
                   const PrefabAsset& asset, AssetId id, AssetDiagnostic* failure,
                   NamePool* names) noexcept {
    using Out = SharedPtr<const PrefabArchetype>;
    // 진단은 언제나 지역으로 받는다 — 기억하는 진단 코드가 호출자가 진단을 넘겼는지에 따라
    // 달라지지 않는다.
    AssetDiagnostic local;
    auto finish = [&](Result<Out> result) noexcept {
        if (!result) {
            if (local.error == ErrorCode::None) {
                local.error = result.Error();
            }

            if (local.asset.IsNull()) {
                local.asset = id;
            }
        }

        if (failure != nullptr) {
            *failure = result ? AssetDiagnostic{} : local;
        }

        return result;
    };

    // 기준·중첩 있는 prefab은 걷기·펼치기(GetPrefabArchetypeById)가 맡는다 — 구성 칸을 버리고
    // 본문만 해석하지 않는다(계약 위반, 15.26절).
    if (HasPrefabComposition(asset)) {
        Log::Error(LogPrefabArchetypeCache,
                   "Prefab {Prefab} is a variant or holds nested prefabs; look it up with "
                   "GetPrefabArchetypeById",
                   id.value);
        return finish(Result<Out>::Failure(ErrorCode::InvalidArgument));
    }

    // 쿠킹 원형의 키는 쿠커가 센 값이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C3 — 다시
    // 세지 않는다: 쿠커와 게임의 세기가 갈라지지 않는다).
    auto key = !(asset.cookedRevision == ContentHash{})
                   ? Result<ContentHash>::Success(asset.cookedRevision)
                   : ComputePrefabResolvedRevision(allocator, types, configuration,
                                                   MakePrefabResolveKeyInput(asset));
    if (!key) {
        return finish(Result<Out>::Failure(key.Error()));
    }

    if (Out found = cache.Find(id, key.Value())) {
        return finish(Result<Out>::Success(Move(found)));
    }

    AssetDiagnosticCode remembered = AssetDiagnosticCode::None;
    if (const ErrorCode error = cache.FindFailure(id, key.Value(), &remembered);
        error != ErrorCode::None) {
        local.code = remembered;
        return finish(Result<Out>::Failure(error));
    }

    PrefabArchetypeInput input(allocator);
    if (auto copied = CopyPrefabArchetypeInput(package, asset, id, key.Value(), input, &local);
        !copied) {
        return finish(Result<Out>::Failure(copied.Error()));
    }

    // 정리 실패도 해석 실패와 같게 기억한다.
    auto refreshed =
        RefreshVanishedPrefabInput(allocator, types, configuration, names, input, &local);
    auto resolved =
        refreshed ? ResolvePrefabArchetype(allocator, types, configuration, Move(input), &local)
                  : Result<Out>::Failure(refreshed.Error());
    if (!resolved) {
        if (auto kept = cache.RememberFailure(id, key.Value(), resolved.Error(), local.code);
            !kept) {
            Log::Warning(LogPrefabArchetypeCache,
                         "Prefab {Prefab} resolve failure was not remembered ({Error}); the next "
                         "lookup resolves it again",
                         id.value, ErrorCodeName(kept.Error()));
        }

        return finish(Result<Out>::Failure(resolved.Error()));
    }

    if (auto inserted = cache.Insert(resolved.Value()); !inserted) {
        local = AssetDiagnostic{};
        return finish(Result<Out>::Failure(inserted.Error()));
    }

    return finish(Move(resolved));
}

} // namespace rocks
