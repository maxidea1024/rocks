#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabInstance.h>
#include <PrefabEditor/PrefabRebase.h>
#include <World/World.h>
#include "PrefabInstanceRespawn.h"

// 원형 저장 뒤 전파다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.7·16.18절 PF7a2).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabRebase{"Prefab"};

// id가 sessions 가운데 하나의 Variant()·Nested() 원소인지다.
bool IsSessionInstance(Span<PrefabEditSession* const> sessions, PrefabInstanceId id) noexcept {
    for (const PrefabEditSession* session : sessions) {
        if (session == nullptr) {
            continue;
        }

        if (session->Variant() == id) {
            return true;
        }

        for (const PrefabInstanceId nested : session->Nested()) {
            if (nested == id) {
                return true;
            }
        }
    }

    return false;
}

// asset 원형의 지금 해석 키다(공급 resolve — 키 메모가 바뀐 기준·중첩을 알아챈다, 15.13절).
Result<ContentHash> CurrentKey(PrefabLevelPlacements& placements, AssetId asset,
                               AssetDiagnostic* failure) noexcept {
    const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
    auto source = archetypes.resolve(asset, failure, archetypes.user);
    if (!source) {
        return Result<ContentHash>::Failure(source.Error());
    }

    const PrefabArchetype* archetype = source.Value().archetype.Get();
    if (archetype == nullptr || archetype->Asset() != asset) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} was supplied no archetype or another asset's archetype while "
                   "comparing revisions",
                   asset.value);
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<ContentHash>::Success(archetype->ResolvedRevision());
}

// 해석 키가 바뀌었는지다(P7-D1): 기준 키와 추적 항목 resolvedRevision, 지금 원형 층마다 그 prefab
// 키와 층 재료 키. 층 원형은 만들지 않는다(펼치기라 비싸다 — 16.18절).
Result<bool> KeysChanged(PrefabLevelPlacements& placements, const PrefabInstanceRecord& record,
                         AssetDiagnostic* failure) noexcept {
    auto base = CurrentKey(placements, record.asset, failure);
    if (!base) {
        return Result<bool>::Failure(base.Error());
    }

    if (base.Value() != record.resolvedRevision) {
        return Result<bool>::Success(true);
    }

    for (const PrefabLayeredNested& layer : record.archetype->LayeredNested()) {
        auto key = CurrentKey(placements, layer.prefab, failure);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (layer.archetype.Get() == nullptr ||
            key.Value() != layer.archetype->ResolvedRevision()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace

Result<void> RebasePrefabInstance(PrefabPlacementSync& sync,
                                  Span<PrefabEditSession* const> sessions,
                                  PrefabInstanceId instance, const PrefabRebaseOptions& options,
                                  PrefabRebaseResult& out, AssetDiagnostic* failure) noexcept {
    out.old = instance;
    out.current = instance;
    out.rebased = false;
    out.error = ErrorCode::None;
    out.before.archetype = SharedPtr<const PrefabArchetype>{};
    out.issues.Clear();
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    AssetId asset{};
    auto fail = [&](ErrorCode error) noexcept {
        out.error = error;
        (void)PrefabEditFail(failure, error, asset);
        return Result<void>::Failure(error);
    };

    PrefabLevelPlacements& placements = sync.Placements();
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    if (world.Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabRebase,
                   "Prefab instance rebase runs only in an editor world with the editor "
                   "configuration");
        return fail(ErrorCode::Unsupported);
    }

    if (auto settled = world.Settle(); !settled) {
        return fail(settled.Error());
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        return fail(ErrorCode::StaleHandle);
    }

    asset = record->asset;
    if (IsSessionInstance(sessions, instance)) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} belongs to an editing session; rebase it "
                   "through its session",
                   asset.value, record->instanceGuid);
        return fail(ErrorCode::InvalidArgument);
    }

    // 키 먼저(싸다): 같으면 아무것도 하지 않는다. 해석 실패는 인스턴스를 그대로 둔다.
    const Guid instanceGuid = record->instanceGuid;
    auto changed = KeysChanged(placements, *record, failure);
    if (!changed) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: {Error}", asset.value,
                   instanceGuid, ErrorCodeName(changed.Error()));
        return fail(changed.Error());
    }

    if (!changed.Value()) {
        return Result<void>::Success();
    }

    // 지금 기록 S(저장 길과 같은 fill — 세션이 더한 Actor·명시 override·guids).
    PrefabPlacementCaptureInput capture;
    if (auto filled = sync.FillCaptureInput(instance, *record, capture); !filled) {
        return fail(filled.Error());
    }

    Allocator& allocator = prefabs.GetAllocator();
    PrefabRespawnPrepared prepared(allocator);
    if (auto made =
            PreparePrefabRespawn(placements, instance, capture, false, asset, prepared, failure);
        !made) {
        return fail(made.Error());
    }

    // 다음 기록 = S(baseRevision만 새 키), 다음 원형 = S로 다시 해석(층 재료 전부 — 갈아타는 것이
    // 전파다).
    PrefabPlacement next(allocator);
    if (auto copied = CopyPrefabEditPlacement(prepared.current.placement, next); !copied) {
        return fail(copied.Error());
    }

    auto resolved = ResolvePrefabPlacement(placements, next, failure);
    if (!resolved) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: {Error}", asset.value,
                   instanceGuid, ErrorCodeName(resolved.Error()));
        return fail(resolved.Error());
    }

    // 게임 형태 공급(상주 lease)은 편집 World 전파가 쓸 수 없다(lease 수명을 추적 항목이 따르지
    // 않는다 — 편집기 공급은 lease를 주지 않는다).
    if (resolved.Value().source.lease.IsValid()) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: the archetype supply "
                   "is resident (leased)",
                   asset.value, instanceGuid);
        return fail(ErrorCode::Unsupported);
    }

    next.baseRevision = resolved.Value().source.archetype->ResolvedRevision();

    PrefabRespawnRows rows(allocator);
    PrefabRespawnPrepared* const instances[] = {&prepared};
    if (auto walked = WalkPrefabRespawnRows(world, prefabs, prepared.record->level, instances,
                                            capture.addedRoots, asset, rows, failure);
        !walked) {
        return fail(walked.Error());
    }

    PrefabRespawnInput input;
    input.asset = asset;
    input.addedRoots = capture.addedRoots;
    input.guids = capture.guids;
    input.issues = options.issues ? &out.issues : nullptr;
    input.before = options.before ? &out.before : nullptr;
    input.current = &out.current;
    // 다음 상태는 S 그대로라 S Capture 진단이 그 진단이다.
    auto respawned = RespawnPrefabInstance(prepared, rows, 0, input, resolved.Value().Spawned(),
                                           next, prepared.captureIssues.View(), failure);
    if (!respawned) {
        out.error = respawned.Error();
        return Result<void>::Failure(respawned.Error());
    }

    out.rebased = true;
    return Result<void>::Success();
}

} // namespace rocks
