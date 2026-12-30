#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <EditorBackend/AssetEditing/AssetOperationHistory.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Platform/File.h>

#include <Base/InitializerList.h>

// 에셋 조작 되돌리기 기록부다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5a).
namespace rocks::editor {

namespace {

// Push가 undo 목록에 더 잡는 자리다: 새 기록 하나와 undo로 옮길 redo의 중간 실패 기록 하나.
constexpr usize PushUndoSlots = 2;

bool IsPartialRedo(const Array<AssetOperationRecord>& redo) noexcept {
    return !redo.IsEmpty() && redo.Last().applied != 0;
}

bool IsPartialUndo(const Array<AssetOperationRecord>& undo) noexcept {
    return !undo.IsEmpty() && !undo.Last().IsApplied();
}

} // namespace

AssetOperationHistory::AssetOperationHistory(Allocator& allocator) noexcept
    : undo_(allocator), redo_(allocator) {
}

const AssetOperationRecord* AssetOperationHistory::PeekUndo() const noexcept {
    if (IsPartialRedo(redo_)) {
        return &redo_.Last();
    }

    return undo_.IsEmpty() ? nullptr : &undo_.Last();
}

const AssetOperationRecord* AssetOperationHistory::PeekRedo() const noexcept {
    if (IsPartialUndo(undo_)) {
        return &undo_.Last();
    }

    return redo_.IsEmpty() ? nullptr : &redo_.Last();
}

AssetOperationRecord* AssetOperationHistory::UndoTarget(bool& inOpposite) noexcept {
    inOpposite = IsPartialRedo(redo_);
    if (inOpposite) {
        return &redo_.Last();
    }

    return undo_.IsEmpty() ? nullptr : &undo_.Last();
}

AssetOperationRecord* AssetOperationHistory::RedoTarget(bool& inOpposite) noexcept {
    inOpposite = IsPartialUndo(undo_);
    if (inOpposite) {
        return &undo_.Last();
    }

    return redo_.IsEmpty() ? nullptr : &redo_.Last();
}

void AssetOperationHistory::RemoveTrashFiles(AssetOperationRecord& record, usize from,
                                             usize to) noexcept {
    for (usize at = from; at < to; ++at) {
        String& trash = record.steps[at].trashFile;
        if (trash.IsEmpty()) {
            continue;
        }

        // 이미 없는 파일(영구 실패로 버린 기록 — 휴지통 파일이 사라짐)은 지울 것이 없다(NotFound).
        if (files_ == nullptr) {
            Log::Warning(LogEditorBackend,
                         "The trash file '{Path}' of a dropped asset operation is left for the "
                         "session close (no file system)",
                         trash.View());
        } else if (auto status = files_->Delete(trash.View().Data(), trash.View().ByteCount());
                   !status && status.code != platform::FileCode::NotFound) {
            Log::Warning(
                LogEditorBackend,
                "The trash file '{Path}' of a dropped asset operation could not be removed "
                "({Error}); the session close removes it",
                trash.View(), ErrorCodeName(FileErrorCode(status)));
        }

        trash.Clear();
    }
}

void AssetOperationHistory::SettlePartial() noexcept {
    // redo 맨 위의 중간 실패 기록: 다시 한 앞쪽 단계는 디스크에 적용돼 있다 — 그 부분만 undo로
    // 옮긴다.
    if (IsPartialRedo(redo_)) {
        AssetOperationRecord& record = redo_.Last();
        RemoveTrashFiles(record, record.applied, record.steps.Size());
        (void)record.steps.TryRemoveAt(record.applied, record.steps.Size() - record.applied);
        (void)undo_.TryPushBack(rocks::Move(record));
        (void)redo_.TryPopBack();
    }

    // undo 맨 위의 중간 실패 기록: 되돌린 뒤쪽 단계는 redo가 비워지므로 다시 할 수 없다.
    if (IsPartialUndo(undo_)) {
        AssetOperationRecord& record = undo_.Last();
        RemoveTrashFiles(record, record.applied, record.steps.Size());
        (void)record.steps.TryRemoveAt(record.applied, record.steps.Size() - record.applied);
        if (record.steps.IsEmpty()) {
            (void)undo_.TryPopBack();
        }
    }
}

Result<void> AssetOperationHistory::Push(AssetOperationRecord&& record) noexcept {
    // 자리를 먼저 잡는다 — 할당 실패면 기록부를 바꾸지 않는다.
    if (auto reserved = undo_.TryEnsureCapacity(undo_.Size() + PushUndoSlots); !reserved) {
        return reserved;
    }

    SettlePartial();
    // 새 기록은 redo 목록을 비운다(되돌린 복제 단계는 사본을 휴지통에 쥐고 있다).
    for (AssetOperationRecord& dropped : redo_) {
        RemoveTrashFiles(dropped, 0, dropped.steps.Size());
    }

    redo_.Clear();
    (void)undo_.TryPushBack(rocks::Move(record));
    while (undo_.Size() > AssetOperationHistoryLimit) {
        RemoveTrashFiles(undo_[0], 0, undo_[0].steps.Size());
        (void)undo_.TryRemoveAt(0);
    }

    return Result<void>::Success();
}

Result<void> AssetOperationHistory::ReserveRedo() noexcept {
    return redo_.TryEnsureCapacity(redo_.Size() + 1);
}

Result<void> AssetOperationHistory::ReserveUndo() noexcept {
    return undo_.TryEnsureCapacity(undo_.Size() + 1);
}

void AssetOperationHistory::MoveUndoTopToRedo() noexcept {
    if (undo_.IsEmpty()) {
        return;
    }

    if (!redo_.TryPushBack(rocks::Move(undo_.Last()))) {
        Log::Error(LogEditorBackend,
                   "The undone asset operation could not be kept for redo although its slot was "
                   "reserved; it is dropped");
        RemoveTrashFiles(undo_.Last(), 0, undo_.Last().steps.Size());
    }

    (void)undo_.TryPopBack();
}

void AssetOperationHistory::MoveRedoTopToUndo() noexcept {
    if (redo_.IsEmpty()) {
        return;
    }

    if (!undo_.TryPushBack(rocks::Move(redo_.Last()))) {
        Log::Error(LogEditorBackend,
                   "The redone asset operation could not be kept for undo although its slot was "
                   "reserved; it is dropped");
        RemoveTrashFiles(redo_.Last(), 0, redo_.Last().steps.Size());
    }

    (void)redo_.TryPopBack();
}

void AssetOperationHistory::RemoveStep(AssetOperationRecord& record, usize index) noexcept {
    if (index >= record.steps.Size()) {
        return;
    }

    RemoveTrashFiles(record, index, index + 1);
    (void)record.steps.TryRemoveAt(index);
    if (index < record.applied) {
        --record.applied;
    }
}

void AssetOperationHistory::Drop(const AssetOperationRecord& record) noexcept {
    for (Array<AssetOperationRecord>* list : {&undo_, &redo_}) {
        for (usize at = 0; at < list->Size(); ++at) {
            AssetOperationRecord& candidate = (*list)[at];
            if (&candidate == &record) {
                RemoveTrashFiles(candidate, 0, candidate.steps.Size());
                (void)list->TryRemoveAt(at);
                return;
            }
        }
    }
}

void AssetOperationHistory::Clear() noexcept {
    undo_.Clear();
    redo_.Clear();
}

} // namespace rocks::editor
