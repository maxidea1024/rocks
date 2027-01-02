#include "PrefabLevelSpace.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabPlacementCopy.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/LevelTransform.h>
#include <World/World.h>

// 편집기 레벨 배치 동기화다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2).
namespace rocks {

namespace prefab_placement_sync {

constexpr LogCategory LogPrefabPlacementSync{"Prefab"};

Result<Transform> ToLevelSpace(World& world, ObjectHandle level,
                               const Transform& transform) noexcept {
    auto levelTransform = world.GetLevelTransform(level);
    if (!levelTransform) {
        return Result<Transform>::Failure(levelTransform.Error());
    }

    if (IsIdentityLevelTransform(levelTransform.Value())) {
        return Result<Transform>::Success(transform);
    }

    return Result<Transform>::Success(
        RemoveLevelTransformFrom(levelTransform.Value(), transform, LevelTransformParts::All()));
}

} // namespace prefab_placement_sync

Result<void> CapturePrefabPlacement(PrefabWorld& prefabs, PrefabInstanceId instance,
                                    const PrefabPlacementCaptureInput& input, PrefabPlacement& out,
                                    Array<PrefabOverrideIssue>* issues,
                                    AssetDiagnostic* failure) noexcept {
    if (input.numbers != nullptr) {
        input.numbers->Clear();
    }

    if (!instance.IsValid()) {
        Log::Error(prefab_placement_sync::LogPrefabPlacementSync,
                   "Prefab placement capture needs a tracked instance; an untracked spawn keeps no "
                   "instance entry");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(instance);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 구운 레벨 인스턴스의 배치는 쿠킹한 셀에만 있다(Docs/Design/WorldStreaming 3.8절 9). Entity
    // 값이 감싼 값이라 편집 배치로 되돌릴 수 없다.
    if (record->levelInstanceGuid != Guid{}) {
        Log::Error(prefab_placement_sync::LogPrefabPlacementSync,
                   "Prefab {Prefab} instance {Instance} is embedded from a level instance; edit it "
                   "in its own level",
                   record->asset.value, record->instanceGuid);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!record->attachParent.IsNull()) {
        Log::Error(prefab_placement_sync::LogPrefabPlacementSync,
                   "Prefab {Prefab} instance {Instance} is attached to a parent; level placements "
                   "cannot store an attachment yet",
                   record->asset.value, record->instanceGuid);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.instanceGuid = record->instanceGuid;
    if (auto assigned = out.prefab.TryAssign(record->asset, StringView()); !assigned) {
        return assigned;
    }

    out.baseRevision = record->resolvedRevision;
    // 인스턴스 기록은 World 좌표라 레벨 좌표로 되돌려 쓴다(16.42절 T4).
    auto local =
        prefab_placement_sync::ToLevelSpace(prefabs.GetWorld(), record->level, record->transform);
    if (!local) {
        return Result<void>::Failure(local.Error());
    }

    out.transform = local.Value();
#if ROCKS_WITH_EDITOR_DATA
    out.folderId = record->folderId;
    if (auto named = out.label.TryAssign(record->label.View()); !named) {
        return named;
    }
#endif

    // 층 쿠킹 키는 레벨 쿠커만 채운다(편집기 저장은 비운다 — 29-Pf8Cook.ko.md 16.37.3절 B9 4).
    out.layerRevisions.Clear();
    out.entityFrame.Clear();
    if (!out.entityFrame.TryAppend(record->entityFrame.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    PrefabCollectInput collect;
    collect.instanceGuid = record->instanceGuid;
    collect.entityFrame = record->entityFrame.View();
    collect.nodes = record->nodes.View();
    collect.added = record->added.View();
    collect.addedRoots = input.addedRoots;
    collect.guids = input.guids;
    collect.explicitOverrides = input.explicitOverrides;
    collect.numbers = input.numbers;
    collect.frameMismatches = input.frameMismatches;
    // 층 원형 인스턴스는 spawn에 준 집합의 NestedInstance를 그대로 다시 낸다(15.29.15절).
    collect.spawned = &record->overrides;
    collect.absorbedNested = input.absorbedNested;
    // spawn이 적용하지 못한 고아·검토 항목을 다음 집합으로 옮긴다(16.6절 PF7a1).
    collect.carried.set = &record->overrides;
    collect.carried.entries = record->unapplied.View();
    collect.carried.incomplete = record->unappliedIncomplete;
    collect.lostNodes = record->lostNodes.View();
    return CollectPrefabOverrides(prefabs, *record->archetype, collect, out.overrides, issues,
                                  failure);
}

Result<UniquePtr<PrefabPlacementSync>>
PrefabPlacementSync::Create(Allocator& allocator, PrefabLevelPlacements& placements,
                            const PrefabPlacementInputs& inputs) noexcept {
    using Out = UniquePtr<PrefabPlacementSync>;
    auto made = UniquePtr<PrefabPlacementSync>::TryMake(allocator, allocator, placements, inputs);
    if (!made) {
        return Result<Out>::Failure(made.Error());
    }

    PrefabPlacementSyncHook hook;
    hook.sync = &PrefabPlacementSync::OnSync;
    hook.user = made.Value().Get();
    if (auto set = placements.SetSync(hook); !set) {
        return Result<Out>::Failure(set.Error());
    }

    made.Value()->set_ = true;
    return made;
}

PrefabPlacementSync* PrefabPlacementSync::Find(const PrefabLevelPlacements& placements) noexcept {
    const PrefabPlacementSyncHook& hook = placements.SyncHook();
    return hook.sync == &PrefabPlacementSync::OnSync ? static_cast<PrefabPlacementSync*>(hook.user)
                                                     : nullptr;
}

PrefabPlacementSync::PrefabPlacementSync(Allocator& allocator, PrefabLevelPlacements& placements,
                                         const PrefabPlacementInputs& inputs) noexcept
    : allocator_(allocator), placements_(&placements), inputs_(inputs), guids_(allocator) {
}

PrefabPlacementSync::~PrefabPlacementSync() {
    if (set_) {
        placements_->ClearSync(this);
    }
}

Result<Guid> PrefabPlacementSync::NodeGuid(ObjectHandle node) noexcept {
    if (node.IsNull()) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    if (const Guid* found = guids_.Find(node)) {
        return Result<Guid>::Success(*found);
    }

    auto issued = TryNewGuid();
    if (!issued) {
        return Result<Guid>::Failure(issued.Error());
    }

    if (auto inserted = guids_.Insert(node, issued.Value()); !inserted) {
        return Result<Guid>::Failure(inserted.Error());
    }

    return issued;
}

PrefabNodeGuids PrefabPlacementSync::Guids() noexcept {
    PrefabNodeGuids guids;
    guids.nodeGuid = &PrefabPlacementSync::Lookup;
    guids.user = this;
    return guids;
}

Result<Guid> PrefabPlacementSync::Lookup(ObjectHandle node, void* user) noexcept {
    return static_cast<PrefabPlacementSync*>(user)->NodeGuid(node);
}

Result<void> PrefabPlacementSync::OnSync(PrefabLevelPlacements& placements, ObjectHandle level,
                                         LevelPlacementSyncPurpose purpose,
                                         Array<InstancedStruct<>>& out, void* user) noexcept {
    (void)placements;
    return static_cast<PrefabPlacementSync*>(user)->Collect(level, purpose, out);
}

Result<void> PrefabPlacementSync::FillCaptureInput(PrefabInstanceId instance,
                                                   const PrefabInstanceRecord& record,
                                                   PrefabPlacementCaptureInput& input) noexcept {
    input.guids = Guids();
    if (inputs_.fill == nullptr) {
        return Result<void>::Success();
    }

    return inputs_.fill(instance, record, input, inputs_.user);
}

Result<void> PrefabPlacementSync::CaptureOne(PrefabInstanceId id, PrefabPlacement& out,
                                             Array<PrefabPlacementIssue>& found) noexcept {
    PrefabWorld& prefabs = placements_->Prefabs();
    const PrefabInstanceRecord* record = prefabs.FindInstance(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Array<PrefabOverrideIssue> issues(allocator_);
    AssetDiagnostic failure;
    PrefabPlacementCaptureInput input;
    auto captured = FillCaptureInput(id, *record, input);
    if (captured) {
        captured = CapturePrefabPlacement(prefabs, id, input, out, &issues, &failure);
    }

    LogPrefabOverrideIssues(record->asset, issues.View());
    for (const PrefabOverrideIssue& issue : issues) {
        if (auto pushed = found.TryPushBack(PrefabPlacementIssue{id, issue, ErrorCode::None});
            !pushed) {
            return pushed;
        }
    }

    if (!captured) {
        PrefabPlacementIssue issue;
        issue.instance = id;
        issue.override.code = failure.code;
        issue.error = captured.Error();
        if (auto pushed = found.TryPushBack(issue); !pushed) {
            return pushed;
        }
    }

    return captured;
}

Result<void> PrefabPlacementSync::Collect(ObjectHandle level, LevelPlacementSyncPurpose purpose,
                                          Array<InstancedStruct<>>& out) noexcept {
    // 저장·Tryout 복제가 같은 기록을 쓴다(29장 16.37.3절 B9 1 — 목적별 거부 없음).
    (void)purpose;
    PrefabPlacementSync& self = *this;
    PrefabWorld& prefabs = placements_->Prefabs();
    Array<PrefabInstanceId> ids(self.allocator_);
    if (auto listed = prefabs.CollectInstances(level, ids); !listed) {
        return listed;
    }

    // 모든 인스턴스를 먼저 기록한다(하나라도 실패하면 out을 바꾸지 않는다 — 추적 항목은 바꾸지
    // 않는다, 14.7절 PF5e2).
    TypeRegistry& types = prefabs.GetWorld().Objects().Types();
    Array<InstancedStruct<>> made(self.allocator_);
    if (!made.TryReserve(ids.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 실패한 인스턴스를 모두 알리려고 끝까지 본다(할당 실패는 바로 끝낸다).
    Array<PrefabPlacementIssue> found(self.allocator_);
    Result<void> failed = Result<void>::Success();
    for (const PrefabInstanceId id : ids) {
        InstancedStruct<> element;
        if (auto emplaced = element.Emplace<PrefabPlacement>(types, self.allocator_); !emplaced) {
            return emplaced;
        }

        auto captured = CaptureOne(id, *element.Get<PrefabPlacement>(), found);
        if (!captured && captured.Error() == ErrorCode::OutOfMemory) {
            return captured;
        }

        if (!captured) {
            failed = failed ? Move(captured) : Move(failed);
        } else if (failed) {
            if (auto pushed = made.TryPushBack(Move(element)); !pushed) {
                return pushed;
            }
        }
    }

    if (inputs_.report != nullptr) {
        inputs_.report(found.View(), inputs_.user);
    }

    if (!failed) {
        return failed;
    }

    // spawn에 실패해 보관한 원소를 원래 byte 그대로 함께 낸다(Docs/Design/Prefab 16.6a절). 레벨
    // 배치는 NestedInstance 추가 노드를 담을 수 있다(29장 16.37.3절 B9 1 — P6-D8을 레벨 배치에서
    // 해제). 추적 기록과 보관 원소(잃은 레벨 인스턴스의 편집 World 기록 — 16.23절) 모두 그대로
    // 쓴다.
    Array<InstancedStruct<>> kept(self.allocator_);
    if (auto listed = placements_->CollectFailed(level, kept); !listed) {
        return listed;
    }

    if (!out.TryReserve(out.Size() + made.Size() + kept.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 둘 다 instanceGuid GuidLess 순이다 — made는 CollectInstances 순서(항목의 지역 instanceGuid
    // GuidLess 순)이고 capture가 그 Guid를 placement.instanceGuid로 적는다, kept는 CollectFailed
    // 순서다. 섞어 낸다(같은 Guid면 추적 먼저, 같은 상태면 같은 byte).
    usize tracked = 0;
    usize stored = 0;
    while (tracked < made.Size() || stored < kept.Size()) {
        const bool takeStored =
            tracked == made.Size() ||
            (stored < kept.Size() && GuidLess(kept[stored].Get<PrefabPlacement>()->instanceGuid,
                                              made[tracked].Get<PrefabPlacement>()->instanceGuid));
        InstancedStruct<>& element = takeStored ? kept[stored++] : made[tracked++];
        if (auto pushed = out.TryPushBack(Move(element)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<PrefabInstanceId> DuplicatePrefabPlacement(PrefabPlacementSync& sync,
                                                  PrefabInstanceId source, Guid instanceGuid,
                                                  const Transform& transform,
                                                  Array<PrefabOverrideIssue>* issues,
                                                  AssetDiagnostic* failure) noexcept {
    // 실패한 복사의 진단은 남기지 않는다(들어올 때 크기로 되돌린다 — 줄이기는 실패하지 않는다).
    const usize issueMark = issues != nullptr ? issues->Size() : 0;
    PrefabPlacementCopy copy(sync.Placements().GetAllocator());
    const Result<void> captured =
        CapturePrefabPlacementCopy(sync, source, instanceGuid, copy, issues, failure);
    auto spawned =
        captured ? SpawnPrefabPlacementCopy(sync.Placements(), copy, transform, issues, failure)
                 : Result<PrefabInstanceId>::Failure(captured.Error());
    if (!spawned && issues != nullptr) {
        (void)issues->TryResize(issueMark);
    }

    return spawned;
}

} // namespace rocks
