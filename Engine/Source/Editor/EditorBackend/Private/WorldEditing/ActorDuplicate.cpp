#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>

#include "ActorDuplicator.h"
#include "DuplicateEntityIds.h"
#include "DuplicateEntries.h"
#include "DuplicateGraph.h"
#include "DuplicateInstances.h"
#include "ReservedRecord.h"
#include "StructuralEntry.h"

#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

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
    if (IsPlacedPrefabObject(world, actor)) {
        return Out::Success(ActorDuplicateRefusal::PrefabInstance);
    }

    auto unsaved = detail::IsUnsavedActor(world, actor);
    if (!unsaved) {
        return Out::Failure(unsaved.Error());
    }

    if (unsaved.Value()) {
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
    // 쓰기 전에 받은 목록과 그 일부를 모두 본다.
    Array<detail::DuplicateEntry> entries(allocator);
    if (auto collected = detail::CollectDuplicateEntries(allocator, world, sources, entries);
        !collected) {
        return collected;
    }

    detail::ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    detail::DuplicateEntityIds ids(allocator);
    detail::DuplicateInstances instances(allocator, world);
    detail::ActorDuplicator duplicator(allocator, world, ids, instances);
    Result<void> done = duplicator.Plan(entries.View(), options.offset);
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
        done = duplicator.NoteCopies(history);
    }

    if (done) {
        // 기록하지 못하면 이 함수가 사본을 모두 지운다.
        done = detail::RecordSpawnedActors(history, world, reservation, entered.Value(),
                                           duplicator.Copies(), detail::SubtreeRecord::Roots::Actor,
                                           attached.View());
    } else {
        for (const ObjectHandle copy : duplicator.Copies()) {
            if (!copy.IsNull()) {
                detail::DeleteUnrecordedActor(history, world, copy);
            }
        }
    }

    if (done) {
        // 일부는 뒤에 있다. 부른 쪽이 고른 것만 돌려준다.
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
