#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <PrefabEditor/PrefabMakeVariant.h>
#include <World/World.h>
#include "PrefabApplyFinish.h"
#include "PrefabApplyPlanInternal.h"
#include "PrefabInstanceRespawn.h"
#include "PrefabRebaseRetarget.h"

// Make variant다(Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30.3절): 입력 검사 → V 열린 편집기·
// 빈 prefab → 낡은 I 거부 → fill·plan(V 층 하나 분류) → 옮길 항목 닫기·나누기 → V 저장(새 variant
// 열기) → 다시 모은 S 대조 → I를 V로 다시 spawn → 명시 표지 정리.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabMakeVariant{"Prefab"};

// 진단 없는 실패도 failure의 error·asset을 채운다(앞 단계가 채운 진단은 그대로 둔다).
Result<void> VariantFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        failure->error = error;
        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<void>::Failure(error);
}

// 집합의 네 종류 항목 수 합이다(교차 참조 행은 세지 않는다).
uint32 VariantEntryCount(const PrefabOverrideSet& set) noexcept {
    return static_cast<uint32>(set.values.Size() + set.keys.Size() + set.added.Size() +
                               set.removed.Size());
}

// 집합 하나의 해시다(HashPrefabOverrideSet).
Result<ContentHash> VariantSetHash(NamePool& names, const PrefabOverrideSet& set) noexcept {
    ContentHasher hasher;
    if (auto hashed = HashPrefabOverrideSet(hasher, names, set); !hashed) {
        return Result<ContentHash>::Failure(hashed.Error());
    }

    return Result<ContentHash>::Success(hasher.Finish());
}

// 결과를 비운다(다시 spawn 결과는 다시 spawn 전 실패에도 old·current가 instance다).
void VariantReset(PrefabMakeVariantResult& out, PrefabInstanceId instance) noexcept {
    out.save = PrefabApplySave{};
    out.moved = 0;
    out.kept = 0;
    out.issues.Clear();
    out.rebased.old = instance;
    out.rebased.current = instance;
    out.rebased.rebased = false;
    out.rebased.inPlace = false;
    out.rebased.error = ErrorCode::None;
    out.rebased.issues.Clear();
    out.current = instance;
}

} // namespace

Result<void> MakePrefabVariant(Allocator& allocator, const PrefabMakeVariantInput& input,
                               PrefabMakeVariantResult& out, AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    VariantReset(out, input.instance);
    const AssetId variant = input.variant;

    // 1. 입력 검사(아무것도 바꾸지 않는다).
    if (input.source == nullptr || input.scratch == nullptr || input.set == nullptr ||
        input.lock == nullptr || input.scratchLevel.IsNull() || !input.instance.IsValid() ||
        variant.IsNull()) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab variant {Variant} input is incomplete: the source and scratch worlds, "
                   "the scratch level, the package set, the lock, the instance and the new variant "
                   "are required",
                   variant.value);
        return VariantFail(failure, ErrorCode::InvalidArgument, variant);
    }

    PrefabWorld& sourcePrefabs = input.source->Prefabs();
    PrefabWorld& scratchPrefabs = input.scratch->Prefabs();
    World& sourceWorld = sourcePrefabs.GetWorld();
    World& scratchWorld = scratchPrefabs.GetWorld();
    if (&sourceWorld == &scratchWorld) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab variant {Variant} needs a scratch world other than the world of the "
                   "instance",
                   variant.value);
        return VariantFail(failure, ErrorCode::InvalidArgument, variant);
    }

    NamePool* names = sourceWorld.Objects().Names();
    if (names == nullptr || names != scratchWorld.Objects().Names() ||
        names != input.set->Registry().Names()) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab variant {Variant} needs the instance world, the scratch world and the "
                   "package set to share one name pool",
                   variant.value);
        return VariantFail(failure, ErrorCode::InvalidArgument, variant);
    }

    if (input.sync != nullptr && &input.sync->Placements() != input.source) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab variant {Variant} was given an editor sync of another world",
                   variant.value);
        return VariantFail(failure, ErrorCode::InvalidArgument, variant);
    }

    for (const PrefabEditSession* session : input.sessions) {
        if (session == nullptr) {
            Log::Error(LogPrefabMakeVariant,
                       "Prefab variant {Variant} was given a null editing session", variant.value);
            return VariantFail(failure, ErrorCode::InvalidArgument, variant);
        }
    }

    if (!prefab_editor_detail::IsPrefabApplyEditorWorld(sourceWorld, sourcePrefabs) ||
        !prefab_editor_detail::IsPrefabApplyEditorWorld(scratchWorld, scratchPrefabs)) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab variant {Variant} needs editor worlds with the editor configuration",
                   variant.value);
        return VariantFail(failure, ErrorCode::InvalidArgument, variant);
    }

    const PrefabInstanceRecord* record = sourcePrefabs.FindInstance(input.instance);
    if (record == nullptr || record->archetype.Get() == nullptr) {
        return VariantFail(failure, ErrorCode::StaleHandle, variant);
    }

    const AssetId base = record->asset;
    const Guid instanceGuid = record->instanceGuid;

    // 대상 종류(16.30.1절 D6): 세션 Nested() 원소 또는 레벨 배치 인스턴스(sync 필요).
    PrefabEditSession* owner = nullptr;
    for (PrefabEditSession* session : input.sessions) {
        bool edited = false;
        if (PrefabSessionContains(*session, input.instance, edited)) {
            if (edited) {
                Log::Error(LogPrefabMakeVariant,
                           "Prefab {Prefab} instance {Instance} is the variant being edited in "
                           "its session; it is not a placement and cannot become a new variant",
                           base.value, instanceGuid);
                return VariantFail(failure, ErrorCode::InvalidArgument, base);
            }

            owner = session;
            break;
        }
    }

    if (owner == nullptr && input.sync == nullptr) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab {Prefab} instance {Instance} is a level instance but no editor sync was "
                   "given",
                   base.value, instanceGuid);
        return VariantFail(failure, ErrorCode::InvalidArgument, base);
    }

    // 형이 바뀐 값을 클래스 기본값으로 읽은 원 World는 V에 쓰지 않는다(Docs/Design/Prefab 16.41.5절
    // J2·J3).
    if (const uint64 retyped = prefab_editor_detail::PrefabSourceRetypedFields(
            input.sourceRetypedFields, input.sessions);
        retyped != 0) {
        Log::Error(
            LogPrefabMakeVariant,
            "Prefab variant {Variant} cannot be made from instance {Instance}: its world "
            "opened {Retyped} stored field values with a changed type; restore the old field "
            "types before making it",
            variant.value, instanceGuid, retyped);
        return prefab_editor_detail::PrefabRefuseRetypedSource(failure, variant);
    }

    if (variant == base) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab {Prefab} instance {Instance} cannot become a variant of its own prefab "
                   "saved into that prefab",
                   base.value, instanceGuid);
        return VariantFail(failure, ErrorCode::InvalidArgument, variant);
    }

    // 2. V 열린 편집기 거부.
    if (prefab_editor_detail::IsPrefabEditorOpen(input.openAssets, input.sessions, variant)) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab {Variant} cannot become a new variant while its editor is open",
                   variant.value);
        return VariantFail(failure, ErrorCode::Unsupported, variant);
    }

    // 3. V는 호출자가 만든 빈 prefab이어야 한다(16.30.1절 D3 — 다른 prefab을 덮지 않는다).
    {
        auto empty = prefab_editor_detail::IsEmptyPrefabPackage(*input.set, variant, failure);
        if (!empty) {
            return VariantFail(failure, empty.Error(), variant);
        }

        if (!empty.Value()) {
            Log::Error(LogPrefabMakeVariant,
                       "Prefab {Variant} is not a new empty prefab; a variant is made only into "
                       "a newly created prefab",
                       variant.value);
            return VariantFail(failure, ErrorCode::InvalidArgument, variant);
        }
    }

    // 4. 낡은 I 거부(16.30.1절 D7).
    {
        auto changed = prefab_editor_detail::PrefabInstanceArchetypeChanged(
            input.source->Archetypes(), *record, failure);
        if (!changed) {
            return VariantFail(failure, changed.Error(), base);
        }

        if (changed.Value()) {
            Log::Error(LogPrefabMakeVariant,
                       "Prefab {Prefab} instance {Instance} is older than its prefab; rebase it "
                       "before making a variant",
                       base.value, instanceGuid);
            return VariantFail(failure, ErrorCode::InvalidArgument, base);
        }
    }

    // 5. fill(addedRoots는 사본으로 — 다시 spawn까지 쓴다)과 plan(V 층 하나 분류).
    PrefabPlacementCaptureInput capture;
    Array<ObjectHandle> roots(allocator);
    {
        Result<void> filled = Result<void>::Success();
        if (owner == nullptr) {
            filled = input.sync->FillCaptureInput(input.instance, *record, capture);
        } else {
            capture.guids = owner->Guids();
            if (input.sessionInputs.fill != nullptr) {
                filled = input.sessionInputs.fill(*owner, input.instance, capture,
                                                  input.sessionInputs.user);
            }
        }

        if (filled) {
            filled = roots.TryAppend(capture.addedRoots);
        }

        if (!filled) {
            return VariantFail(failure, filled.Error(), base);
        }

        capture.addedRoots = roots.View();
    }

    if (capture.explicitOverrides != input.explicitOverrides) {
        Log::Error(LogPrefabMakeVariant,
                   "Prefab {Prefab} instance {Instance} was given explicit override marks that "
                   "differ from the marks of its fill",
                   base.value, instanceGuid);
        return VariantFail(failure, ErrorCode::InvalidArgument, base);
    }

    PrefabApplyPlanInput planInput;
    planInput.capture = capture;
    planInput.variant = true;
    PrefabApplyPlan plan(allocator);
    if (auto planned =
            PlanPrefabApply(sourcePrefabs, input.instance, planInput, plan, &out.issues, failure);
        !planned) {
        return VariantFail(failure, planned.Error(), base);
    }

    // 6. 옮길 항목(가장 큰 닫힌 집합)과 V 층(옮길 항목이 없어도 빈 층 — 16.30.6절 R2).
    Array<PrefabOverrideEntryRef> moved(allocator);
    if (auto closed = ClosePrefabVariantSelection(plan, moved, &out.issues); !closed) {
        return VariantFail(failure, closed.Error(), base);
    }

    out.moved = static_cast<uint32>(moved.Size());
    out.kept = VariantEntryCount(plan.set) - out.moved;
    PrefabApplyLayers layers(allocator);
    if (auto split = SplitPrefabApplyLayers(sourceWorld.Objects().Types(), *record->archetype, plan,
                                            moved.View(), layers, &out.issues);
        !split) {
        return VariantFail(failure, split.Error(), base);
    }

    // 7. V 저장(P의 새 variant로 열어 apply 입력을 병합 — 16.30.1절 D4).
    const prefab_editor_detail::PrefabApplySaveContext context{input.scratch, input.scratchLevel,
                                                               input.set, input.lock};
    auto closedSession = prefab_editor_detail::SavePrefabApplyLayers(
        allocator, context, variant, base, layers, out.issues, out.save, failure);
    const ErrorCode saveError = out.save.error;
    const ErrorCode closeError = closedSession ? ErrorCode::None : closedSession.Error();
    if (!out.save.written) {
        // 메모리를 바꾸지 않고 멈췄으면 늘 열기·저장 오류가 있다(닫기는 열기가 성공했을 때만).
        if (saveError == ErrorCode::None) {
            Log::Error(LogPrefabMakeVariant,
                       "Prefab variant {Variant} stopped without a save error or a changed prefab",
                       variant.value);
            return VariantFail(failure, ErrorCode::InvalidArgument, variant);
        }

        return VariantFail(failure, saveError, variant);
    }

    // 8. 다시 모은 S가 plan과 같은지 본다(16.30.6절 R5 — 표지 열쇠와 옮긴 항목이 plan 번호다).
    // 저장 오류를 돌려줄 때는 그 진단을 남긴다.
    AssetDiagnostic laterFailure;
    AssetDiagnostic* later = saveError != ErrorCode::None ? &laterFailure : failure;
    {
        PrefabApplyPlan fresh(allocator);
        Array<PrefabOverrideIssue> freshIssues(allocator);
        if (auto planned = PlanPrefabApply(sourcePrefabs, input.instance, planInput, fresh,
                                           &freshIssues, later);
            !planned) {
            return VariantFail(failure, saveError != ErrorCode::None ? saveError : planned.Error(),
                               saveError != ErrorCode::None ? variant : base);
        }

        auto before = VariantSetHash(*names, plan.set);
        auto after = VariantSetHash(*names, fresh.set);
        if (!before || !after || before.Value() != after.Value()) {
            Log::Error(
                LogPrefabMakeVariant,
                "Prefab {Prefab} instance {Instance} changed while its variant {Variant} was "
                "saved; the instance is not moved to the variant",
                base.value, instanceGuid, variant.value);
            const ErrorCode error = !before  ? before.Error()
                                    : !after ? after.Error()
                                             : ErrorCode::InvalidArgument;
            return VariantFail(failure, saveError != ErrorCode::None ? saveError : error,
                               saveError != ErrorCode::None ? variant : base);
        }
    }

    // 다시 spawn(16.30.1절 D5 — 늘 다시 spawn).
    PrefabRebaseOptions options = input.rebase;
    options.respawnOnly = true;
    auto retargeted = prefab_editor_detail::RetargetPrefabInstance(
        *input.source, owner, input.instance, capture, variant, options, out.rebased, later);
    out.current = out.rebased.current;

    // 9. 명시 표지(I가 V로 다시 spawn됐을 때만 — 16.30.1절 D8).
    if (out.rebased.rebased && input.explicitOverrides != nullptr) {
        prefab_editor_detail::ClearPrefabApplyMarks(plan.set, moved.View(),
                                                    *input.explicitOverrides);
    }

    if (saveError != ErrorCode::None) {
        return VariantFail(failure, saveError, variant);
    }

    if (!retargeted) {
        return VariantFail(failure, retargeted.Error(), base);
    }

    if (closeError != ErrorCode::None) {
        return VariantFail(failure, closeError, variant);
    }

    return Result<void>::Success();
}

} // namespace rocks
