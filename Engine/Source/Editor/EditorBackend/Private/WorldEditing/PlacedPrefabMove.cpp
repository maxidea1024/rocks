#include <EditorBackend/WorldEditing/PlacedPrefabMove.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>

#include "PlacedPrefabLookup.h"
#include "PlacedPrefabMoveRecord.h"
#include "ReservedRecord.h"
#include "StructuralEntry.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <World/World.h>

namespace rocks::editor {

using detail::PlacedPrefabMoveEntry;
using detail::PlacedPrefabMoveRecord;
using detail::PlacedPrefabServices;
using detail::PlacedPrefabTarget;
using detail::ReservedRecord;

namespace {

Result<void> CheckTransforms(Span<const Transform> transforms) noexcept {
    for (const Transform& transform : transforms) {
        if (!transform.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// keys의 지금 자리를 처음으로 하는 기록을 만든다.
Result<UniquePtr<PlacedPrefabMoveRecord>> StartMove(TransactionHistory& history, World& world,
                                                    Span<const Guid> keys) noexcept {
    using Out = Result<UniquePtr<PlacedPrefabMoveRecord>>;
    if (keys.IsEmpty()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const PlacedPrefabServices services = detail::FindPlacedPrefabServices(world);
    if (!services.IsValid()) {
        return Out::Failure(ErrorCode::Unsupported);
    }

    Allocator& allocator = history.GetAllocator();
    Array<PlacedPrefabTarget> targets(allocator);
    if (auto found = detail::FindPlacedTargets(world, services, keys, targets); !found) {
        return Out::Failure(found.Error());
    }

    auto made = UniquePtr<PlacedPrefabMoveRecord>::TryMake(allocator, allocator, world, services);
    if (!made) {
        return made;
    }

    for (const PlacedPrefabTarget& target : targets) {
        PackageDirtyState state;
        if (history.FindPackageState(target.level, state) && state.readOnly) {
            return Out::Failure(ErrorCode::Unsupported);
        }

        if (auto added = made.Value()->Add(target); !added) {
            return Out::Failure(added.Error());
        }
    }

    return made;
}

// 옮긴 record를 열린 Transaction에 남긴다. 남기지 못하면 처음 자리로 되돌린다.
Result<void> RecordMove(ReservedRecord& reservation,
                        UniquePtr<PlacedPrefabMoveRecord>&& move) noexcept {
    PlacedPrefabMoveRecord& record = *move;
    UniquePtr<StructuralStep> step = Move(move);
    auto recorded = reservation.Record(step);
    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Moving {Count} prefab instance(s) could not be recorded ({Error}); they are "
                     "moved back",
                     record.Entries().Size(), ErrorCodeName(recorded.Error()));
        (void)record.Restore();
    }

    return recorded;
}

} // namespace

Result<void> MovePlacedPrefabsRecorded(TransactionHistory& history, World& world,
                                       Span<const Guid> keys,
                                       Span<const Transform> transforms) noexcept {
    auto entered = detail::EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (keys.Size() != transforms.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckTransforms(transforms); !checked) {
        return checked;
    }

    auto started = StartMove(history, world, keys);
    if (!started) {
        return Result<void>::Failure(started.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    UniquePtr<PlacedPrefabMoveRecord> record = Move(started.Value());
    if (auto moved = record->MoveTo(transforms); !moved) {
        return moved;
    }

    record->DropUnmoved();
    if (record->Entries().IsEmpty()) {
        return Result<void>::Success();
    }

    if (entered.Value()) {
        return RecordMove(reservation, Move(record));
    }

    // 기록 없는 편집 구간 안이면 알리지 않는다(RocksStrata 40장 40.17절 2).
    if (!history.IsUnrecordedOpen()) {
        Log::Warning(LogEditorBackend,
                     "{Count} prefab instance(s) were moved outside a transaction; the move cannot "
                     "be undone",
                     record->Entries().Size());
    }

    history.MarkStepPackages(*record);
    history.NoteUnrecorded();
    return Result<void>::Success();
}

PlacedPrefabMove::PlacedPrefabMove() noexcept = default;

PlacedPrefabMove::~PlacedPrefabMove() {
    (void)Cancel();
}

Result<void> PlacedPrefabMove::Begin(TransactionHistory& history, World& world,
                                     Span<const Guid> keys) noexcept {
    if (IsActive()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto entered = detail::EnterStructural(history, world);
    if (!entered || !entered.Value()) {
        return Result<void>::Failure(entered ? ErrorCode::NotFound : entered.Error());
    }

    auto started = StartMove(history, world, keys);
    if (!started) {
        return Result<void>::Failure(started.Error());
    }

    history_ = &history;
    record_ = Move(started.Value());
    return Result<void>::Success();
}

Result<void> PlacedPrefabMove::Update(Span<const Transform> transforms) noexcept {
    if (!IsActive()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto checked = CheckTransforms(transforms); !checked) {
        return checked;
    }

    return record_->MoveTo(transforms);
}

Result<void> PlacedPrefabMove::Commit() noexcept {
    if (!IsActive()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    UniquePtr<PlacedPrefabMoveRecord> record = Move(record_);
    TransactionHistory& history = *history_;
    history_ = nullptr;
    record->DropUnmoved();
    if (record->Entries().IsEmpty()) {
        return Result<void>::Success();
    }

    ReservedRecord reservation(history);
    if (auto reserved = reservation.Reserve(); !reserved) {
        (void)record->Restore();
        return reserved;
    }

    return RecordMove(reservation, Move(record));
}

Result<void> PlacedPrefabMove::Cancel() noexcept {
    if (!IsActive()) {
        return Result<void>::Success();
    }

    UniquePtr<PlacedPrefabMoveRecord> record = Move(record_);
    history_ = nullptr;
    return record->Restore();
}

bool PlacedPrefabMove::IsActive() const noexcept {
    return record_.Get() != nullptr;
}

} // namespace rocks::editor
