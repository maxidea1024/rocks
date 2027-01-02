#include <EditorBackend/Transactions/TransactionHistory.h>

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

// 준비한 값을 쓰고 기록하는 연산이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md M2).
namespace rocks::editor {

namespace {

bool WasWritten(const EditObjectResult& result) noexcept {
    return result.write != EditWriteState::NotWritten && !result.cancelled;
}

} // namespace

Result<void> TransactionHistory::SwapRecorded(Span<FieldValueEdit> edits) noexcept {
    if (edits.IsEmpty()) {
        return CheckStructuralEntry();
    }

    Array<Guid> fields(allocator_);
    Array<DetachedValue*> values(allocator_);
    Array<UndoTarget> targets(allocator_);
    if (!fields.TryReserve(edits.Size()) || !values.TryReserve(edits.Size()) ||
        !targets.TryReserve(edits.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    HashSet<ObjectHandle> owners(allocator_);
    for (usize begin = 0; begin < edits.Size();) {
        const ObjectHandle owner = edits[begin].owner;
        if (owners.Contains(owner)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = owners.Add(owner); !added) {
            return Result<void>::Failure(added.Error());
        }

        usize end = begin;
        for (; end < edits.Size() && edits[end].owner == owner; ++end) {
            bool valid = edits[end].box.Get() != nullptr && !edits[end].box->IsEmpty();
            for (usize before = begin; before < end; ++before) {
                valid = valid && !(edits[before].field == edits[end].field);
            }

            if (!valid) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            (void)fields.TryPushBack(edits[end].field); // 예약했다
            (void)values.TryPushBack(edits[end].box.Get());
        }

        (void)targets.TryPushBack(
            UndoTarget{owner,
                       Span<const Guid>(fields.Data() + begin, end - begin),
                       Span<DetachedValue* const>(values.Data() + begin, end - begin),
                       {},
                       {}});
        begin = end;
    }

    for (const UndoTarget& target : targets) {
        if (auto recorded = RecordFields(target.object, target.fields); !recorded) {
            return recorded;
        }
    }

    const auto apply = [this](Span<const UndoTarget> chosen) noexcept {
        appliedResults_.Clear();
        if (auto reserved = appliedResults_.TryReserve(chosen.Size()); !reserved) {
            return reserved;
        }

        applying_ = true;
        appliedReceived_ = false;
        auto result = ApplyUndo(registry_, access_, chosen);
        applying_ = false;
        if (!result) {
            return Result<void>::Failure(result.Error());
        }

        if (!appliedReceived_ || appliedResults_.Size() != chosen.Size()) {
            platform::Fatal("Transaction history did not receive per-object results for a "
                            "recorded value swap (edit observer contract violation)");
        }

        return Result<void>::Success();
    };

    if (auto applied = apply(targets.View()); !applied) {
        return applied;
    }

    ErrorCode firstError = ErrorCode::None;
    usize written = 0;
    for (usize index = 0; index < targets.Size(); ++index) {
        const EditObjectResult& result = appliedResults_[index];
        if (WasWritten(result)) {
            targets[written++] = targets[index];
            continue;
        }

        firstError = firstError == ErrorCode::None ? result.result : firstError;
        Log::Warning(LogEditorBackend, "Values of object #{Slot} could not be replaced ({Error})",
                     targets[index].object.slot, ErrorCodeName(result.result));
    }

    if (written == targets.Size()) {
        return Result<void>::Success();
    }

    // 쓴 것만 되돌린다. 상자가 쓰기 전 값을 담고 있다.
    (void)targets.TryResize(written); // 줄이기라 실패하지 않는다
    const Result<void> undone = targets.IsEmpty() ? Result<void>::Success() : apply(targets.View());
    for (usize index = 0; index < targets.Size(); ++index) {
        if (!undone || !WasWritten(appliedResults_[index])) {
            Log::Error(LogEditorBackend,
                       "Values of object #{Slot} could not be restored after a failed "
                       "replacement; they stay recorded in the open transaction",
                       targets[index].object.slot);
        }
    }

    return Result<void>::Failure(firstError != ErrorCode::None ? firstError
                                                               : ErrorCode::Unsupported);
}

} // namespace rocks::editor
