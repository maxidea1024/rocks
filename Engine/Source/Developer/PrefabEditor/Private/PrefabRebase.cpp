#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabRebase.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include "PrefabApplyPlanInternal.h"
#include "PrefabInPlaceUpdate.h"
#include "PrefabInstanceRespawn.h"
#include "PrefabRebaseRetarget.h"

// 원형 저장 뒤 전파다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.7·16.18·16.20절 PF7a2,
// 16-Pf7bInPlace.ko.md 16.24절 PF7b): 대상마다 키 비교 → 준비(fill·Capture)·다음 원형 해석 → 제자리
// 갱신 판정·쓰기 → 남은 대상을 Level마다 본문 한 번 훑기 → 하나씩 다시 spawn.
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

// record가 쓰는 asset 원형의 지금 해석 키다(공급 resolve — 키 메모가 바뀐 기준·중첩을 알아챈다,
// 15.13절). 실패는 여기서 한 번 Error 로그다. 게임 형태 공급(상주 lease)은 편집 World 전파가 쓸 수
// 없어 Unsupported다(lease 수명을 추적 항목이 따르지 않는다 — 편집기 공급은 lease를 주지 않는다).
Result<ContentHash> CurrentKey(const PrefabPlacementArchetypes& archetypes,
                               const PrefabInstanceRecord& record, AssetId asset,
                               AssetDiagnostic* failure) noexcept {
    auto source = archetypes.resolve(asset, failure, archetypes.user);
    if (!source) {
        Log::Error(
            LogPrefabRebase,
            "Prefab {Prefab} instance {Instance} could not be compared with its current archetype: "
            "prefab {Source} could not be resolved: {Error}",
            record.asset.value, record.instanceGuid, asset.value, ErrorCodeName(source.Error()));
        return Result<ContentHash>::Failure(source.Error());
    }

    const PrefabArchetype* archetype = source.Value().archetype.Get();
    if (archetype == nullptr || archetype->Asset() != asset) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be compared with its current "
                   "archetype: prefab {Source} was supplied no archetype or another asset's "
                   "archetype",
                   record.asset.value, record.instanceGuid, asset.value);
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    if (source.Value().lease.IsValid()) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be compared with its current "
                   "archetype: the archetype supply of prefab {Source} is resident (leased)",
                   record.asset.value, record.instanceGuid, asset.value);
        return Result<ContentHash>::Failure(ErrorCode::Unsupported);
    }

    return Result<ContentHash>::Success(archetype->ResolvedRevision());
}

// 해석 키가 바뀌었는지다(P7-D1): 기준 키와 추적 항목 resolvedRevision, 지금 원형 층마다 그 prefab
// 키와 층 재료 키. 층 원형은 만들지 않는다(펼치기라 비싸다 — 16.18절). 해석 실패는 CurrentKey의
// Error 로그와 그 오류다.
Result<bool> Changed(PrefabLevelPlacements& placements, const PrefabInstanceRecord& record,
                     AssetDiagnostic* failure) noexcept {
    return prefab_editor_detail::PrefabInstanceArchetypeChanged(placements.Archetypes(), record,
                                                                failure);
}

// 다음 기준 원형이 흡수하는 추가 중첩 층 G를 out에 담는다(Docs/Design/Prefab/19-Pf7c2Apply.ko.md
// 추가 중첩 흡수 — Apply가 G를 새 중첩 배치로 올린 뒤, 21-Pf7dMakeVariant.ko.md 16.30.1절 D5 — Make
// variant가 G를 V로 옮긴 뒤): 지금 원형 층 표 행 (G, prefab, transform)과 경로가 [G] 하나이고 중첩
// prefab·transform 성분이 정확히 같은 행이 다음 기준 원형(next prefab — 전파는 record.asset,
// retarget은 새 prefab)에 있으면 흡수다. 층이 없으면 공급을 부르지 않는다. lease 공급은 판정하지
// 않는다(다음 원형 해석 뒤 거부한다). 오류: 공급 오류(Error 로그), 할당 실패.
Result<void> RebaseAbsorbedLayers(PrefabLevelPlacements& placements,
                                  const PrefabInstanceRecord& record, AssetId next,
                                  Array<Guid>& out, AssetDiagnostic* failure) noexcept {
    out.Clear();
    const Span<const PrefabLayeredNested> layers = record.archetype->LayeredNested();
    if (layers.IsEmpty()) {
        return Result<void>::Success();
    }

    const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
    auto source = archetypes.resolve(next, failure, archetypes.user);
    if (!source) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: prefab {Next} could "
                   "not be resolved: {Error}",
                   record.asset.value, record.instanceGuid, next.value,
                   ErrorCodeName(source.Error()));
        return Result<void>::Failure(source.Error());
    }

    const PrefabArchetype* base = source.Value().archetype.Get();
    if (base == nullptr || source.Value().lease.IsValid()) {
        return Result<void>::Success();
    }

    for (const PrefabLayeredNested& layer : layers) {
        for (const PrefabArchetypePath& row : base->Paths()) {
            if (row.path.Size() != 1 || !(row.path[0] == layer.node)) {
                continue;
            }

            // 같은 G의 다른 배치는 흡수하지 않는다 — 다음 원형 해석이 겹침으로 거부한다. 원인을
            // 여기서 알린다.
            const Transform& at = row.transforms[0];
            const bool sameTransform = at.rotation == layer.transform.rotation &&
                                       at.translation == layer.transform.translation &&
                                       at.scale == layer.transform.scale;
            if (row.prefab != layer.prefab || !sameTransform) {
                Log::Error(
                    LogPrefabRebase,
                    "Prefab {Prefab} instance {Instance} adds nested layer {Layer} (prefab "
                    "{Added}), but the prefab now holds a nested placement with that id "
                    "and {What} (prefab {Held}); remove the added nested prefab from the "
                    "instance or make the placements match",
                    record.asset.value, record.instanceGuid, layer.node, layer.prefab.value,
                    StringView(row.prefab != layer.prefab ? "another prefab" : "another transform"),
                    row.prefab.value);
                break;
            }

            if (!out.TryPushBack(layer.node)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            Log::Debug(
                LogPrefabRebase,
                "Prefab {Prefab} instance {Instance} absorbs its added nested layer {Layer}, "
                "which the prefab now holds as a nested placement",
                record.asset.value, record.instanceGuid, layer.node);
            break;
        }
    }

    return Result<void>::Success();
}

void ResetResult(PrefabRebaseResult& out, PrefabInstanceId instance) noexcept {
    out.old = instance;
    out.current = instance;
    out.rebased = false;
    out.inPlace = false;
    out.error = ErrorCode::None;
    out.before.archetype = SharedPtr<const PrefabArchetype>{};
    out.before.placement = PrefabPlacement(out.issues.GetAllocator());
    out.issues.Clear();
    out.replaced.Clear();
    out.ended.Clear();
    out.held = AssetId{};
    out.key = Guid{};
    out.level = ObjectHandle{};
}

// asset 원형을 만드는 prefab 가운데 options.isHeld가 막는 첫 prefab이다(없으면 null). 구성이 있는
// prefab은 마지막 걷기가 남긴 의존(PrefabKeyMemo)을 본다. 메모는 구성이 없는 prefab에는 없다.
AssetId HeldSource(const PrefabWorld& prefabs, AssetId asset,
                   const PrefabRebaseOptions& options) noexcept {
    if (options.isHeld(asset, options.heldUser)) {
        return asset;
    }

    const PrefabKeyMemo* memo =
        prefabs.Cache().FindKeyMemo(asset, ClassDefaultsConfiguration::Editor);
    if (memo != nullptr) {
        for (const PrefabKeyMemoDependency& dependency : memo->dependencies) {
            if (options.isHeld(dependency.asset, options.heldUser)) {
                return dependency.asset;
            }
        }
    }

    return AssetId{};
}

// 인스턴스를 새 원형으로 맞춰야 하는지다. 키가 같으면 거짓이다. 저장하지 않은 prefab이 막으면
// result.held를 적고 거짓이다. 막은 prefab이 깨져 있어 키를 구하지 못했을 때도 같다. 오류: 키
// 비교의 오류.
Result<bool> NeedsRebase(PrefabLevelPlacements& placements, const PrefabInstanceRecord& record,
                         const PrefabRebaseOptions& options, PrefabRebaseResult& result,
                         AssetDiagnostic* failure) noexcept {
    result.key = record.key;
    result.level = record.level;
    auto changed = Changed(placements, record, failure);
    if (options.isHeld == nullptr || (changed && !changed.Value())) {
        return changed;
    }

    AssetId held = HeldSource(placements.Prefabs(), record.asset, options);
    for (const PrefabLayeredNested& layer : record.archetype->LayeredNested()) {
        if (held.IsNull()) {
            held = HeldSource(placements.Prefabs(), layer.prefab, options);
        }
    }

    if (held.IsNull()) {
        return changed;
    }

    result.held = held;
    if (options.stats != nullptr) {
        ++options.stats->held;
    }

    return Result<bool>::Success(false);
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
    explicit RebaseStaged(Allocator& allocator) noexcept
        : roots(allocator), prepared(allocator), next(allocator), absorbed(allocator),
          absorbedIssues(allocator) {
    }

    // fill이 준 addedRoots를 가진 사본으로 바꾼다(일괄 전파는 다른 대상의 fill이 끝난 뒤에 쓴다 —
    // fill의 Span은 그 호출 동안만 산다고 본다). 오류: 할당 실패.
    Result<void> OwnRoots() noexcept {
        roots.Clear();
        if (auto copied = roots.TryAppend(capture.addedRoots); !copied) {
            return copied;
        }

        capture.addedRoots = roots.View();
        return Result<void>::Success();
    }

    PrefabRebaseResult* result = nullptr;
    // 세션 인스턴스면 그 세션이다(레벨 인스턴스는 null).
    PrefabEditSession* session = nullptr;
    bool variant = false;
    AssetId asset{};
    // 0이 아니면 다음 기록을 이 prefab으로 바꾼다(Make variant retarget — 16.30.1절 D5). 늘 다시
    // spawn이다.
    AssetId retarget{};
    // 준비 때의 Level이다(추적 항목은 앞 인스턴스의 다시 spawn 뒤 다시 찾는다).
    ObjectHandle level;
    PrefabPlacementCaptureInput capture;
    // capture.addedRoots가 가리키는 사본이다.
    Array<ObjectHandle> roots;
    PrefabRespawnPrepared prepared;
    // 다음 기록과 다음 원형이다.
    PrefabPlacement next;
    SharedPtr<const PrefabArchetype> archetype;
    // 다음 기준 원형이 흡수한 추가 중첩 층 G다(비지 않으면 next는 그 G 없이 다시 모은 기록이다).
    Array<Guid> absorbed;
    // 흡수가 있을 때 next Capture의 진단이다(next 번호를 가리킨다 — 다음 상태의 진단).
    Array<PrefabOverrideIssue> absorbedIssues;

    // 다음 상태 기록이다(흡수가 있으면 G 없이 다시 모은 next, retarget이면 prefab을 바꾼 next,
    // 아니면 S).
    const PrefabPlacement& NextState() const noexcept {
        return absorbed.IsEmpty() && retarget.IsNull() ? prepared.current.placement : next;
    }

    // 다음 상태 진단이다(흡수가 있으면 next Capture의 것, 아니면 S Capture의 것).
    Span<const PrefabOverrideIssue> NextIssues() const noexcept {
        return absorbed.IsEmpty() ? prepared.captureIssues.View() : absorbedIssues.View();
    }
    // 다음 기록이 S이면(전파) S Capture 진단이 다음 상태의 진단이다. 되돌리기(다음 기록 = state)는
    // 비운다.
    bool nextIsCurrent = true;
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
    const AssetId next = staged.retarget.IsNull() ? staged.asset : staged.retarget;
    if (auto found = RebaseAbsorbedLayers(placements, *staged.prepared.record, next,
                                          staged.absorbed, failure);
        !found) {
        return found;
    }

    if (staged.absorbed.IsEmpty()) {
        if (auto copied = CopyPrefabEditPlacement(staged.prepared.current.placement, staged.next);
            !copied) {
            return copied;
        }
    } else {
        // 흡수한 층의 G 항목 없이 다시 모은다(번호를 처음부터 매긴다). 바꾸기 전 상태(before·
        // 되돌림)는 옛 층 원형과 맞는 S 그대로다. 다음 상태 진단은 이 Capture의 것이다(G 뒤 추가
        // 항목 번호가 S와 다르다).
        PrefabPlacementCaptureInput again = staged.capture;
        again.numbers = nullptr;
        again.frameMismatches = nullptr;
        again.absorbedNested = staged.absorbed.View();
        staged.absorbedIssues.Clear();
        if (auto captured = CapturePrefabPlacement(placements.Prefabs(), instance, again,
                                                   staged.next, &staged.absorbedIssues, failure);
            !captured) {
            return captured;
        }
    }

    // retarget이면 다음 기록의 prefab만 바꾼다(S 그대로 — 옮긴 항목은 흡수·같은 값으로 빠진다).
    if (!staged.retarget.IsNull()) {
        if (auto assigned = staged.next.prefab.TryAssign(staged.retarget, StringView());
            !assigned) {
            return assigned;
        }
    }

    const Guid instanceGuid = staged.prepared.current.placement.instanceGuid;
    auto resolved = ResolvePrefabPlacement(placements, staged.next, failure);
    if (!resolved) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: {Error}",
                   staged.asset.value, instanceGuid, ErrorCodeName(resolved.Error()));
        return Result<void>::Failure(resolved.Error());
    }

    // 상주 lease 공급은 앞선 키 비교(CurrentKey)가 거부했지만, 그 뒤 공급이 바뀌어 lease가 오면
    // lease를 버리고 spawn하지 않는다(16.23절).
    if (resolved.Value().source.lease.IsValid()) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} could not be rebased: the archetype supply "
                   "became resident (leased) after the key check",
                   staged.asset.value, instanceGuid);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    staged.next.baseRevision = resolved.Value().source.archetype->ResolvedRevision();
    staged.archetype = resolved.Value().Spawned();
    return Result<void>::Success();
}

// 잃은 레벨 인스턴스의 지금 기록 S를 배치 보관에 넣는다(16.22절 — 다음 저장이 배치를 지우지 않고
// RetryFailedPrefabPlacements가 다시 펼친다). 추가 중첩 흡수가 있으면 G 없는 다음 기록이다(다시
// 펼치기는 지금 공급 P'로 하므로 흡수한 G를 담으면 늘 겹침이다 — 흡수하지 않은 G는 남고 저장
// sync가 그대로 쓴다, 29장 16.37.3절 B9 1).
// 세션 인스턴스는 세션을 다시 열면 되므로 넣지 않는다.
void KeepLostInstance(PrefabLevelPlacements& placements, const RebaseStaged& staged) noexcept {
    const PrefabPlacement& placement = staged.NextState();
    if (auto kept = placements.KeepPlacement(staged.level, placement); !kept) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} lost instance {Instance} could not be kept as a failed "
                   "placement ({Error}); saving the level drops it",
                   staged.asset.value, placement.instanceGuid, ErrorCodeName(kept.Error()));
        return;
    }

    Log::Warning(LogPrefabRebase,
                 "Prefab {Prefab} lost instance {Instance} is kept as a failed placement; saving "
                 "keeps its record and retrying the level's failed placements expands it again",
                 staged.asset.value, placement.instanceGuid);
}

// 준비한 대상을 제자리로 갱신해 본다(16.24.5절 — 준비 뒤, Level 묶음 전). 참이면 이 대상은
// 끝났다(제자리 성공, 또는 오류를 결과에 적음 — 인스턴스는 그대로). 거짓이면 다시 spawn 대상이다
// (강제 다시 spawn, 되돌리기 입력, 판정이 다시 spawn을 고름, 중간 쓰기 실패).
bool RebaseInPlace(RebaseStaged& staged, const PrefabRebaseOptions& options,
                   RebaseFailures& failures) noexcept {
    // 되돌리기(다음 기록 = state)는 규칙의 전제(S = 지금 Capture)가 없어 늘 다시 spawn이다. 추가
    // 중첩 흡수도 다시 spawn이다(추적 항목의 spawn 집합이 G를 담아 새 원형과 어긋난다). retarget은
    // 추적 항목의 prefab이 바뀌어 늘 다시 spawn이다(16.30.1절 D5).
    if (options.respawnOnly || !staged.nextIsCurrent || !staged.absorbed.IsEmpty() ||
        !staged.retarget.IsNull()) {
        return false;
    }

    PrefabRebaseResult& result = *staged.result;
    AssetDiagnostic diagnostic;
    // undo 입력은 쓰기 전에 만든다(실패하면 상태 불변).
    if (options.before) {
        if (auto copied =
                CopyPrefabEditPlacement(staged.prepared.current.placement, result.before.placement);
            !copied) {
            failures.Note(result, copied.Error(), diagnostic, staged.asset);
            return true;
        }

        result.before.archetype = staged.prepared.current.archetype;
    }

    auto updated = UpdatePrefabInstanceInPlace(staged.prepared, staged.archetype, staged.asset);
    if (!updated) {
        failures.Note(result, updated.Error(), diagnostic, staged.asset);
        return true;
    }

    if (updated.Value() == PrefabInPlaceOutcome::Respawn) {
        return false;
    }

    result.rebased = true;
    result.inPlace = true;
    if (options.stats != nullptr) {
        ++options.stats->rebased;
        ++options.stats->inPlace;
    }

    // 다음 상태는 S 그대로라 S Capture 진단이 그 진단이다(받을 곳이 없으면 Warning 로그).
    const Span<const PrefabOverrideIssue> issues = staged.prepared.captureIssues.View();
    if (!issues.IsEmpty() && !(options.issues && result.issues.TryAppend(issues))) {
        LogPrefabOverrideIssues(staged.asset, issues);
    }

    return true;
}

// group 가운데 주소 번호 handle을 다른 대상과 나누는 대상에 1을 둔다(같은 Actor를 두 fill이 줌 —
// 16.22절). 오류: 할당 실패.
Result<void> MarkSharedTargets(Span<RebaseStaged* const> group, Allocator& allocator,
                               Array<uint8>& shared) noexcept {
    if (auto sized = shared.TryResize(group.Size()); !sized) {
        return sized;
    }

    HashMap<ObjectHandle, uint32> owners(allocator);
    ErrorCode error = ErrorCode::None;
    for (usize index = 0; index < group.Size(); ++index) {
        shared[index] = 0;
        group[index]->prepared.numbers.ForEach(
            [&](const ObjectHandle& handle, const uint32&) noexcept {
                if (error != ErrorCode::None) {
                    return;
                }

                if (const uint32* owner = owners.Find(handle); owner != nullptr) {
                    shared[*owner] = 1;
                    shared[index] = 1;
                    return;
                }

                if (auto inserted = owners.Insert(handle, static_cast<uint32>(index)); !inserted) {
                    error = inserted.Error();
                }
            });
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

// 다른 대상과 객체를 나누는 대상을 InvalidArgument로 뺀다(Error 로그).
void RejectShared(PrefabWorld& prefabs, RebaseStaged& staged, RebaseFailures& failures) noexcept {
    const PrefabInstanceRecord* record = prefabs.FindInstance(staged.prepared.id);
    Log::Error(LogPrefabRebase,
               "Prefab {Prefab} instance {Instance} shares an object with another rebased "
               "instance; the same actor was given to two instances, so neither is rebased",
               staged.asset.value, record != nullptr ? record->instanceGuid : Guid{});
    failures.Note(*staged.result, ErrorCode::InvalidArgument, AssetDiagnostic{}, staged.asset);
}

// 같은 Level의 준비된 대상들의 행을 본문 한 번 훑기로 모은 뒤 하나씩 다시 spawn한다. 추적 항목은
// 훑기 전에 다시 찾는다(앞 Level 대상의 다시 spawn이 장부를 옮길 수 있다). 객체를 나누는 두 대상은
// 그 둘만 InvalidArgument로 빼고 나머지를 전파한다(전파는 멈추지 않는다 — 3.7절).
void RespawnRebaseGroup(PrefabLevelPlacements& placements, ObjectHandle level,
                        Span<RebaseStaged* const> group, const PrefabRebaseOptions& options,
                        RebaseFailures& failures) noexcept {
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    Allocator& allocator = prefabs.GetAllocator();
    Array<RebaseStaged*> found(allocator);
    Array<RebaseStaged*> live(allocator);
    Array<PrefabRespawnPrepared*> instances(allocator);
    Array<ObjectHandle> excluded(allocator);
    Array<uint8> shared(allocator);
    AssetDiagnostic diagnostic;
    // 묶음 조립 실패는 아직 오류가 없는 모든 대상의 오류다(조용히 남기지 않는다).
    auto failAll = [&](ErrorCode error) noexcept {
        for (RebaseStaged* staged : group) {
            if (staged->result->error == ErrorCode::None) {
                failures.Note(*staged->result, error, diagnostic, staged->asset);
            }
        }
    };

    for (RebaseStaged* staged : group) {
        staged->prepared.record = prefabs.FindInstance(staged->prepared.id);
        if (staged->prepared.record == nullptr) {
            failures.Note(*staged->result, ErrorCode::StaleHandle, diagnostic, staged->asset);
            continue;
        }

        if (auto pushed = found.TryPushBack(staged); !pushed) {
            failAll(pushed.Error());
            return;
        }
    }

    if (auto marked = MarkSharedTargets(found.View(), allocator, shared); !marked) {
        failAll(marked.Error());
        return;
    }

    for (usize index = 0; index < found.Size(); ++index) {
        RebaseStaged* staged = found[index];
        if (shared[index] != 0) {
            RejectShared(prefabs, *staged, failures);
            continue;
        }

        if (!live.TryPushBack(staged) || !instances.TryPushBack(&staged->prepared) ||
            !excluded.TryAppend(staged->capture.addedRoots)) {
            failAll(ErrorCode::OutOfMemory);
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
        if (options.replaced) {
            input.replaced = &result.replaced;
            input.ended = &result.ended;
        }

        if (staged.session != nullptr) {
            PrefabSessionRespawnHooks(*staged.session, input);
        }

        // 전파의 다음 상태는 S(흡수면 G 없이 다시 모은 기록)라 그 Capture 진단이 그 진단이다
        // (되돌리기는 없음).
        const Span<const PrefabOverrideIssue> nextIssues =
            staged.nextIsCurrent ? staged.NextIssues() : Span<const PrefabOverrideIssue>{};
        diagnostic = AssetDiagnostic{};
        auto respawned =
            RespawnPrefabInstance(staged.prepared, rows, static_cast<uint32>(slot), input,
                                  staged.archetype, staged.next, nextIssues, &diagnostic);
        if (!respawned) {
            failures.Note(result, respawned.Error(), diagnostic, staged.asset);
            if (staged.session == nullptr && !result.current.IsValid()) {
                KeepLostInstance(placements, staged);
            }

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
        // ForEachLevel이 준 Level은 이 World 레코드라 둘 다 실패하지 않는다(계약 밖이면 건너뛴다 —
        // 그 Level의 레벨 인스턴스는 대상이 아니다).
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
// prefab은 record와 달라도 된다(Make variant 되돌리기 — 16.30.1절 D9): state의 원형과 기록이 같은
// prefab이면 된다. 다른 prefab state는 레벨 인스턴스만 여기로 온다(세션 원소는 FindLevelTarget이
// 거부한다 — 세션 Nested() 원소는 RespawnPrefabEditInstance가 순환 검사와 함께 받는다).
bool RespawnStateMatches(const PrefabInstanceRecord& record,
                         const PrefabInstanceEditState& state) noexcept {
    StringView reason;
    const bool owned = state.archetype.Get() != nullptr &&
                       state.archetype->Asset() == state.placement.prefab.asset &&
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

namespace prefab_editor_detail {

Result<bool> PrefabInstanceArchetypeChanged(const PrefabPlacementArchetypes& archetypes,
                                            const PrefabInstanceRecord& record,
                                            AssetDiagnostic* failure) noexcept {
    auto base = CurrentKey(archetypes, record, record.asset, failure);
    if (!base) {
        return Result<bool>::Failure(base.Error());
    }

    if (base.Value() != record.resolvedRevision) {
        return Result<bool>::Success(true);
    }

    for (const PrefabLayeredNested& layer : record.archetype->LayeredNested()) {
        auto key = CurrentKey(archetypes, record, layer.prefab, failure);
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

} // namespace prefab_editor_detail

namespace prefab_editor_detail {

Result<void> RetargetPrefabInstance(PrefabLevelPlacements& placements, PrefabEditSession* session,
                                    PrefabInstanceId instance,
                                    const PrefabPlacementCaptureInput& capture, AssetId next,
                                    const PrefabRebaseOptions& options, PrefabRebaseResult& out,
                                    AssetDiagnostic* failure) noexcept {
    ResetResult(out, instance);
    RebaseFailures failures(failure, options.stats);
    AssetDiagnostic diagnostic;
    if (auto checked = CheckRebaseWorld(placements); !checked) {
        failures.Note(out, checked.Error(), diagnostic, AssetId{});
        return failures.Outcome();
    }

    const PrefabInstanceRecord* record = placements.Prefabs().FindInstance(instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        failures.Note(out, ErrorCode::StaleHandle, diagnostic, AssetId{});
        return failures.Outcome();
    }

    bool variant = false;
    const bool shaped =
        !next.IsNull() && next != record->asset &&
        (session == nullptr || (PrefabSessionContains(*session, instance, variant) && !variant &&
                                capture.guids.nodeGuid != nullptr));
    if (!shaped) {
        Log::Error(LogPrefabRebase,
                   "Prefab {Prefab} instance {Instance} cannot be moved to prefab {Next}: the "
                   "prefab must be another one, and a session instance must be a nested instance "
                   "of the session with the session node guids",
                   record->asset.value, record->instanceGuid, next.value);
        failures.Note(out, ErrorCode::InvalidArgument, diagnostic, record->asset);
        return failures.Outcome();
    }

    RebaseStaged staged(placements.Prefabs().GetAllocator());
    staged.result = &out;
    staged.session = session;
    staged.asset = record->asset;
    staged.retarget = next;
    staged.capture = capture;
    Result<void> made = staged.OwnRoots();
    if (made) {
        made = StageRebase(placements, instance, staged, &diagnostic);
    }

    if (!made) {
        failures.Note(out, made.Error(), diagnostic, staged.asset);
        return failures.Outcome();
    }

    return RespawnRebaseOne(placements, staged, options, failures);
}

} // namespace prefab_editor_detail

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
    auto changed = NeedsRebase(placements, *record, options, out, &diagnostic);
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
        made = staged.OwnRoots();
    }

    if (made) {
        made = StageRebase(placements, instance, staged, &diagnostic);
    }

    if (!made) {
        failures.Note(out, made.Error(), diagnostic, staged.asset);
        return failures.Outcome();
    }

    if (RebaseInPlace(staged, options, failures)) {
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

    auto changed = NeedsRebase(placements, *record, options, out, &diagnostic);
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
    Result<void> made = staged.OwnRoots();
    if (made) {
        made = StageRebase(placements, instance, staged, &diagnostic);
    }

    if (!made) {
        failures.Note(out, made.Error(), diagnostic, staged.asset);
        return failures.Outcome();
    }

    // 제자리면 id가 그대로라 세션 hook(id 바꾸기·Forget)을 부르지 않는다.
    if (RebaseInPlace(staged, options, failures)) {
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
    // 넣은 대상의 id 열쇠다(slot과 generation — 세션 원소는 낡은 id일 수 있어 slot만 보면 같은
    // slot의 살아 있는 id가 빠진다. 낡은 id는 대상으로 남아 결과가 StaleHandle이다).
    HashSet<uint64> listedIds(allocator);
    auto add = [&](PrefabInstanceId id, PrefabEditSession* session, bool variant) noexcept {
        const uint64 key = (uint64{id.generation} << 32) | uint64{id.slot};
        if (listedIds.Contains(key)) {
            return true;
        }

        return listedIds.Add(key).IsOk() &&
               targets.TryPushBack(RebaseTarget{id, session, variant}).IsOk();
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

        // 잃은 자리(무효 id — 잃을 때 Error 로그가 났다)는 대상이 아니다.
        for (const PrefabInstanceId nested : session->Nested()) {
            if (nested.IsValid() && !add(nested, session, false)) {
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

        auto changed = NeedsRebase(placements, *record, options, result, &diagnostic);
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

        // fill의 Span은 다음 대상의 fill이 덮을 수 있어 바로 복사한다.
        if (filled) {
            filled = entry.OwnRoots();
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

    // 준비한 모든 대상의 주소 번호 handle 겹침을 제자리 판정 전에 본다(Level을 가리지 않는다 —
    // 16.27절 M2: 제자리 대상이 남긴 fill Actor를 다른 대상의 다시 spawn이 파괴하지 않게). 겹친
    // 대상과 제자리로 끝난 대상은 result를 비워 Level 묶음에서 뺀다(다시 spawn 대상이 없는 Level은
    // 훑지 않는다).
    {
        Array<RebaseStaged*> all(allocator);
        Array<uint8> shared(allocator);
        bool marked = all.TryReserve(staged.Size()).IsOk();
        for (const UniquePtr<RebaseStaged>& entry : staged) {
            marked = marked && all.TryPushBack(entry.Get()).IsOk();
        }

        if (marked) {
            if (auto checked = MarkSharedTargets(all.View(), allocator, shared); !checked) {
                marked = false;
            }
        }

        for (usize index = 0; index < all.Size(); ++index) {
            RebaseStaged& entry = *all[index];
            if (!marked) {
                notes.Note(*entry.result, ErrorCode::OutOfMemory, AssetDiagnostic{}, entry.asset);
                entry.result = nullptr;
            } else if (shared[index] != 0) {
                RejectShared(prefabs, entry, notes);
                entry.result = nullptr;
            } else if (RebaseInPlace(entry, options, notes)) {
                entry.result = nullptr;
            }
        }
    }

    // Level마다 한 번 훑고 하나씩 다시 spawn한다(Level 순서 열쇠 순 — 세션 인스턴스의 Level이
    // 목록에 없으면 나온 순으로 뒤에 붙인다).
    for (const UniquePtr<RebaseStaged>& entry : staged) {
        if (entry->result == nullptr) {
            continue;
        }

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
    // 다음 기록은 state라 지금 S의 Capture 진단은 다음 상태의 진단이 아니다.
    staged.nextIsCurrent = false;
    Result<void> made = sync.FillCaptureInput(instance, *record, staged.capture);
    if (made) {
        made = staged.OwnRoots();
    }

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
