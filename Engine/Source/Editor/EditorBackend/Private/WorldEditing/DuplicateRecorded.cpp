#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateRecorded.h"

#include "ActorLabelSet.h"
#include "StructuralEntry.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>

#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/EditObjects.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor::detail {

RecordedDuplicate::RecordedDuplicate(TransactionHistory& history, World& world,
                                     bool record) noexcept
    : history_(history), world_(world), allocator_(history.GetAllocator()), record_(record),
      services_(FindPlacedPrefabServices(world)), entries_(allocator_), targets_(allocator_),
      ids_(allocator_), instances_(allocator_, world),
      duplicator_(allocator_, world, ids_, instances_), attached_(allocator_), actorSlot_(history),
      instanceSlot_(history) {
}

Result<void> RecordedDuplicate::Gather(Span<const ObjectHandle> sources) noexcept {
    HashSet<ObjectHandle> seen(allocator_);
    for (const ObjectHandle source : sources) {
        auto state = world_.GetActorState(source);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        if (state.Value() == ActorState::PendingDestroy || seen.Contains(source)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = seen.Add(source); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Array<ObjectHandle> plain(allocator_);
    if (auto split = SplitPlacedActors(world_, sources, "duplicated", plain, targets_); !split) {
        return split;
    }

    if (auto collected = CollectDuplicateEntries(allocator_, world_, plain.View(), entries_);
        !collected) {
        return collected;
    }

    return CheckInstances(targets_.View());
}

Result<void>
RecordedDuplicate::CheckInstances(Span<const PlacedPrefabTarget> targets) const noexcept {
    Array<ObjectHandle> levels(allocator_);
    for (const PlacedPrefabTarget& target : targets) {
        bool known = false;
        for (const ObjectHandle level : levels) {
            known = known || level == target.level;
        }

        if (known) {
            continue;
        }

        if (auto pushed = levels.TryPushBack(target.level); !pushed) {
            return pushed;
        }

        if (PackageDirtyState state;
            history_.FindPackageState(target.level, state) && state.readOnly) {
            Log::Warning(LogEditorBackend,
                         "Prefab instance {Instance} cannot be duplicated: its level is read only",
                         target.instanceGuid);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        usize added = 0;
        for (const PlacedPrefabTarget& other : targets) {
            added += other.level == target.level ? 1 : 0;
        }

        Array<PrefabInstanceId> tracked(allocator_);
        if (auto listed = services_.prefabs->CollectInstances(target.level, tracked); !listed) {
            return listed;
        }

        const usize used = tracked.Size() + services_.placements->FailedCount(target.level);
        if (used > MaxPrefabPlacementsPerLevel || added > MaxPrefabPlacementsPerLevel - used) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    return Result<void>::Success();
}

Result<void> RecordedDuplicate::Reserve() noexcept {
    if (!record_) {
        return Result<void>::Success();
    }

    if (!targets_.IsEmpty()) {
        if (auto reserved = instanceSlot_.Reserve(); !reserved) {
            return reserved;
        }
    }

    return entries_.IsEmpty() ? Result<void>::Success() : actorSlot_.Reserve();
}

Result<void> RecordedDuplicate::Plan(Span<const ObjectHandle> sources,
                                     const Vec3d& offset) noexcept {
    // 보통 Actor의 자리는 부모가 인스턴스의 사본에 생기는지에 달렸다. 그래서 먼저 뜬다.
    if (!targets_.IsEmpty()) {
        PrefabPlacementSync* sync = PrefabPlacementSync::Find(*services_.placements);
        if (sync == nullptr) {
            Log::Warning(LogEditorBackend,
                         "{Count} prefab instance(s) cannot be duplicated: this world does not "
                         "store its prefab placements",
                         targets_.Size());
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (auto captured = instances_.Capture(*sync, services_, targets_.View()); !captured) {
            return captured;
        }

        for (const ObjectHandle source : sources) {
            if (instances_.IndexOf(source) != IndexNone && !instances_.HasCopy(source)) {
                Log::Warning(LogEditorBackend,
                             "Actor #{Slot} cannot be duplicated: it is not saved with its prefab "
                             "instance",
                             source.slot);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }
    }

    if (auto planned = duplicator_.Plan(entries_.View(), offset); !planned) {
        return planned;
    }

    if (!targets_.IsEmpty()) {
        if (auto checked = CheckRenewedIds(); !checked) {
            return checked;
        }

        if (auto added = instances_.AddEntityIds(ids_); !added) {
            return added;
        }

        if (auto remapped = instances_.RemapEntities(ids_); !remapped) {
            return remapped;
        }
    }

    return MakeLabels(sources);
}

Result<void> RecordedDuplicate::CheckRenewedIds() const noexcept {
    DuplicateEntityIds renewed(allocator_);
    bool any = false;
    for (const DuplicateEntry& entry : entries_) {
        Guid local;
        bool renews = false;
        auto read = world_.With<Actor>(entry.actor, [&](Actor& actor) noexcept {
            local = actor.GetEntityGuid();
            renews = actor.RenewsDuplicateIds();
        });
        if (!read) {
            return read;
        }

        if (!renews) {
            continue;
        }

        auto level = world_.GetActorLevel(entry.actor);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        any = true;
        // 있는지만 본다. 새 값은 쓰지 않는다.
        if (auto added =
                renewed.Add(level.Value(), Guid{}, local, local, world_.GetEntityId(entry.actor));
            !added) {
            return added;
        }
    }

    if (!any) {
        return Result<void>::Success();
    }

    auto found = instances_.FindReferenceTo(renewed);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value() == IndexNone) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorBackend,
                 "Prefab instance {Instance} cannot be duplicated together with an actor it "
                 "references, because that actor gives its copy new inner ids; duplicate them "
                 "separately",
                 targets_[found.Value()].instanceGuid);
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> RecordedDuplicate::MakeLabels(Span<const ObjectHandle> sources) noexcept {
    ActorLabelSet labels(allocator_);
    if (auto collected = labels.Collect(world_); !collected) {
        return collected;
    }

    Array<uint8> named(allocator_);
    if (auto sized = named.TryResize(targets_.Size()); !sized) {
        return sized;
    }

    for (uint8& mark : named) {
        mark = 0;
    }

    // 받은 차례로 짓고, 저절로 함께 복제한 일부가 그 뒤다.
    usize place = 0;
    for (const ObjectHandle source : sources) {
        const usize instance = instances_.IndexOf(source);
        if (instance == IndexNone) {
            if (auto made = duplicator_.MakeLabel(place++, labels); !made) {
                return made;
            }

            continue;
        }

        if (named[instance] != 0) {
            continue;
        }

        named[instance] = 1;
        if (auto made = instances_.MakeLabel(instance, labels); !made) {
            return made;
        }
    }

    while (place < entries_.Size()) {
        if (auto made = duplicator_.MakeLabel(place++, labels); !made) {
            return made;
        }
    }

    return Result<void>::Success();
}

Result<void> RecordedDuplicate::PlaceInstances(const Vec3d& offset) noexcept {
    auto made = UniquePtr<PlacedPrefabRecord>::TryMake(allocator_, allocator_, world_, services_,
                                                       PlacedPrefabRecord::Kind::Place);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 놓기 전에 더한다. 그래야 놓다가 실패해도 모두 없앨 수 있다.
    for (const PlacedPrefabTarget& target : instances_.Targets()) {
        if (auto added = made.Value()->Add(target); !added) {
            return added;
        }
    }

    placed_ = made.Value().Get();
    instanceStep_ = Move(made.Value());
    return instances_.Spawn(services_, offset);
}

Result<void> RecordedDuplicate::MakeActors() noexcept {
    if (auto created = duplicator_.Create(); !created) {
        return created;
    }

    if (auto placed = duplicator_.Place(); !placed) {
        return placed;
    }

    if (auto finished = duplicator_.Finish(); !finished) {
        return finished;
    }

    return duplicator_.CollectAttached(attached_);
}

Result<void> RecordedDuplicate::NoteCopies() const noexcept {
    const Span<const ObjectReplacement> pairs = instances_.Pairs();
    Array<ObjectHandle> from(allocator_);
    Array<ObjectHandle> to(allocator_);
    if (!from.TryReserve(pairs.Size()) || !to.TryReserve(pairs.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectReplacement& pair : pairs) {
        (void)from.TryPushBack(pair.from); // 예약했다
        (void)to.TryPushBack(pair.to);
    }

    if (auto noted = history_.NoteCopies(from.View(), to.View()); !noted) {
        return noted;
    }

    return entries_.IsEmpty() ? Result<void>::Success() : duplicator_.NoteCopies(history_);
}

Result<void> RecordedDuplicate::RecordWithInstances() noexcept {
    if (!record_) {
        if (!history_.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Actors} actor(s) and {Instances} prefab instance(s) were duplicated "
                         "outside a transaction; they cannot be undone",
                         entries_.Size(), targets_.Size());
        }

        history_.MarkPackages(duplicator_.Copies());
        for (const PlacedPrefabTarget& target : instances_.Targets()) {
            history_.MarkPackages(Span<const ObjectHandle>(&target.level, 1));
        }

        history_.NoteUnrecorded();
        return Result<void>::Success();
    }

    if (auto described = placed_->Prepare(); !described) {
        return described;
    }

    UniquePtr<StructuralStep> actorStep;
    if (!entries_.IsEmpty()) {
        auto made = MakeSpawnRecord(history_, world_, duplicator_.Copies(),
                                    SubtreeRecord::Roots::Actor, attached_.View());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        actorStep = Move(made.Value());
    }

    if (auto recorded = instanceSlot_.Record(instanceStep_); !recorded) {
        return recorded;
    }

    return actorStep.Get() != nullptr ? actorSlot_.Record(actorStep) : Result<void>::Success();
}

Result<void> RecordedDuplicate::Record() noexcept {
    if (targets_.IsEmpty()) {
        return RecordSpawnedActors(history_, world_, actorSlot_, record_, duplicator_.Copies(),
                                   SubtreeRecord::Roots::Actor, attached_.View());
    }

    auto recorded = RecordWithInstances();
    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Duplicating {Actors} actor(s) and {Instances} prefab instance(s) could not "
                     "be recorded ({Error}); the copies are deleted",
                     entries_.Size(), targets_.Size(), ErrorCodeName(recorded.Error()));
        Discard();
    }

    return recorded;
}

void RecordedDuplicate::DeleteActors() noexcept {
    for (const ObjectHandle copy : duplicator_.Copies()) {
        if (!copy.IsNull()) {
            DeleteUnrecordedActor(history_, world_, copy);
        }
    }
}

void RecordedDuplicate::Discard() noexcept {
    // 인스턴스에 붙은 보통 사본을 먼저 지운다.
    DeleteActors();
    if (placed_ == nullptr) {
        return;
    }

    for (const PlacedPrefabTarget& target : instances_.Targets()) {
        history_.MarkPackages(Span<const ObjectHandle>(&target.level, 1));
    }

    placed_->Discard();
    history_.NoteUnrecorded();
}

Result<void> RecordedDuplicate::Run(Span<const ObjectHandle> sources, const Vec3d& offset,
                                    Span<ObjectHandle> copies) noexcept {
    if (auto gathered = Gather(sources); !gathered) {
        return gathered;
    }

    if (auto reserved = Reserve(); !reserved) {
        return reserved;
    }

    if (auto planned = Plan(sources, offset); !planned) {
        return planned;
    }

    Result<void> done = targets_.IsEmpty() ? Result<void>::Success() : PlaceInstances(offset);
    if (done && !entries_.IsEmpty()) {
        done = MakeActors();
    }

    if (done) {
        done = NoteCopies();
    }

    if (!done) {
        Discard();
        return done;
    }

    // 기록하지 못하면 Record가 사본을 모두 지운다.
    if (auto recorded = Record(); !recorded) {
        return recorded;
    }

    // 일부는 뒤에 있다. 부른 쪽이 고른 것만 돌려준다.
    usize place = 0;
    for (usize index = 0; index < copies.Size(); ++index) {
        copies[index] = instances_.IndexOf(sources[index]) == IndexNone
                            ? duplicator_.Copies()[place++]
                            : instances_.FindCopy(sources[index]);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
