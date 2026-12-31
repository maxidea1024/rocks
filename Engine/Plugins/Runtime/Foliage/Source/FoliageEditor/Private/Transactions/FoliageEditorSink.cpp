#include "FoliageEditorSink.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "FoliageChangeStep.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Foliage/Cells/FoliageCellActor.generated.h>
#include <Foliage/Cells/FoliageCellActor.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Cells/FoliageCellLookup.h>
#include <World/World.h>

namespace rocks {

namespace {

// user는 FoliageCellKey다.
Result<void> PrepareRecordedFoliageCell(World& world, ObjectHandle actor, void* user) noexcept {
    return PrepareFoliageCell(world, actor, *static_cast<const FoliageCellKey*>(user));
}

// user는 칸 Actor의 handle이다.
Result<void> PrepareRecordedFoliageActor(World& world, ObjectHandle actor, void* user) noexcept {
    return PrepareFoliageActor(world, actor, *static_cast<const ObjectHandle*>(user));
}

} // namespace

FoliageEditorSink::FoliageEditorSink(editor::TransactionHistory& history, World& world) noexcept
    : history_(history), world_(world) {
}

FoliageEditorSink::~FoliageEditorSink() {
    End(false);
}

Result<void> FoliageEditorSink::Begin(StringView title) noexcept {
    if (IsOpen() || history_.IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto begun = history_.Begin(title);
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    if (auto held = history_.HoldOpen(begun.Value()); !held) {
        (void)history_.End(begun.Value());
        return held;
    }

    id_ = begun.Value();
    isDiscarded_ = false;
    return Result<void>::Success();
}

Result<void> FoliageEditorSink::Join() noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!history_.IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    id_ = history_.OpenId();
    isJoined_ = true;
    isDiscarded_ = false;
    return Result<void>::Success();
}

void FoliageEditorSink::End(bool isKept) noexcept {
    if (!IsOpen()) {
        return;
    }

    DropPrepared();
    const uint64 id = id_;
    id_ = 0;
    if (isJoined_) {
        isJoined_ = false;
        return;
    }

    history_.ReleaseHold();
    if (isKept && !isDiscarded_) {
        if (auto ended = history_.End(id); !ended) {
            Log::Error(LogFoliageEditor, "A foliage edit could not be closed: {Error}",
                       ErrorCodeName(ended.Error()));
        }

        return;
    }

    auto canceled = history_.Cancel(id);
    if (canceled) {
        return;
    }

    // 취소하지 못하면 기록이라도 남겨 사용자가 되돌릴 수 있게 한다.
    Log::Error(LogFoliageEditor, "A foliage edit could not be canceled: {Error}",
               ErrorCodeName(canceled.Error()));
    (void)history_.End(id);
}

Result<void> FoliageEditorSink::CheckRecording() noexcept {
    return IsOpen() && history_.OpenId() == id_ ? Result<void>::Success()
                                                : Result<void>::Failure(ErrorCode::NotFound);
}

bool FoliageEditorSink::CanEdit(World& world, ObjectHandle level) noexcept {
    return isLevelEditable_ && &world == &world_ && level == world.PersistentLevel();
}

Result<ObjectHandle> FoliageEditorSink::SpawnCell(World& world,
                                                  const FoliageCellKey& key) noexcept {
    if (auto recording = CheckRecording(); !recording) {
        return Result<ObjectHandle>::Failure(recording.Error());
    }

    auto params = FoliageCellSpawnParams(world, key);
    if (!params) {
        return Result<ObjectHandle>::Failure(params.Error());
    }

    FoliageCellKey filled = key;
    return editor::SpawnActorRecorded<FoliageCellActor>(
        history_, world, params.Value(),
        editor::SpawnPrepare{&PrepareRecordedFoliageCell, &filled});
}

void FoliageEditorSink::Discard(World& world, Span<const ObjectHandle> actors) noexcept {
    DropPrepared();
    isDiscarded_ = true;
    if (!isJoined_) {
        return;
    }

    Array<ObjectHandle> present(FoliageAllocator());
    auto done = present.TryReserve(actors.Size());
    for (usize index = 0; done && index < actors.Size(); ++index) {
        if (world.GetActorLevel(actors[index])) {
            (void)present.TryPushBack(actors[index]);
        }
    }

    if (done && !present.IsEmpty()) {
        done = editor::DestroyActorsRecorded(history_, world, present.View());
    }

    if (!done) {
        Log::Error(LogFoliageEditor,
                   "Actors made by a failed foliage edit could not be removed: {Error}",
                   ErrorCodeName(done.Error()));
    }
}

Result<void> FoliageEditorSink::Prepare(World& world, Array<FoliageBlockChange>&& changes,
                                        Array<FoliageBaseChange>&& bases) noexcept {
    if (auto recording = CheckRecording(); !recording) {
        return recording;
    }

    auto made = FoliageChangeStep::Make(world, Move(changes), Move(bases));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto reserved = history_.ReserveStructural(); !reserved) {
        return reserved;
    }

    prepared_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> FoliageEditorSink::SpawnActors(World& world,
                                            Span<const FoliageActorSpawn> spawns) noexcept {
    Array<ObjectHandle> cells(FoliageAllocator());
    Array<editor::ActorSpawn> wrapped(FoliageAllocator());
    Array<ObjectHandle> spawned(FoliageAllocator());
    // cells의 자리를 가리키므로 먼저 다 확보한다.
    auto reserved = cells.TryReserve(spawns.Size());
    if (reserved) {
        reserved = wrapped.TryReserve(spawns.Size());
    }

    if (reserved) {
        reserved = spawned.TryResize(spawns.Size());
    }

    if (!reserved) {
        return reserved;
    }

    for (const FoliageActorSpawn& spawn : spawns) {
        (void)cells.TryPushBack(spawn.cell);
        editor::ActorSpawn each;
        each.type = spawn.type;
        each.params = &spawn.params;
        each.prepare = editor::SpawnPrepare{&PrepareRecordedFoliageActor, &cells[cells.Size() - 1]};
        (void)wrapped.TryPushBack(each);
    }

    return editor::SpawnActorsRecorded(history_, world, wrapped.View(), spawned.View());
}

Result<void> FoliageEditorSink::DestroyActors(World& world,
                                              Span<const ObjectHandle> actors) noexcept {
    return editor::DestroyActorsRecorded(history_, world, actors);
}

void FoliageEditorSink::Record(World&) noexcept {
    // Prepare가 자리를 잡아 두었으므로 실패하지 않는다. 실패했다면 End가 취소한다.
    if (auto recorded = history_.RecordStructural(prepared_); !recorded) {
        Log::Error(LogFoliageEditor, "A foliage edit could not be recorded: {Error}",
                   ErrorCodeName(recorded.Error()));
        Discard(world_, {});
        return;
    }

    prepared_.Reset();
}

void FoliageEditorSink::DropPrepared() noexcept {
    if (prepared_) {
        prepared_.Reset();
        history_.CancelReservation(1);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
