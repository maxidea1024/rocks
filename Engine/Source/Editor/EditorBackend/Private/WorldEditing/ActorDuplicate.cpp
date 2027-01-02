#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>

#include "DuplicateGraph.h"
#include "DuplicateRecorded.h"
#include "StructuralEntry.h"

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

    auto done = detail::RecordedDuplicate(history, world, entered.Value())
                    .Run(sources, options.offset, copies);

    // 등록 hook이 부탁한 비우기를 기록을 마친 뒤 한다(SpawnActorsRecorded와 같다).
    history.ResetIfRequested();
    return done;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
