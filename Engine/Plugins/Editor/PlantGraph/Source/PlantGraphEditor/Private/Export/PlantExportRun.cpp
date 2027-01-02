#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantExportRun.h"

#include "../Session/PlantGraphSession.h"

#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <PlantGraphTools/Graph/PlantGraphRunner.h>

namespace rocks::plant {

PlantExportRun::PlantExportRun(Allocator& allocator, editor::EditorAssetSession& assets,
                               PlantGraphSession& session, WorkerScheduler* scheduler) noexcept
    : allocator_(allocator), assets_(assets), session_(session), scheduler_(scheduler),
      items_(allocator) {
}

PlantExportRun::~PlantExportRun() noexcept {
    Finish();
}

Result<void> PlantExportRun::Start(Kind kind, AssetId graph, Span<const Guid> chosen,
                                   bool isForced) noexcept {
    if (job_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto cancel = CancelSource::Create(allocator_);
    if (!cancel) {
        return Result<void>::Failure(cancel.Error());
    }

    if (kind == Kind::Write) {
        auto scope = assets_.BeginWrite();
        if (!scope) {
            return Result<void>::Failure(scope.Error());
        }

        scope_ = Move(scope.Value());
    }

    items_.Clear();
    error_ = ErrorCode::None;
    isCancelled_ = false;
    cancel_ = Move(cancel.Value());
    auto job = UniquePtr<PlantExportJob>::TryMake(allocator_, assets_.Service(),
                                                  scope_.IsActive() ? &scope_.Lock() : nullptr,
                                                  PlantExportOptions{.isForced = isForced,
                                                                     .isCheck = kind == Kind::Check,
                                                                     .scheduler = scheduler_,
                                                                     .cancel = cancel_.Token()},
                                                  items_);
    if (!job) {
        End(ErrorCode::None);
        return Result<void>::Failure(job.Error());
    }

    job_ = Move(job.Value());
    auto started = job_->Start({&graph, 1}, chosen);
    if (!started) {
        End(ErrorCode::None);
    }

    return started;
}

void PlantExportRun::Cancel() noexcept {
    if (job_) {
        isCancelled_ = true;
        cancel_.Cancel();
        // 앞의 미리보기 계산이 끝나기를 기다리지 않는다.
        if (isWaiting_ && session_.Recall()) {
            isWaiting_ = false;
        }
    }
}

bool PlantExportRun::Update() noexcept {
    if (!job_ || (isWaiting_ && session_.IsLent())) {
        return false;
    }

    isWaiting_ = false;
    if (job_->NeedsWork() && isCancelled_) {
        // 이미 취소해 계산하지 않고 바로 돌아온다.
        job_->Work();
        return true;
    }

    if (job_->NeedsWork()) {
        PlantExportJob* const job = job_.Get();
        auto lent = session_.Lend(PlantComputeLane::Task::CreateLambda(
            [job](PlantGraphRunner& runner) noexcept { job->Work(&runner); }));
        if (lent) {
            isWaiting_ = true;
            return false;
        }

        // 빌릴 수 없어도 이미 쓴 것은 기록해야 한다.
        Finish();
        error_ = lent.Error();
        return true;
    }

    const auto step = job_->Advance();
    if (!step) {
        End(step.Error() == ErrorCode::Cancelled ? ErrorCode::None : step.Error());
    } else if (job_->IsDone()) {
        End(ErrorCode::None);
    }

    return true;
}

void PlantExportRun::Finish() noexcept {
    if (!job_) {
        return;
    }

    Cancel();
    ErrorCode error = ErrorCode::None;
    while (!job_->IsDone()) {
        if (job_->NeedsWork()) {
            // 이미 취소해 계산하지 않고 바로 돌아온다.
            job_->Work();
        } else if (auto step = job_->Advance(); !step && step.Error() != ErrorCode::Cancelled) {
            error = step.Error();
        }
    }

    End(error);
}

usize PlantExportRun::CurrentItem() const noexcept {
    return job_ ? job_->CurrentItem() : items_.Size();
}

void PlantExportRun::MarkUnsavedGraphs() noexcept {
    editor::AssetEditing* const editing = assets_.ReimportEditing();
    if (!job_ || editing == nullptr) {
        return;
    }

    for (const AssetId id : job_->UnsavedGraphs()) {
        const EditorPackageInfo* const info = assets_.Packages().Find(id);
        if (info == nullptr) {
            continue;
        }

        editing->History().MarkPackages({&info->package, 1});
        editing->History().NoteUnrecorded();
    }
}

void PlantExportRun::End(ErrorCode error) noexcept {
    MarkUnsavedGraphs();
    // 남은 패키지를 닫는 동안에도 잠금이 있어야 한다.
    job_.Reset();
    scope_.End();
    isWaiting_ = false;
    error_ = error;
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
