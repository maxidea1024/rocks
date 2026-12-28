#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/WorldEditing/ActorDuplicate.h>

#include "ActorDuplicator.h"
#include "ReservedRecord.h"
#include "StructuralEntry.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

StringView DuplicateRefusalText(ActorDuplicateRefusal refusal) noexcept {
    switch (refusal) {
    case ActorDuplicateRefusal::ClassRefuses:
        return "its class does not allow it";
    case ActorDuplicateRefusal::PrefabInstance:
        return "it belongs to a prefab instance";
    case ActorDuplicateRefusal::Transient:
        return "it is not saved with the level";
    case ActorDuplicateRefusal::None:
        break;
    }

    return "";
}

// 쓰기 전에 받은 목록을 모두 본다.
Result<void> CheckDuplicateSources(Allocator& allocator, World& world,
                                   Span<const ObjectHandle> sources) noexcept {
    Array<ObjectHandle> sorted(allocator);
    if (auto copied = sorted.TryAppend(sources); !copied) {
        return copied;
    }

    algo::Sort(sorted.View(), &ObjectHandleLess);
    for (usize index = 1; index < sorted.Size(); ++index) {
        if (sorted[index - 1] == sorted[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const ObjectHandle source : sources) {
        auto refusal = CheckActorDuplicate(world, source);
        if (!refusal) {
            return Result<void>::Failure(refusal.Error());
        }

        if (refusal.Value() != ActorDuplicateRefusal::None) {
            Log::Warning(LogEditorBackend, "Actor #{Slot} cannot be duplicated: {Reason}",
                         source.slot, DuplicateRefusalText(refusal.Value()));
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<ActorDuplicateRefusal> CheckActorDuplicate(World& world, ObjectHandle actor) noexcept {
    using Out = Result<ActorDuplicateRefusal>;
    auto state = world.GetActorState(actor);
    if (!state) {
        return Out::Failure(state.Error());
    }

    if (state.Value() == ActorState::PendingDestroy) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 까닭이 둘이면 사용자가 고칠 수 있는 쪽을 먼저 알린다.
    if (world.GetActorLedgerEntry(actor) != 0) {
        return Out::Success(ActorDuplicateRefusal::PrefabInstance);
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    auto unsaveable = IsUnsaveableObject(world.Objects(), world.Access(), actor, lease.Value());
    if (!unsaveable) {
        return Out::Failure(unsaveable.Error());
    }

    if (unsaveable.Value() || world.IsTransientActor(actor) || world.IsEditorPreviewActor(actor)) {
        return Out::Success(ActorDuplicateRefusal::Transient);
    }

    auto allowed =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.CanBeDuplicated(); });
    if (!allowed) {
        return Out::Failure(allowed.Error());
    }

    return Out::Success(allowed.Value() ? ActorDuplicateRefusal::None
                                        : ActorDuplicateRefusal::ClassRefuses);
}

Result<void> DuplicateActorsRecorded(TransactionHistory& history, World& world,
                                     Span<const ObjectHandle> sources,
                                     const ActorDuplicateOptions& options,
                                     Span<ObjectHandle> copies) noexcept {
    for (ObjectHandle& copy : copies) {
        copy = ObjectHandle{};
    }

    if (sources.IsEmpty() || sources.Size() != copies.Size() || !options.offset.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto entered = detail::EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    Allocator& allocator = history.GetAllocator();
    if (auto checked = CheckDuplicateSources(allocator, world, sources); !checked) {
        return checked;
    }

    detail::ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    detail::ActorDuplicator duplicator(allocator, world);
    Result<void> done = duplicator.Plan(sources, options.offset);
    if (done) {
        done = duplicator.Create();
    }

    if (done) {
        done = duplicator.Place();
    }

    if (done) {
        done = duplicator.Finish();
    }

    Array<ObjectHandle> attached(allocator);
    if (done) {
        done = duplicator.CollectAttached(attached);
    }

    if (done) {
        // 기록하지 못하면 이 함수가 사본을 모두 지운다.
        done = detail::RecordSpawnedActors(history, world, reservation, entered.Value(),
                                           duplicator.Copies(), attached.View());
    } else {
        for (const ObjectHandle copy : duplicator.Copies()) {
            if (!copy.IsNull()) {
                detail::DeleteUnrecordedActor(history, world, copy);
            }
        }
    }

    if (done) {
        for (usize index = 0; index < copies.Size(); ++index) {
            copies[index] = duplicator.Copies()[index];
        }
    }

    // 등록 hook이 부탁한 비우기를 기록을 마친 뒤 한다(SpawnActorsRecorded와 같다).
    history.ResetIfRequested();
    return done;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
