#include "ContentNoticeStep.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

// objects의 패키지를 모두 고칠 수 있는지다.
Result<void> CheckWritable(EditorPackageSet& packages, Span<const ObjectHandle> objects) noexcept {
    for (const ObjectHandle object : objects) {
        auto outermost = packages.Registry().GetOutermost(packages.Access(), object);
        if (!outermost) {
            return Result<void>::Failure(outermost.Error());
        }

        const EditorPackageInfo* info = packages.FindByPackage(outermost.Value());
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (info->readOnly || info->writeProtected) {
            return Result<void>::Failure(ErrorCode::PermissionDenied);
        }
    }

    return Result<void>::Success();
}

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

    if (auto writable = CheckWritable(packages, objects); !writable) {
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

} // namespace rocks::editor
