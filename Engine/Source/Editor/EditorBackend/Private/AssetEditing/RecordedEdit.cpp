#include "ContentNoticeStep.h"
#include "PackageWritable.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/ObjectCapture.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// 열린 Transaction 안의 일이다: 모두 기록하고 고친 뒤 알린다. write를 불렀으면 wrote가 참이다.
Result<void> WriteRecorded(TransactionHistory& history, Span<const ObjectHandle> objects,
                           const RecordedWrite& write, UniquePtr<StructuralStep>& notice,
                           bool& wrote) noexcept {
    // 다 고친 뒤 알림이 실패하지 않게 단계 자리를 먼저 잡는다.
    if (auto reserved = history.ReserveStructural(); !reserved) {
        return reserved;
    }

    Result<void> done = Result<void>::Success();
    for (const ObjectHandle object : objects) {
        if (done) {
            done = history.RecordObject(object);
        }
    }

    if (done) {
        wrote = true;
        done = write.Execute();
    }

    if (done) {
        done = history.RecordStructural(notice);
    }

    if (!done) {
        history.CancelReservation(1);
    }

    return done;
}

} // namespace

bool CancelFailedEdit(TransactionHistory& history, uint64 transaction, StringView title) noexcept {
    auto canceled = history.Cancel(transaction);
    if (!canceled) {
        Log::Error(LogEditorBackend, "The failed edit '{Title}' could not be reverted ({Error})",
                   title, ErrorCodeName(canceled.Error()));
        // 취소하지 못한 Transaction을 열어 두지 않는다.
        if (auto ended = history.End(transaction); !ended) {
            Log::Error(LogEditorBackend, "The transaction '{Title}' could not be closed ({Error})",
                       title, ErrorCodeName(ended.Error()));
        }

        return false;
    }

    const TransactionOutcome& outcome = canceled.Value();
    if (outcome.objects.failed != 0 || outcome.structuralFailed != 0 || outcome.incomplete) {
        Log::Error(LogEditorBackend,
                   "The failed edit '{Title}' left {Count} object(s) changed ({Error})", title,
                   outcome.objects.failed, ErrorCodeName(outcome.objects.firstError));
        return false;
    }

    return true;
}

Result<void> EditRecorded(TransactionHistory& history, EditorPackageSet& packages, StringView title,
                          Span<const ObjectHandle> objects, const RecordedWrite& write,
                          bool* reverted) noexcept {
    if (reverted != nullptr) {
        *reverted = true;
    }

    if (objects.IsEmpty() || !write.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 열린 Transaction 안에서 고치면 바깥 기록에 섞이고, 실패했을 때 바깥 편집까지 취소한다.
    if (auto idle = history.CheckIdle(); !idle) {
        return idle;
    }

    if (auto entered = history.CheckCommandEntry(); !entered) {
        return entered;
    }

    if (auto writable = detail::CheckPackagesWritable(packages, objects); !writable) {
        return writable;
    }

    // 기록부는 Registry보다 먼저 부서지므로 단계는 그 할당기로 만든다.
    auto notice = UniquePtr<ContentNoticeStep>::TryMake(history.Registry().ObjectAllocator());
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    auto begun = history.Begin(title);
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    UniquePtr<StructuralStep> step = Move(notice.Value());
    bool wrote = false;
    if (auto done = WriteRecorded(history, objects, write, step, wrote); !done) {
        const bool restored = CancelFailedEdit(history, begun.Value(), title);
        if (reverted != nullptr) {
            // write를 부르기 전이면 취소하지 못했어도 객체는 그대로다.
            *reverted = restored || !wrote;
        }

        return done;
    }

    if (auto ended = history.End(begun.Value()); !ended) {
        Log::Error(LogEditorBackend, "The transaction '{Title}' could not be closed ({Error})",
                   title, ErrorCodeName(ended.Error()));
    }

    return Result<void>::Success();
}

Result<void> EditInsideTransaction(TransactionHistory& history, EditorPackageSet& packages,
                                   StringView title, Span<const ObjectHandle> objects,
                                   const RecordedWrite& write, bool* reverted) noexcept {
    if (reverted != nullptr) {
        *reverted = true;
    }

    if (objects.IsEmpty() || !write.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto entered = history.CheckStructuralEntry(); !entered) {
        return entered;
    }

    if (auto writable = detail::CheckPackagesWritable(packages, objects); !writable) {
        return writable;
    }

    auto notice = UniquePtr<ContentNoticeStep>::TryMake(history.Registry().ObjectAllocator());
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    // 실패하면 이 객체들만 되쓰도록 고치기 전의 값을 떠 둔다.
    Array<ObjectCapture> captures(history.GetAllocator());
    for (const ObjectHandle object : objects) {
        ObjectCapture capture;
        if (auto captured = history.CaptureObject(object, capture); !captured) {
            return captured;
        }

        if (auto added = captures.TryPushBack(Move(capture)); !added) {
            return added;
        }
    }

    auto done = write.Execute();
    if (done) {
        done = history.RecordCaptured(history.OpenId(), captures.View());
    }

    if (!done) {
        auto restored = history.RevertCaptured(captures.View(), title);
        const bool isRestored = restored && restored.Value().objects.failed == 0;
        if (!isRestored) {
            Log::Error(
                LogEditorBackend, "The failed edit '{Title}' could not be reverted ({Error})",
                title,
                ErrorCodeName(restored ? restored.Value().objects.firstError : restored.Error()));
        }

        if (reverted != nullptr) {
            *reverted = isRestored;
        }

        return done;
    }

    // 값은 이미 기록됐다. 알리지 못하면 화면이 늦게 따라올 뿐이다.
    UniquePtr<StructuralStep> step = Move(notice.Value());
    if (auto told = history.RecordStructural(step); !told) {
        Log::Warning(LogEditorBackend, "The edit '{Title}' could not be announced ({Error})", title,
                     ErrorCodeName(told.Error()));
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
