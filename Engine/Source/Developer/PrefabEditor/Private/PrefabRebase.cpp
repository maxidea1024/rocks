#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabRebase.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include "PrefabInstanceRespawn.h"

// 원형 저장 뒤 전파다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.7·16.18·16.20절 PF7a2):
// 대상마다 키 비교 → 준비(fill·Capture)·다음 원형 해석 → Level마다 본문 한 번 훑기 → 하나씩 다시
// spawn.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabRebase{"Prefab"};

// id가 sessions 가운데 하나의 Variant()·Nested() 원소인지다.
bool IsSessionInstance(Span<PrefabEditSession* const> sessions, PrefabInstanceId id) noexcept {
    for (const PrefabEditSession* session : sessions) {
        bool variant = false;
        if (session != nullptr && PrefabSessionContains(*session, id, variant)) {
            return true;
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

// 대상 하나의 키 비교다(같으면 거짓 — 해석 실패는 Error 로그와 그 오류).
Result<bool> Changed(PrefabLevelPlacements& placements, const PrefabInstanceRecord& record,
                     AssetDiagnostic* failure) noexcept {
    auto changed = KeysChanged(placements, record, failure);
    if (!changed) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: {Error}",
                   record.asset.value, record.instanceGuid, ErrorCodeName(changed.Error()));
    }

    return changed;
}

void ResetResult(PrefabRebaseResult& out, PrefabInstanceId instance) noexcept {
    out.old = instance;
    out.current = instance;
    out.rebased = false;
    out.error = ErrorCode::None;
    out.before.archetype = SharedPtr<const PrefabArchetype>{};
    out.before.placement = PrefabPlacement(out.issues.GetAllocator());
    out.issues.Clear();
}

// 결과 원소 오류를 적고 첫 실패의 진단을 호출자 칸에 둔다(failure는 만들 때 비운다).
class RebaseFailures {
public:
    RebaseFailures(AssetDiagnostic* failure, PrefabRebaseStats* stats) noexcept
        : failure_(failure), stats_(stats) {
        if (failure_ != nullptr) {
            *failure_ = AssetDiagnostic{};
        }
    }

    void Note(PrefabRebaseResult& result, ErrorCode error, const AssetDiagnostic& diagnostic,
              AssetId asset) noexcept {
        result.error = error;
        if (stats_ != nullptr) {
            ++stats_->failed;
        }

        if (first_ != ErrorCode::None) {
            return;
        }

        first_ = error;
        if (failure_ != nullptr) {
            *failure_ = diagnostic;
            (void)PrefabEditFail(failure_, error, asset);
        }
    }

    Result<void> Outcome() const noexcept {
        return first_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(first_);
    }

private:
    AssetDiagnostic* failure_ = nullptr;
    PrefabRebaseStats* stats_ = nullptr;
    ErrorCode first_ = ErrorCode::None;
};

// 대상 하나의 다시 spawn 재료다.
struct RebaseStaged {
    explicit RebaseStaged(Allocator& allocator) noexcept : prepared(allocator), next(allocator) {
    }

    PrefabRebaseResult* result = nullptr;
    // 세션 인스턴스면 그 세션이다(레벨 인스턴스는 null).
    PrefabEditSession* session = nullptr;
    bool variant = false;
    AssetId asset{};
    // 준비 때의 Level이다(추적 항목은 앞 인스턴스의 다시 spawn 뒤 다시 찾는다).
    ObjectHandle level;
    PrefabPlacementCaptureInput capture;
    PrefabRespawnPrepared prepared;
    // 다음 기록과 다음 원형이다.
    PrefabPlacement next;
    SharedPtr<const PrefabArchetype> archetype;
};

// 편집 World·Editor 구성 검사와 Settle이다.
Result<void> CheckRebaseWorld(PrefabLevelPlacements& placements) noexcept {
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    if (world.Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabRebase,
                   "Prefab instance rebase runs only in an editor world with the editor "
                   "configuration");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return world.Settle();
}

// staged.capture로 S를 Capture해 준비한 뒤 S로 다음 원형을 해석한다(baseRevision만 새 키).
Result<void> StageRebase(PrefabLevelPlacements& placements, PrefabInstanceId instance,
                         RebaseStaged& staged, AssetDiagnostic* failure) noexcept {
    if (auto made = PreparePrefabRespawn(placements, instance, staged.capture, staged.variant,
                                         staged.asset, staged.prepared, failure);
        !made) {
        return made;
    }

    staged.level = staged.prepared.record->level;
    if (auto copied = CopyPrefabEditPlacement(staged.prepared.current.placement, staged.next);
        !copied) {
        return copied;
    }

    const Guid instanceGuid = staged.prepared.current.placement.instanceGuid;
    auto resolved = ResolvePrefabPlacement(placements, staged.next, failure);
    if (!resolved) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: {Error}",
                   staged.asset.value, instanceGuid, ErrorCodeName(resolved.Error()));
        return Result<void>::Failure(resolved.Error());
    }

    // 게임 형태 공급(상주 lease)은 편집 World 전파가 쓸 수 없다(lease 수명을 추적 항목이 따르지
    // 않는다 — 편집기 공급은 lease를 주지 않는다).
    if (resolved.Value().source.lease.IsValid()) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: the archetype supply "
                   "is resident (leased)",
                   staged.asset.value, instanceGuid);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    staged.next.baseRevision = resolved.Value().source.archetype->ResolvedRevision();
    staged.archetype = resolved.Value().Spawned();
    return Result<void>::Success();
}

// 같은 Level의 준비된 대상들의 행을 본문 한 번 훑기로 모은 뒤 하나씩 다시 spawn한다. 추적 항목은
// 훑기 전에 다시 찾는다(앞 Level 대상의 다시 spawn이 장부를 옮길 수 있다).
void RespawnRebaseGroup(PrefabLevelPlacements& placements, ObjectHandle level,
                        Span<RebaseStaged* const> group, const PrefabRebaseOptions& options,
                        RebaseFailures& failures) noexcept {
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    Allocator& allocator = prefabs.GetAllocator();
    Array<RebaseStaged*> live(allocator);
    Array<PrefabRespawnPrepared*> instances(allocator);
    Array<ObjectHandle> excluded(allocator);
    AssetDiagnostic diagnostic;
    for (RebaseStaged* staged : group) {
        staged->prepared.record = prefabs.FindInstance(staged->prepared.id);
        if (staged->prepared.record == nullptr) {
            failures.Note(*staged->result, ErrorCode::StaleHandle, diagnostic, staged->asset);
            continue;
        }

        if (!live.TryPushBack(staged) || !instances.TryPushBack(&staged->prepared) ||
            !excluded.TryAppend(staged->capture.addedRoots)) {
            failures.Note(*staged->result, ErrorCode::OutOfMemory, diagnostic, staged->asset);
            return;
        }
    }

    if (live.IsEmpty()) {
        return;
    }

    if (options.stats != nullptr) {
        ++options.stats->bodyWalks;
    }

    PrefabRespawnRows rows(allocator);
    if (auto walked = WalkPrefabRespawnRows(world, prefabs, level, instances.View(),
                                            excluded.View(), live[0]->asset, rows, &diagnostic);
        !walked) {
        for (RebaseStaged* staged : live) {
            failures.Note(*staged->result, walked.Error(), diagnostic, staged->asset);
        }

        return;
    }

    for (usize slot = 0; slot < live.Size(); ++slot) {
        RebaseStaged& staged = *live[slot];
        PrefabRebaseResult& result = *staged.result;
        PrefabRespawnInput input;
        input.asset = staged.asset;
        input.addedRoots = staged.capture.addedRoots;
        input.guids = staged.capture.guids;
        input.issues = options.issues ? &result.issues : nullptr;
        input.before = options.before ? &result.before : nullptr;
        input.current = &result.current;
        if (staged.session != nullptr) {
            PrefabSessionRespawnHooks(*staged.session, input);
        }

        // 다음 상태는 S 그대로라 S Capture 진단이 그 진단이다.
        diagnostic = AssetDiagnostic{};
        auto respawned = RespawnPrefabInstance(staged.prepared, rows, static_cast<uint32>(slot),
                                               input, staged.archetype, staged.next,
                                               staged.prepared.captureIssues.View(), &diagnostic);
        if (!respawned) {
            failures.Note(result, respawned.Error(), diagnostic, staged.asset);
            continue;
        }

        result.rebased = true;
        if (options.stats != nullptr) {
            ++options.stats->rebased;
        }
    }
}

// 준비된 대상 하나를 다시 spawn한다(단일 대상 함수들).
Result<void> RespawnRebaseOne(PrefabLevelPlacements& placements, RebaseStaged& staged,
                              const PrefabRebaseOptions& options,
                              RebaseFailures& failures) noexcept {
    RebaseStaged* const group[] = {&staged};
    RespawnRebaseGroup(placements, staged.level, group, options, failures);
    return failures.Outcome();
}

// Level 순서 열쇠다(16.20절 — handle 순은 실행마다 다를 수 있다).
struct LevelOrderKey {
    explicit LevelOrderKey(Allocator& allocator) noexcept : name(allocator) {
    }

    ObjectHandle level;
    AssetId asset{};
    Guid instance{};
    String name;
};

bool LevelOrderBefore(const LevelOrderKey& left, const LevelOrderKey& right) noexcept {
    if (left.asset.value != right.asset.value) {
        return GuidLess(left.asset.value, right.asset.value);
    }

    if (left.instance != right.instance) {
        return GuidLess(left.instance, right.instance);
    }

    return StringView::CompareBytes(left.name.View(), right.name.View()) < 0;
}

// World의 Level을 순서 열쇠 순으로 out에 둔다.
Result<void> OrderRebaseLevels(World& world, Allocator& allocator,
                               Array<ObjectHandle>& out) noexcept {
    Array<LevelOrderKey> keys(allocator);
    ErrorCode listed = ErrorCode::None;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        auto asset = world.GetLevelAsset(level);
        auto instance = world.GetLevelInstanceGuid(level);
        if (listed != ErrorCode::None || !asset || !instance) {
            return;
        }

        LevelOrderKey key(allocator);
        key.level = level;
        key.asset = asset.Value();
        key.instance = instance.Value();
        auto named = world.With<Level>(
            level, [&](Level& value) noexcept { return key.name.TryAssign(value.Name()); });
        if (!named) {
            listed = named.Error();
            return;
        }

        if (auto pushed = keys.TryPushBack(Move(key)); !pushed) {
            listed = pushed.Error();
        }
    });
    if (listed != ErrorCode::None) {
        return Result<void>::Failure(listed);
    }

    Array<uint32> order(allocator);
    if (auto reserved = order.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        (void)order.TryPushBack(static_cast<uint32>(index));
    }

    order.Sort([&](uint32 left, uint32 right) noexcept {
        // 열쇠가 같으면(계약 밖) ForEachLevel 순이다.
        if (LevelOrderBefore(keys[left], keys[right])) {
            return true;
        }

        return !LevelOrderBefore(keys[right], keys[left]) && left < right;
    });
    for (const uint32 index : order) {
        if (auto pushed = out.TryPushBack(keys[index].level); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// state가 record의 다시 spawn 입력인지다(RespawnPrefabEditInstance와 같은 검사 — 15.29.22절).
bool RespawnStateMatches(const PrefabInstanceRecord& record,
                         const PrefabInstanceEditState& state) noexcept {
    StringView reason;
    const bool owned = state.archetype.Get() != nullptr &&
                       state.archetype->Asset() == record.asset &&
                       state.placement.prefab.asset == record.asset &&
                       state.placement.instanceGuid == record.instanceGuid;
    const bool shaped = owned &&
                        state.archetype->Configuration() == ClassDefaultsConfiguration::Editor &&
                        MatchPrefabLayeredNested(state.archetype->LayeredNested(),
                                                 state.placement.overrides, &reason);
    if (!shaped) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} respawn state does not belong to instance {Instance}: {Reason}",
                   record.asset.value, record.instanceGuid,
                   reason.IsEmpty() ? StringView("another instance or configuration") : reason);
    }

    return shaped;
}

// 레벨 인스턴스 대상의 공통 앞부분이다: 검사·Settle → 추적 항목 → 세션 원소 아님.
const PrefabInstanceRecord* FindLevelTarget(PrefabPlacementSync& sync,
                                            Span<PrefabEditSession* const> sessions,
                                            PrefabInstanceId instance, PrefabRebaseResult& out,
                                            RebaseFailures& failures) noexcept {
    PrefabLevelPlacements& placements = sync.Placements();
    AssetDiagnostic diagnostic;
    if (auto checked = CheckRebaseWorld(placements); !checked) {
        failures.Note(out, checked.Error(), diagnostic, AssetId{});
        return nullptr;
    }

    const PrefabInstanceRecord* record = placements.Prefabs().FindInstance(instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        failures.Note(out, ErrorCode::StaleHandle, diagnostic, AssetId{});
        return nullptr;
    }

    if (IsSessionInstance(sessions, instance)) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} belongs to an editing session; rebase it "
                   "through its session",
                   record->asset.value, record->instanceGuid);
        failures.Note(out, ErrorCode::InvalidArgument, diagnostic, record->asset);
        return nullptr;
    }

    return record;
}

} // namespace

Result<void> RebasePrefabInstance(PrefabPlacementSync& sync,
                                  Span<PrefabEditSession* const> sessions,
                                  PrefabInstanceId instance, const PrefabRebaseOptions& options,
                                  PrefabRebaseResult& out, AssetDiagnostic* failure) noexcept {
    ResetResult(out, instance);
    RebaseFailures failures(failure, options.stats);
    const PrefabInstanceRecord* record = FindLevelTarget(sync, sessions, instance, out, failures);
    if (record == nullptr) {
        return failures.Outcome();
    }

    // 키 먼저(싸다): 같으면 아무것도 하지 않는다. 해석 실패는 인스턴스를 그대로 둔다.
    PrefabLevelPlacements& placements = sync.Placements();
    AssetDiagnostic diagnostic;
    auto changed = Changed(placements, *record, &diagnostic);
    if (!changed) {
        failures.Note(out, changed.Error(), diagnostic, record->asset);
        return failures.Outcome();
    }

    if (!changed.Value()) {
        return failures.Outcome();
    }

    RebaseStaged staged(placements.Prefabs().GetAllocator());
    staged.result = &out;
    staged.asset = record->asset;
    // 지금 기록 S(저장 길과 같은 fill — 세션이 더한 Actor·명시 override·guids).
    Result<void> made = sync.FillCaptureInput(instance, *record, staged.capture);
    if (made) {
        made = StageRebase(placements, instance, staged, &diagnostic);
    }

    if (!made) {
        failures.Note(out, made.Error(), diagnostic, staged.asset);
        return failures.Outcome();
    }

    return RespawnRebaseOne(placements, staged, options, failures);
}

Result<void> RebasePrefabEditInstance(PrefabEditSession& session, PrefabLevelPlacements& placements,
                                      PrefabInstanceId instance,
                                      const PrefabPlacementCaptureInput& capture,
                                      const PrefabRebaseOptions& options, PrefabRebaseResult& out,
                                      AssetDiagnostic* failure) noexcept {
    ResetResult(out, instance);
    RebaseFailures failures(failure, options.stats);
    AssetDiagnostic diagnostic;
    bool variant = false;
    if (!PrefabSessionContains(session, instance, variant) || capture.guids.nodeGuid == nullptr) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} session rebase needs an instance of the session and the "
                   "session node guids",
                   session.Asset().value);
        failures.Note(out, ErrorCode::InvalidArgument, diagnostic, session.Asset());
        return failures.Outcome();
    }

    if (auto checked = CheckRebaseWorld(placements); !checked) {
        failures.Note(out, checked.Error(), diagnostic, session.Asset());
        return failures.Outcome();
    }

    const PrefabInstanceRecord* record = placements.Prefabs().FindInstance(instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        failures.Note(out, ErrorCode::StaleHandle, diagnostic, session.Asset());
        return failures.Outcome();
    }

    auto changed = Changed(placements, *record, &diagnostic);
    if (!changed) {
        failures.Note(out, changed.Error(), diagnostic, record->asset);
        return failures.Outcome();
    }

    if (!changed.Value()) {
        return failures.Outcome();
    }

    RebaseStaged staged(placements.Prefabs().GetAllocator());
    staged.result = &out;
    staged.session = &session;
    staged.variant = variant;
    staged.asset = record->asset;
    staged.capture = capture;
    if (auto made = StageRebase(placements, instance, staged, &diagnostic); !made) {
        failures.Note(out, made.Error(), diagnostic, staged.asset);
        return failures.Outcome();
    }

    return RespawnRebaseOne(placements, staged, options, failures);
}

Result<void> RebasePrefabWorldInstances(PrefabLevelPlacements& placements,
                                        PrefabPlacementSync* sync,
                                        Span<PrefabEditSession* const> sessions,
                                        const PrefabSessionInputs& sessionInputs,
                                        const PrefabRebaseOptions& options,
                                        Array<PrefabRebaseResult>& out,
                                        AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    auto refuse = [&](ErrorCode error) noexcept {
        (void)PrefabEditFail(failure, error, AssetId{});
        return Result<void>::Failure(error);
    };

    if (sync != nullptr && &sync->Placements() != &placements) {
        Log::Error(LogPrefabRebase,
                   "Prefab world rebase got a placement sync of another placement service");
        return refuse(ErrorCode::InvalidArgument);
    }

    for (const PrefabEditSession* session : sessions) {
        if (session == nullptr) {
            Log::Error(LogPrefabRebase, "Prefab world rebase got a null editing session");
            return refuse(ErrorCode::InvalidArgument);
        }
    }

    if (auto checked = CheckRebaseWorld(placements); !checked) {
        return refuse(checked.Error());
    }

    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    Allocator& allocator = prefabs.GetAllocator();
    Array<ObjectHandle> levels(allocator);
    if (auto ordered = OrderRebaseLevels(world, allocator, levels); !ordered) {
        return refuse(ordered.Error());
    }

    // 대상: 레벨 인스턴스(Level 순서 열쇠 순 · 지역 instanceGuid 순 — 세션 원소 제외) → 세션
    // 인스턴스(sessions 인자 순 · Variant → Nested 순).
    struct RebaseTarget {
        PrefabInstanceId id;
        PrefabEditSession* session = nullptr;
        bool variant = false;
    };

    Array<RebaseTarget> targets(allocator);
    auto add = [&](PrefabInstanceId id, PrefabEditSession* session, bool variant) noexcept {
        for (const RebaseTarget& target : targets) {
            if (target.id == id) {
                return true;
            }
        }

        return targets.TryPushBack(RebaseTarget{id, session, variant}).IsOk();
    };

    if (sync != nullptr) {
        Array<PrefabInstanceId> ids(allocator);
        for (const ObjectHandle level : levels) {
            if (auto retried = RetryFailedPrefabPlacements(placements, level); !retried) {
                Log::Error(LogPrefabRebase,
                           "Prefab world rebase could not retry the failed placements of a level: "
                           "{Error}",
                           ErrorCodeName(retried.Error()));
            }

            if (auto listed = prefabs.CollectInstances(level, ids); !listed) {
                return refuse(listed.Error());
            }

            for (const PrefabInstanceId id : ids) {
                if (!IsSessionInstance(sessions, id) && !add(id, nullptr, false)) {
                    return refuse(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    for (PrefabEditSession* session : sessions) {
        if (session->Variant().IsValid() && !add(session->Variant(), session, true)) {
            return refuse(ErrorCode::OutOfMemory);
        }

        for (const PrefabInstanceId nested : session->Nested()) {
            if (!add(nested, session, false)) {
                return refuse(ErrorCode::OutOfMemory);
            }
        }
    }

    // 결과 원소는 대상마다 하나다(용량을 먼저 잡아 원소 주소가 움직이지 않는다).
    if (auto reserved = out.TryReserve(targets.Size()); !reserved) {
        return refuse(reserved.Error());
    }

    for (const RebaseTarget& target : targets) {
        PrefabRebaseResult result(allocator);
        ResetResult(result, target.id);
        (void)out.TryPushBack(Move(result));
    }

    // 키 비교 → 바뀐 대상 준비(실패한 대상은 결과에 오류를 적고 나머지를 계속한다).
    RebaseFailures notes(failure, options.stats);
    Array<UniquePtr<RebaseStaged>> staged(allocator);
    for (usize index = 0; index < targets.Size(); ++index) {
        const RebaseTarget& target = targets[index];
        PrefabRebaseResult& result = out[index];
        AssetDiagnostic diagnostic;
        const PrefabInstanceRecord* record = prefabs.FindInstance(target.id);
        if (record == nullptr || record->archetype.Get() == nullptr) {
            notes.Note(result, ErrorCode::StaleHandle, diagnostic, AssetId{});
            continue;
        }

        auto changed = Changed(placements, *record, &diagnostic);
        if (!changed) {
            notes.Note(result, changed.Error(), diagnostic, record->asset);
            continue;
        }

        if (!changed.Value()) {
            continue;
        }

        auto made = UniquePtr<RebaseStaged>::TryMake(allocator, allocator);
        if (!made) {
            notes.Note(result, made.Error(), diagnostic, record->asset);
            continue;
        }

        RebaseStaged& entry = *made.Value();
        entry.result = &result;
        entry.session = target.session;
        entry.variant = target.variant;
        entry.asset = record->asset;
        Result<void> filled = Result<void>::Success();
        if (target.session == nullptr) {
            filled = sync->FillCaptureInput(target.id, *record, entry.capture);
        } else {
            entry.capture.guids = target.session->Guids();
            if (sessionInputs.fill != nullptr) {
                filled = sessionInputs.fill(*target.session, target.id, entry.capture,
                                            sessionInputs.user);
            }
        }

        if (filled) {
            filled = StageRebase(placements, target.id, entry, &diagnostic);
        }

        if (!filled) {
            notes.Note(result, filled.Error(), diagnostic, entry.asset);
            continue;
        }

        if (auto kept = staged.TryPushBack(Move(made.Value())); !kept) {
            notes.Note(result, kept.Error(), diagnostic, entry.asset);
        }
    }

    // Level마다 한 번 훑고 하나씩 다시 spawn한다(Level 순서 열쇠 순 — 세션 인스턴스의 Level이
    // 목록에 없으면 나온 순으로 뒤에 붙인다).
    for (const UniquePtr<RebaseStaged>& entry : staged) {
        bool known = false;
        for (const ObjectHandle listed : levels) {
            known = known || listed == entry->level;
        }

        if (!known) {
            if (auto pushed = levels.TryPushBack(entry->level); !pushed) {
                notes.Note(*entry->result, pushed.Error(), AssetDiagnostic{}, entry->asset);
                entry->result = nullptr;
            }
        }
    }

    Array<RebaseStaged*> group(allocator);
    for (const ObjectHandle level : levels) {
        group.Clear();
        for (const UniquePtr<RebaseStaged>& entry : staged) {
            if (entry->result == nullptr || entry->level != level) {
                continue;
            }

            if (auto pushed = group.TryPushBack(entry.Get()); !pushed) {
                notes.Note(*entry->result, pushed.Error(), AssetDiagnostic{}, entry->asset);
            }
        }

        if (!group.IsEmpty()) {
            RespawnRebaseGroup(placements, level, group.View(), options, notes);
        }
    }

    return notes.Outcome();
}

Result<void>
RespawnPrefabPlacementInstance(PrefabPlacementSync& sync, Span<PrefabEditSession* const> sessions,
                               PrefabInstanceId instance, const PrefabInstanceEditState& state,
                               const PrefabRebaseOptions& options, PrefabRebaseResult& out,
                               AssetDiagnostic* failure) noexcept {
    ResetResult(out, instance);
    RebaseFailures failures(failure, options.stats);
    const PrefabInstanceRecord* record = FindLevelTarget(sync, sessions, instance, out, failures);
    if (record == nullptr) {
        return failures.Outcome();
    }

    AssetDiagnostic diagnostic;
    if (!RespawnStateMatches(*record, state)) {
        failures.Note(out, ErrorCode::InvalidArgument, diagnostic, record->asset);
        return failures.Outcome();
    }

    PrefabLevelPlacements& placements = sync.Placements();
    RebaseStaged staged(placements.Prefabs().GetAllocator());
    staged.result = &out;
    staged.asset = record->asset;
    Result<void> made = sync.FillCaptureInput(instance, *record, staged.capture);
    if (made) {
        made = PreparePrefabRespawn(placements, instance, staged.capture, false, staged.asset,
                                    staged.prepared, &diagnostic);
    }

    if (made) {
        staged.level = staged.prepared.record->level;
        made = CopyPrefabEditPlacement(state.placement, staged.next);
    }

    if (!made) {
        failures.Note(out, made.Error(), diagnostic, staged.asset);
        return failures.Outcome();
    }

    staged.archetype = state.archetype;
    return RespawnRebaseOne(placements, staged, options, failures);
}

} // namespace rocks
