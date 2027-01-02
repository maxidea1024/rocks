#include "PlacedPrefabRecord.h"
#include "DeleteRecorded.h"

#include "RemapHandles.h"
#include "SubtreeRecord.h"

#include "../Transactions/RegistryCollect.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <World/ScriptCreationScope.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// 추적 항목이 쥔 override의 크기다(원형은 공유하므로 세지 않는다).
usize OverrideBytes(const PrefabOverrideSet& set) noexcept {
    usize bytes = set.addresses.Size() * sizeof(PrefabNodeAddress);
    for (const PrefabValueOverride& value : set.values) {
        bytes += sizeof(PrefabValueOverride) + value.payload.Size();
    }

    for (const PrefabKeyOverride& key : set.keys) {
        bytes += sizeof(PrefabKeyOverride) + key.key.Size() + key.value.Size();
    }

    for (const PrefabAddedNode& node : set.added) {
        bytes += sizeof(PrefabAddedNode) + node.record.Size();
    }

    return bytes;
}

// 찍지 않고 없앤다. 이미 없으면 성공이다.
Result<void> RemoveNow(const PlacedPrefabServices& services, const PlacedPrefabTarget& target,
                       Allocator& allocator) noexcept {
    const PrefabInstanceId id = services.prefabs->FindInstanceByGuid(target.key);
    if (services.prefabs->FindInstance(id) != nullptr) {
        ObjectSlotHold hold;
        PrefabRemovedInstance removed(allocator);
        return services.prefabs->RemoveInstance(id, hold, removed);
    }

    InstancedStruct<> element;
    auto taken = services.placements->TakeKept(target.level, target.instanceGuid, element);
    return taken || taken.Error() == ErrorCode::NotFound ? Result<void>::Success() : Move(taken);
}

} // namespace

PlacedPrefabRecord::PlacedPrefabRecord(Allocator& allocator, World& world,
                                       const PlacedPrefabServices& services, Kind kind) noexcept
    : allocator_(allocator), world_(world), services_(services), kind_(kind),
      attach_(allocator, world), entries_(allocator), objects_(allocator), covered_(allocator) {
}

Result<void> PlacedPrefabRecord::Add(const PlacedPrefabTarget& target) noexcept {
    auto made = UniquePtr<PlacedPrefabEntry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->target = target;
    return entries_.TryPushBack(Move(made.Value()));
}

Result<void> PlacedPrefabRecord::Describe(PlacedPrefabEntry& entry) noexcept {
    entry.nodes.Clear();
    return AppendInstanceNodes(world_, *services_.prefabs, entry.target, entry.nodes);
}

Result<void> PlacedPrefabRecord::RebuildObjects() noexcept {
    usize total = 0;
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        total += entry->nodes.Size();
    }

    // 새 배열에 만든 뒤 맞바꾼다. 할당이 실패하면 옛 덮개가 남는다.
    Array<ObjectHandle> objects(allocator_);
    Array<ObjectHandle> covered(allocator_);
    if (!objects.TryReserve(total) || !covered.TryReserve(total)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        (void)objects.TryAppend(entry->nodes.View()); // 예약했다
    }

    (void)covered.TryAppend(objects.View());
    algo::Sort(covered.View(), &ObjectHandleLess);
    objects_ = Move(objects);
    covered_ = Move(covered);
    return Result<void>::Success();
}

Result<void> PlacedPrefabRecord::Capture(PlacedPrefabEntry& entry) noexcept {
    entry.nodes.Clear();
    const PrefabInstanceId id = services_.prefabs->FindInstanceByGuid(entry.target.key);
    const PrefabInstanceRecord* record = services_.prefabs->FindInstance(id);
    if (record == nullptr) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> actors(allocator_);
    if (auto listed = AppendInstanceActors(world_, id, *record, actors); !listed) {
        return listed;
    }

    return entry.snapshot.Capture(world_, actors.View(), entry.nodes);
}

Result<void> PlacedPrefabRecord::Remove(PlacedPrefabEntry& entry) noexcept {
    const PrefabInstanceId id = services_.prefabs->FindInstanceByGuid(entry.target.key);
    if (services_.prefabs->FindInstance(id) != nullptr) {
        auto removed = services_.prefabs->RemoveInstance(id, entry.hold, entry.removed);
        if (removed) {
            entry.stored = PlacedPrefabEntry::Stored::Instance;
            reclaimDue_ = true;
        }

        return removed;
    }

    auto taken =
        services_.placements->TakeKept(entry.target.level, entry.target.instanceGuid, entry.kept);
    if (taken) {
        entry.stored = PlacedPrefabEntry::Stored::Kept;
        return taken;
    }

    if (taken.Error() != ErrorCode::NotFound) {
        return taken;
    }

    Log::Warning(LogEditorBackend,
                 "Prefab instance {Instance} was removed outside the transaction history; its "
                 "recorded change is skipped",
                 entry.target.instanceGuid);
    entry.stored = PlacedPrefabEntry::Stored::Nothing;
    return Result<void>::Success();
}

void PlacedPrefabRecord::Discard() noexcept {
    const auto settle = [this]() noexcept {
        if (auto settled = world_.Settle(); !settled) {
            Log::Warning(LogEditorBackend,
                         "A failed placement could not settle the world ({Error})",
                         ErrorCodeName(settled.Error()));
        }
    };

    // 등록 hook이 실패한 인스턴스는 이미 파괴를 기다린다. 먼저 정리해야 추적 항목이 사라진다.
    settle();
    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (auto removed = RemoveNow(services_, entry->target, allocator_); !removed) {
            Log::Error(LogEditorBackend,
                       "Prefab instance {Instance} of a failed placement could not be removed "
                       "({Error})",
                       entry->target.instanceGuid, ErrorCodeName(removed.Error()));
        }
    }

    settle();
}

Result<void> PlacedPrefabRecord::RemoveAll() noexcept {
    // 부착을 먼저 뗀 상태로 옮긴다(처음 지울 때는 이미 그 상태다).
    const Result<void> detached = attach_.MoveAll(true);
    ErrorCode firstError = detached ? ErrorCode::None : detached.Error();

    // 모두 찍은 뒤 모두 없앤다. 하나라도 못 찍으면 아무것도 바꾸지 않는다.
    Result<void> prepared = Result<void>::Success();
    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (prepared && entry->present) {
            prepared = Capture(*entry);
        }
    }

    if (prepared) {
        prepared = RebuildObjects();
    }

    if (!prepared) {
        for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
            if (entry->present) {
                entry->snapshot.Clear();
            }
        }

        (void)attach_.MoveAll(false);
        attach_.ResetMoved();
        return prepared;
    }

    // 앞의 undo가 남긴 연결은 이제 새 스냅샷에 있다.
    if (lateEvents_) {
        lateEvents_->Clear();
    }

    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (!entry->present) {
            continue;
        }

        if (auto removed = Remove(*entry); !removed) {
            Log::Warning(LogEditorBackend,
                         "Prefab instance {Instance} could not be deleted ({Error})",
                         entry->target.instanceGuid, ErrorCodeName(removed.Error()));
            firstError = firstError == ErrorCode::None ? removed.Error() : firstError;
            entry->snapshot.Clear();
            continue;
        }

        entry->present = false;
        entry->changed = entry->stored != PlacedPrefabEntry::Stored::Nothing;
    }

    if (auto settled = world_.Settle(); !settled) {
        Log::Warning(LogEditorBackend,
                     "Deleting prefab instances could not settle the world ({Error})",
                     ErrorCodeName(settled.Error()));
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

void PlacedPrefabRecord::Forget(PlacedPrefabEntry& entry) noexcept {
    entry.snapshot.Clear();
    entry.removed = PrefabRemovedInstance(entry.nodes.GetAllocator());
    entry.kept.Reset();
    // 남은 등록은 같은 객체의 다음 삭제를 막는다.
    entry.hold.Release();
    entry.stored = PlacedPrefabEntry::Stored::Nothing;
}

Result<void> PlacedPrefabRecord::RestoreInstance(PlacedPrefabEntry& entry,
                                                 Array<GraphDeferredEvent>& events) noexcept {
    ErrorCode nativeError = ErrorCode::None;
    Result<void> restored = Result<void>::Success();
    {
        // 되살린 Sparks 객체의 생성 hook이 돌 자리다.
        const ScriptCreationScope creation(world_);
        if (creation.Refusal() != ErrorCode::None) {
            return Result<void>::Failure(creation.Refusal());
        }

        Array<RootRef<Object>> roots(allocator_);
        restored = entry.snapshot.Create(world_, entry.target.level, entry.hold, events, roots,
                                         nativeError);
        if (restored) {
            auto adopted = services_.prefabs->RestoreInstance(entry.removed, roots.View());
            restored = adopted ? Move(restored) : Result<void>::Failure(adopted.Error());
        }
    }

    if (!restored) {
        // 만들다 만 객체는 파괴를 기다린다. 정리해 두어야 다음 시도가 회수하고 다시 만든다.
        if (auto settled = world_.Settle(); !settled) {
            Log::Warning(LogEditorBackend,
                         "A failed prefab restore could not settle the world ({Error})",
                         ErrorCodeName(settled.Error()));
        }

        return restored;
    }

    entry.snapshot.RestoreEditorState(world_);
    if (nativeError != ErrorCode::None) {
        Log::Error(LogEditorBackend,
                   "Native edit data of prefab instance {Instance} could not be restored ({Error})",
                   entry.target.instanceGuid, ErrorCodeName(nativeError));
        ++lastNative_.failed;
        lastNative_.error = lastNative_.error == ErrorCode::None ? nativeError : lastNative_.error;
    }

    return restored;
}

Result<void> PlacedPrefabRecord::Restore(PlacedPrefabEntry& entry,
                                         Array<GraphDeferredEvent>& events) noexcept {
    switch (entry.stored) {
    case PlacedPrefabEntry::Stored::Nothing:
        return Result<void>::Success();
    case PlacedPrefabEntry::Stored::Kept:
        return services_.placements->ReturnKept(entry.target.level, entry.kept);
    case PlacedPrefabEntry::Stored::Instance:
        break;
    }

    // 실패로 두면 undo가 이 자리에서 계속 막힌다.
    if (services_.prefabs->FindInstanceByGuid(entry.target.key).IsValid()) {
        Log::Warning(LogEditorBackend,
                     "Prefab instance {Instance} is not restored because the level got the same "
                     "instance outside the transaction history",
                     entry.target.instanceGuid);
        return Result<void>::Success();
    }

    return RestoreInstance(entry, events);
}

Result<void> PlacedPrefabRecord::RestoreAll() noexcept {
    lastNative_ = {};
    bool pending = false;
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (entry->present || entry->stored != PlacedPrefabEntry::Stored::Instance) {
            continue;
        }

        pending = pending || HasRunningReclaim(world_.Objects());
        for (const ObjectHandle node : entry->nodes) {
            pending = pending || !IsReclaimed(world_, node);
        }
    }

    if (pending) {
        CollectNow(world_, "Restoring prefab instances");
    }

    // 꺼낸 순서의 거꾸로 돌려줘야 보관한 배치가 제자리로 간다.
    ErrorCode firstError = ErrorCode::None;
    Array<GraphDeferredEvent> events(allocator_);
    for (usize index = entries_.Size(); index > 0; --index) {
        PlacedPrefabEntry& entry = *entries_[index - 1];
        if (entry.present) {
            continue;
        }

        const bool stored = entry.stored != PlacedPrefabEntry::Stored::Nothing;
        if (auto restored = Restore(entry, events); !restored) {
            Log::Warning(LogEditorBackend,
                         "Prefab instance {Instance} could not be restored ({Error})",
                         entry.target.instanceGuid, ErrorCodeName(restored.Error()));
            firstError = firstError == ErrorCode::None ? restored.Error() : firstError;
            continue;
        }

        Forget(entry);
        entry.present = true;
        entry.changed = stored;
        // 없는 동안 클래스가 선언을 잃었으면 노드가 줄었다. 목록을 못 만들면 옛 목록이 덮는다.
        Array<ObjectHandle> nodes(allocator_);
        if (AppendInstanceNodes(world_, *services_.prefabs, entry.target, nodes)) {
            entry.nodes = Move(nodes);
        }
    }

    if (lateEvents_) {
        lateEvents_->BindOrKeep(world_, events.View());
    } else {
        (void)BindDeferredEvents(world_.Objects(), world_.Access(), events.View(), true);
    }

    if (auto attached = attach_.MoveAll(false); !attached && firstError == ErrorCode::None) {
        firstError = attached.Error();
    }

    if (auto rebuilt = RebuildObjects(); !rebuilt) {
        Log::Warning(LogEditorBackend, "A restored object list could not be rebuilt ({Error})",
                     ErrorCodeName(rebuilt.Error()));
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

Result<void> PlacedPrefabRecord::CheckApply() const noexcept {
    if (auto settled = world_.CheckSettle(); !settled) {
        return settled;
    }

    return world_.Objects().CheckCollectSafepoint(world_.Access());
}

Result<void> PlacedPrefabRecord::Prepare() noexcept {
    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (!entry->present) {
            continue;
        }

        if (auto described = Describe(*entry); !described) {
            return described;
        }
    }

    return RebuildObjects();
}

Result<void> PlacedPrefabRecord::Apply(bool toRedoSide) noexcept {
    lastNative_ = {};
    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        entry->changed = false;
    }

    attach_.ResetMoved();
    // redo 쪽은 편집하기 전의 상태다. 지우기면 있음, 놓기면 없음이다.
    const bool wantPresent = toRedoSide == (kind_ == Kind::Remove);
    return wantPresent ? RestoreAll() : RemoveAll();
}

usize PlacedPrefabRecord::AppendChanged(Array<ObjectHandle>& revived,
                                        Array<ObjectHandle>& removed) const noexcept {
    usize changed = attach_.MovedCount();
    Result<void> listed = Result<void>::Success();
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (!entry->changed) {
            continue;
        }

        // 펼치지 못한 배치는 객체가 없어도 바뀐 것이다.
        changed += entry->nodes.IsEmpty() ? 1 : entry->nodes.Size();
        if (listed) {
            listed = (entry->present ? revived : removed).TryAppend(entry->nodes.View());
        }
    }

    if (!listed) {
        Log::Warning(LogEditorBackend,
                     "Objects changed by a prefab instance undo could not be listed ({Error}); "
                     "listeners may miss them",
                     ErrorCodeName(listed.Error()));
    }

    return changed;
}

void PlacedPrefabRecord::Finish() noexcept {
    if (!reclaimDue_) {
        return;
    }

    reclaimDue_ = false;
    CollectNow(world_, "Deleting prefab instances");
    usize pending = 0;
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (entry->present) {
            continue;
        }

        for (const ObjectHandle node : entry->nodes) {
            pending += IsReclaimed(world_, node) ? 0 : 1;
        }
    }

    if (pending > 0) {
        Log::Warning(LogEditorBackend,
                     "{Count} object(s) of deleted prefab instances are not reclaimed yet (still "
                     "borrowed or pinned); undo collects again before restoring them",
                     pending);
    }
}

bool PlacedPrefabRecord::Covers(ObjectHandle handle) const noexcept {
    return algo::BinarySearch(covered_.View(), handle, &ObjectHandleLess) != algo::NotFound;
}

void PlacedPrefabRecord::ReleaseCoveredPins(const StructuralStep& covering) noexcept {
    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        entry->snapshot.Pins().ReleaseCovered(covering);
    }
}

void PlacedPrefabRecord::RefreshPins(const TransactionHistory& history) noexcept {
    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (!entry->present && !entry->nodes.IsEmpty()) {
            entry->snapshot.Pins().Refresh(history, entry->nodes[0]);
        }
    }
}

Result<bool> PlacedPrefabRecord::RemapObjects(const ObjectRemapTable& table) noexcept {
    // 잡아 둔 슬롯은 (Outer, 이름)으로 맞추므로 Level이 새 객체로 바뀌면 같은 handle로 되살릴 수
    // 없다.
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        if (table.IsEnded(entry->target.level) ||
            (!entry->present && !table.Fresh(entry->target.level).IsNull())) {
            return Result<bool>::Failure(ErrorCode::Destroyed);
        }
    }

    auto attached = attach_.RemapObjects(table);
    if (!attached) {
        return attached;
    }

    bool changed = attached.Value();
    for (UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        changed = MapHandle(entry->target.level, table) || changed;
        if (entry->present) {
            changed = MapLiveHandles(entry->nodes, table) || changed;
            continue;
        }

        changed = entry->snapshot.RemapObjects(table) || changed;
        if (entry->removed.record.Get() != nullptr) {
            changed = MapHandle(entry->removed.record->attachParent, table) || changed;
        }
    }

    if (!changed) {
        return Result<bool>::Success(false);
    }

    if (auto rebuilt = RebuildObjects(); !rebuilt) {
        return Result<bool>::Failure(rebuilt.Error());
    }

    return Result<bool>::Success(true);
}

usize PlacedPrefabRecord::BoxCount() const noexcept {
    return entries_.Size() + attach_.EntryCount();
}

Span<const ObjectHandle> PlacedPrefabRecord::Objects() const noexcept {
    return objects_.View();
}

Span<const ObjectHandle> PlacedPrefabRecord::CreatedObjects() const noexcept {
    return kind_ == Kind::Place ? objects_.View() : Span<const ObjectHandle>();
}

usize PlacedPrefabRecord::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        bytes += entry->snapshot.Bytes();
        if (entry->removed.record.Get() != nullptr) {
            bytes += OverrideBytes(entry->removed.record->overrides);
        }

        if (const PrefabPlacement* kept = entry->kept.Get<PrefabPlacement>(); kept != nullptr) {
            bytes += OverrideBytes(kept->overrides);
        }
    }

    return bytes;
}

StructuralNativeData PlacedPrefabRecord::LastNativeData() const noexcept {
    return lastNative_;
}

void PlacedPrefabRecord::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        visitor.Visit(entry->target.level);
    }

    attach_.VisitPackageAnchors(visitor);
}

Result<void> PlacedPrefabRecord::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    Array<ObjectHandle> now(allocator_);
    for (const UniquePtr<PlacedPrefabEntry>& entry : entries_) {
        visitor.Visit(StepClaim{entry->target.level, entry->target.key, StepClaimKind::Write});
        visitor.Visit(StepClaim{entry->target.level, {}, StepClaimKind::Inside});
        for (const ObjectHandle node : entry->nodes) {
            visitor.Visit(StepClaim{node, {}, StepClaimKind::Exists});
        }

        if (!entry->present) {
            continue;
        }

        // 기록한 뒤 인스턴스 안에 더한 객체도 함께 없어진다.
        now.Clear();
        if (auto listed = AppendInstanceNodes(world_, *services_.prefabs, entry->target, now);
            !listed) {
            return listed;
        }

        for (const ObjectHandle node : now) {
            visitor.Visit(StepClaim{node, {}, StepClaimKind::Exists});
        }
    }

    return attach_.VisitClaims(visitor);
}

Result<void> RemovePlacedUnrecorded(TransactionHistory& history, World& world,
                                    Span<const PlacedPrefabTarget> targets) noexcept {
    const PlacedPrefabServices services = FindPlacedPrefabServices(world);
    if (!targets.IsEmpty() && !services.IsValid()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // World가 떼는 바깥 부모와 자식은 다른 레벨의 것일 수 있다. 지우기 전에 모든 루트로 찾는다.
    for (const PlacedPrefabTarget& target : targets) {
        const PrefabInstanceId id = services.prefabs->FindInstanceByGuid(target.key);
        const PrefabInstanceRecord* record = services.prefabs->FindInstance(id);
        if (record == nullptr) {
            continue;
        }

        Array<ObjectHandle> actors(history.GetAllocator());
        if (auto listed = AppendInstanceActors(world, id, *record, actors); !listed) {
            return listed;
        }

        MarkAttachmentNeighbors(history, world, actors.View());
    }

    for (const PlacedPrefabTarget& target : targets) {
        if (auto removed = RemoveNow(services, target, history.GetAllocator()); !removed) {
            return removed;
        }

        history.MarkPackages(Span<const ObjectHandle>(&target.level, 1));
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail
