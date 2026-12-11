#include <AssetRuntime/Package.generated.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabOverride.generated.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabApply.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <World/World.h>
#include "PrefabInstanceRespawn.h"

// Apply to source 마무리다(Docs/Design/Prefab/19-Pf7c2Apply.ko.md 16.29.12절 PF7c2c): 입력 검사 →
// 열린 편집기 거부 → 다시 모아 대조 → 고르기·나누기 → 적용 World 열기·저장·닫기 → 원 World 전파 →
// 명시 표지 정리.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabApplyFinish{"Prefab"};

// 진단 없는 실패도 failure의 error·asset을 채운다(앞 단계가 채운 진단은 그대로 둔다).
Result<void> FinishFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        failure->error = error;
        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<void>::Failure(error);
}

// id가 sessions 가운데 하나의 Variant()·Nested() 원소인지다(전파 대상 판정).
bool FinishSessionHolds(Span<PrefabEditSession* const> sessions, PrefabInstanceId id) noexcept {
    for (const PrefabEditSession* session : sessions) {
        bool variant = false;
        if (session != nullptr && PrefabSessionContains(*session, id, variant)) {
            return true;
        }
    }

    return false;
}

// world가 편집 World이고 prefabs가 편집기 구성인지다(전파·열기가 받는 World).
bool FinishEditorWorld(const World& world, const PrefabWorld& prefabs) noexcept {
    return world.Kind() == WorldKind::Editor &&
           prefabs.Configuration() == ClassDefaultsConfiguration::Editor;
}

// asset 편집기가 열려 있는지다(openAssets 또는 원 World 세션 — 16.29.1절 F6).
bool FinishEditorOpen(const PrefabApplyInput& input, AssetId asset) noexcept {
    for (const AssetId open : input.openAssets) {
        if (open == asset) {
            return true;
        }
    }

    for (const PrefabEditSession* session : input.sessions) {
        if (session != nullptr && session->Asset() == asset) {
            return true;
        }
    }

    return false;
}

// 집합 하나의 해시다(HashPrefabOverrideSet — 칸 전부를 정해진 순서로 담는다).
Result<ContentHash> FinishSetHash(NamePool& names, const PrefabOverrideSet& set) noexcept {
    ContentHasher hasher;
    if (auto hashed = HashPrefabOverrideSet(hasher, names, set); !hashed) {
        return Result<ContentHash>::Failure(hashed.Error());
    }

    return Result<ContentHash>::Success(hasher.Finish());
}

// 다시 모은 fresh가 plan과 같은지다(정체 칸과 집합 해시 — 16.29.2절 R2).
Result<bool> FinishSamePlan(NamePool& names, const PrefabApplyPlan& plan,
                            const PrefabApplyPlan& fresh) noexcept {
    if (fresh.instanceGuid != plan.instanceGuid || fresh.asset != plan.asset ||
        fresh.resolvedRevision != plan.resolvedRevision || fresh.variant != plan.variant) {
        return Result<bool>::Success(false);
    }

    auto planned = FinishSetHash(names, plan.set);
    if (!planned) {
        return Result<bool>::Failure(planned.Error());
    }

    auto collected = FinishSetHash(names, fresh.set);
    if (!collected) {
        return Result<bool>::Failure(collected.Error());
    }

    return Result<bool>::Success(planned.Value() == collected.Value());
}

// asset 패키지 대표 PrefabAsset의 contentRevision이다(열려 있지 않으면 연다).
Result<ContentHash> FinishPreviousRevision(EditorPackageSet& set, AssetId asset,
                                           AssetDiagnostic* failure) noexcept {
    ObjectHandle package;
    if (const EditorPackageInfo* info = set.Find(asset)) {
        package = info->package;
    } else {
        auto opened = set.Open(asset, nullptr, failure);
        if (!opened) {
            return Result<ContentHash>::Failure(opened.Error());
        }

        package = opened.Value();
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package, StringView());
    if (!representative) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} could not be applied to: its package has no representative "
                   "object: {Error}",
                   asset.value, ErrorCodeName(representative.Error()));
        return Result<ContentHash>::Failure(representative.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} could not be applied to: its asset could not be read: {Error}",
                   asset.value, ErrorCodeName(borrowed.Error()));
        return Result<ContentHash>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<ContentHash>::Failure(pointer.Error());
    }

    return Result<ContentHash>::Success(pointer.Value()->contentRevision);
}

// actor를 파괴 요청한다(이미 파괴 대기면 건너뜀). 실패는 Error 로그이고 첫 오류를 error에 둔다.
void FinishDestroy(World& world, ObjectHandle actor, AssetId asset, ErrorCode& error) noexcept {
    if (actor.IsNull() || world.IsPendingDestroy(actor)) {
        return;
    }

    if (auto destroyed = world.DestroyActor(actor); !destroyed) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply could not destroy an actor of its scratch editing "
                   "session: {Error}",
                   asset.value, ErrorCodeName(destroyed.Error()));
        if (error == ErrorCode::None) {
            error = destroyed.Error();
        }
    }
}

// 추적 인스턴스 id의 Actor를 모두 파괴 요청한다(없는 id는 건너뜀).
void FinishDestroyInstance(PrefabWorld& prefabs, PrefabInstanceId id, AssetId asset,
                           ErrorCode& error) noexcept {
    const PrefabInstanceRecord* record = id.IsValid() ? prefabs.FindInstance(id) : nullptr;
    if (record == nullptr) {
        return;
    }

    for (const ObjectHandle actor : record->actors) {
        FinishDestroy(prefabs.GetWorld(), actor, asset, error);
    }
}

// 적용 세션을 닫는다(16.29.12절 8): 세션 Actor와 중첩·variant 추적 항목 Actor를 파괴 요청하고
// Settle한 뒤 세션을 비운다. 파괴·Settle 실패는 Error 로그이고 첫 오류를 돌려준다(세션은 늘
// 비운다).
Result<void> FinishCloseSession(PrefabWorld& prefabs, PrefabEditSession& session,
                                AssetId asset) noexcept {
    World& world = prefabs.GetWorld();
    ErrorCode error = ErrorCode::None;
    for (const ObjectHandle actor : session.Actors()) {
        FinishDestroy(world, actor, asset, error);
    }

    for (const PrefabInstanceId id : session.Nested()) {
        FinishDestroyInstance(prefabs, id, asset, error);
    }

    FinishDestroyInstance(prefabs, session.Variant(), asset, error);
    session.Clear();
    if (auto settled = world.Settle(); !settled) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply could not settle its scratch world after closing the "
                   "editing session: {Error}",
                   asset.value, ErrorCodeName(settled.Error()));
        if (error == ErrorCode::None) {
            error = settled.Error();
        }
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

// set 주소 번호 number(1부터)의 주소다(범위 밖이면 null).
const PrefabNodeAddress* FinishAddressOf(const PrefabOverrideSet& set, usize number) noexcept {
    return number >= 1 && number <= set.addresses.Size() ? &set.addresses[number - 1] : nullptr;
}

// 올린 항목 closed의 명시 표지를 지운다(16.29.12절 10 — 주소는 plan 집합의 A 주소): 값은 그 단위와
// 아래 단위, key는 최상위 key 필드의 그 key, 추가·삭제 노드는 노드 통째다.
void FinishClearMarks(const PrefabOverrideSet& set, Span<const PrefabOverrideEntryRef> closed,
                      PrefabExplicitOverrides& marks) noexcept {
    for (const PrefabOverrideEntryRef& ref : closed) {
        switch (ref.kind) {
        case PrefabOverrideEntryKind::Value: {
            const PrefabValueOverride& value = set.values[ref.entry];
            if (const PrefabNodeAddress* address = FinishAddressOf(set, value.address)) {
                marks.RemoveUnder(*address, value.path.View());
            }

            break;
        }

        case PrefabOverrideEntryKind::Key: {
            // 명시 key는 최상위 key 단위 필드뿐이다(PrefabExplicitKey::field).
            const PrefabKeyOverride& key = set.keys[ref.entry];
            const PrefabNodeAddress* address = FinishAddressOf(set, key.address);
            if (address != nullptr && key.path.Size() == 1) {
                marks.RemoveKey(*address, key.path[0],
                                PathKey{static_cast<ValueKind>(key.keyKind), key.key.View()});
            }

            break;
        }

        case PrefabOverrideEntryKind::Added: {
            const usize number = static_cast<usize>(set.archetypeNodes) + ref.entry + 1;
            if (const PrefabNodeAddress* address = FinishAddressOf(set, number)) {
                marks.Forget(*address);
            }

            break;
        }

        case PrefabOverrideEntryKind::Removed: {
            if (const PrefabNodeAddress* address = FinishAddressOf(set, set.removed[ref.entry])) {
                marks.Forget(*address);
            }

            break;
        }

        case PrefabOverrideEntryKind::CrossReference:
            break;
        }
    }
}

} // namespace

Result<void> ApplyPrefabInstance(Allocator& allocator, const PrefabApplyInput& input,
                                 PrefabApplyResult& out, AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    out.saved = false;
    out.written = false;
    out.save = PrefabSaveResult{};
    out.previousRevision = ContentHash{};
    out.issues.Clear();
    out.rebased.Clear();
    out.current = input.instance;
    const AssetId asset = input.plan != nullptr ? input.plan->asset : AssetId{};

    // 1. 입력 검사(아무것도 바꾸지 않는다).
    if (input.source == nullptr || input.prepare == nullptr || input.plan == nullptr ||
        input.scratch == nullptr || input.set == nullptr || input.lock == nullptr ||
        input.scratchLevel.IsNull() || !input.instance.IsValid() || asset.IsNull()) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply input is incomplete: the source and scratch worlds, the "
                   "scratch level, the plan and its prepare input, the package set, the lock and "
                   "the instance are required",
                   asset.value);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    PrefabWorld& sourcePrefabs = input.source->Prefabs();
    PrefabWorld& scratchPrefabs = input.scratch->Prefabs();
    World& sourceWorld = sourcePrefabs.GetWorld();
    World& scratchWorld = scratchPrefabs.GetWorld();
    if (&sourceWorld == &scratchWorld) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply needs a scratch world other than the world of the "
                   "instance it applies from",
                   asset.value);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    NamePool* names = sourceWorld.Objects().Names();
    if (names == nullptr || names != scratchWorld.Objects().Names() ||
        names != input.set->Registry().Names()) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply needs the instance world, the scratch world and the "
                   "package set to share one name pool",
                   asset.value);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // 전파가 아무것도 하지 않고 거부하는 입력은 저장 전에 막는다(저장 뒤 원 World가 따라가지
    // 않는다).
    if (input.sync != nullptr && &input.sync->Placements() != input.source) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply was given an editor sync of another world", asset.value);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    for (const PrefabEditSession* session : input.sessions) {
        if (session == nullptr) {
            Log::Error(LogPrefabApplyFinish,
                       "Prefab {Prefab} apply was given a null editing session", asset.value);
            return FinishFail(failure, ErrorCode::InvalidArgument, asset);
        }
    }

    if (!FinishEditorWorld(sourceWorld, sourcePrefabs) ||
        !FinishEditorWorld(scratchWorld, scratchPrefabs)) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply needs editor worlds with the editor configuration",
                   asset.value);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // 표지는 한 객체다: 다시 모으기가 읽는 표지와 Apply가 지우는 표지가 갈리면 낡은 표지가 남는다.
    if (input.explicitOverrides != input.prepare->capture.explicitOverrides) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply was given explicit override marks that differ from the "
                   "marks of its prepare input",
                   asset.value);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // sync가 없으면 레벨 인스턴스를 전파하지 않는다 — I가 저장 뒤 옛 원형에 남지 않게 막는다.
    if (input.sync == nullptr && !FinishSessionHolds(input.sessions, input.instance)) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply from instance {Instance} has no editor sync and the "
                   "instance is not in a given editing session, so it would not be rebased",
                   asset.value, input.plan->instanceGuid);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // 2. 열린 편집기 거부(16.29.1절 F6 — 사용자가 뒤에 저장하면 올린 변경을 덮는다).
    if (FinishEditorOpen(input, asset)) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} cannot be applied to while its editor is open; close or save "
                   "the open editor of the prefab first",
                   asset.value);
        return FinishFail(failure, ErrorCode::Unsupported, asset);
    }

    // 3. 다시 모아 대조(16.29.2절 R2 — 진단은 plan을 만들 때 이미 냈다). 그 뒤 단계는 다시 모은
    // plan을 쓴다(분류·옮긴 항목 표는 추적 항목 상태에서 나와 S가 같아도 갈릴 수 있다). 호출자
    // plan은 대조와 selection 번호의 뜻에만 쓴다.
    PrefabApplyPlan plan(allocator);
    {
        Array<PrefabOverrideIssue> freshIssues(allocator);
        if (auto planned = PlanPrefabApply(sourcePrefabs, input.instance, *input.prepare, plan,
                                           &freshIssues, failure);
            !planned) {
            return FinishFail(failure, planned.Error(), asset);
        }

        auto same = FinishSamePlan(*names, *input.plan, plan);
        if (!same) {
            return FinishFail(failure, same.Error(), asset);
        }

        if (!same.Value()) {
            Log::Error(LogPrefabApplyFinish,
                       "Prefab {Prefab} instance {Instance} changed after its apply plan was "
                       "made; plan again",
                       asset.value, input.plan->instanceGuid);
            return FinishFail(failure, ErrorCode::InvalidArgument, asset);
        }
    }

    // 4. 고르기 닫기·층 나누기.
    Array<PrefabOverrideEntryRef> closed(allocator);
    if (auto closedOk = ClosePrefabApplySelection(plan, input.selection, closed, &out.issues);
        !closedOk) {
        return FinishFail(failure, closedOk.Error(), asset);
    }

    if (closed.IsEmpty()) {
        Log::Info(LogPrefabApplyFinish,
                  "Prefab {Prefab} apply from instance {Instance} had nothing to apply",
                  asset.value, plan.instanceGuid);
        return Result<void>::Success();
    }

    const PrefabInstanceRecord* record = sourcePrefabs.FindInstance(input.instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        return FinishFail(failure, ErrorCode::StaleHandle, asset);
    }

    PrefabApplyLayers layers(allocator);
    if (auto split = SplitPrefabApplyLayers(sourceWorld.Objects().Types(), *record->archetype, plan,
                                            closed.View(), layers, &out.issues);
        !split) {
        return FinishFail(failure, split.Error(), asset);
    }

    // 5. 저장 전 revision(undo 재료).
    auto previous = FinishPreviousRevision(*input.set, asset, failure);
    if (!previous) {
        return FinishFail(failure, previous.Error(), asset);
    }

    out.previousRevision = previous.Value();

    // 6. 적용 World에 apply 입력으로 연다(실패하면 열기가 spawn한 것을 파괴 요청한다).
    PrefabEditSession session(allocator);
    {
        PrefabEditOpenInput open;
        open.set = input.set;
        open.placements = input.scratch;
        open.asset = asset;
        open.level = input.scratchLevel;
        open.issues = &out.issues;
        open.apply = &layers;
        if (auto opened = OpenPrefabAssetForEditing(open, session, failure); !opened) {
            if (auto settled = scratchWorld.Settle(); !settled) {
                Log::Error(LogPrefabApplyFinish,
                           "Prefab {Prefab} apply could not settle its scratch world after a "
                           "failed open: {Error}",
                           asset.value, ErrorCodeName(settled.Error()));
            }

            return FinishFail(failure, opened.Error(), asset);
        }
    }

    // 7. 저장(안전 지점에서).
    ErrorCode saveError = ErrorCode::None;
    if (auto settled = scratchWorld.Settle(); !settled) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} apply could not settle its scratch world before saving: "
                   "{Error}",
                   asset.value, ErrorCodeName(settled.Error()));
        saveError = settled.Error();
    } else {
        auto saved = SavePrefab(allocator, *input.set, *input.lock, scratchWorld,
                                session.SaveInput(scratchPrefabs), asset, failure);
        if (saved) {
            out.saved = true;
            out.written = true;
            out.save = saved.Value();
        } else {
            saveError = saved.Error();
            // 칸 쓰기 뒤 디스크 저장 실패는 메모리 P가 새 값이다(SavePrefab 규칙) — 편집기 공급이
            // 그 P를 보므로 원 World도 따라가야 한다.
            auto after = FinishPreviousRevision(*input.set, asset, nullptr);
            out.written = after && after.Value() != out.previousRevision;
            if (!after) {
                Log::Error(LogPrefabApplyFinish,
                           "Prefab {Prefab} apply could not read the prefab back after a failed "
                           "save ({Error}); whether the prefab changed in memory is unknown, so "
                           "its instances are not rebased",
                           asset.value, ErrorCodeName(after.Error()));
            }
        }
    }

    // 8. 세션 닫기(저장 결과와 상관없이).
    auto sessionClosed = FinishCloseSession(scratchPrefabs, session, asset);
    if (!out.written) {
        return FinishFail(failure, saveError, asset);
    }

    if (saveError != ErrorCode::None) {
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} was changed in memory but could not be saved to disk: {Error}; "
                   "rebasing its instances to the changed prefab",
                   asset.value, ErrorCodeName(saveError));
    }

    // 9. 원 World 전파(P는 이미 바뀌었다 — 닫기 실패여도 한다).
    // 저장 오류를 돌려줄 때는 그 진단을 남긴다(전파는 failure를 들어올 때 비운다).
    AssetDiagnostic rebaseFailure;
    auto rebased = RebasePrefabWorldInstances(
        *input.source, input.sync, input.sessions, input.sessionInputs, input.rebase, out.rebased,
        saveError != ErrorCode::None ? &rebaseFailure : failure);
    const PrefabRebaseResult* own = nullptr;
    for (const PrefabRebaseResult& result : out.rebased) {
        if (result.old == input.instance) {
            own = &result;
            break;
        }
    }

    if (own != nullptr) {
        out.current = own->current;
    } else if (rebased) {
        // 1에서 전파 대상을 보았으므로 계약 위반이다.
        Log::Error(LogPrefabApplyFinish,
                   "Prefab {Prefab} instance {Instance} was not among the rebased instances after "
                   "apply",
                   asset.value, plan.instanceGuid);
        return FinishFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // 10. 명시 표지(I가 새 원형으로 갱신됐을 때만 — 16.28.8절 6).
    if (own != nullptr && own->rebased && input.explicitOverrides != nullptr) {
        FinishClearMarks(plan.set, closed.View(), *input.explicitOverrides);
    }

    if (saveError != ErrorCode::None) {
        return FinishFail(failure, saveError, asset);
    }

    if (!rebased) {
        return FinishFail(failure, rebased.Error(), asset);
    }

    if (!sessionClosed) {
        return FinishFail(failure, sessionClosed.Error(), asset);
    }

    return Result<void>::Success();
}

} // namespace rocks
