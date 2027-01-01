#include "../IgnisAllocator.h"
#include "LightBakeRun.h"

#include <Ignis/LightBakePreviewObject.h>
#include <Ignis/LightBakeSession.h>

namespace rocks {

LightBakeSession::LightBakeSession() noexcept = default;

LightBakeSession::~LightBakeSession() = default;

Result<void> LightBakeSession::Start(World& world, const LightBakeRequest& request) noexcept {
    if (run_.Get() != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    outcome_ = LightBakeOutcome();
    hasFinished_ = true;
    auto run = UniquePtr<Run>::TryMake(detail::IgnisAllocator(), outcome_);
    if (!run) {
        outcome_.result = LightBakeResult::Blocked;
        outcome_.error = run.Error();
        return Result<void>::Failure(run.Error());
    }

    // 추출하는 동안 진행 창이 Cancel과 State를 부른다.
    run_ = Move(run.Value());
    auto started = run_->Start(world, request);
    if (!started) {
        started = run_->Fail(started.Error());
    }

    CloseIfFinished();
    return started;
}

Result<void> LightBakeSession::Update(World* world) noexcept {
    if (run_.Get() == nullptr) {
        return Result<void>::Success();
    }

    auto updated = run_->Update(world);
    if (!updated) {
        updated = run_->Fail(updated.Error());
    }

    CloseIfFinished();
    return updated;
}

bool LightBakeSession::NeedsLock() const noexcept {
    return run_.Get() != nullptr && run_->NeedsLock();
}

Result<void> LightBakeSession::SetLock(const AssetDatabaseLock& lock) noexcept {
    return run_.Get() != nullptr ? run_->SetLock(lock)
                                 : Result<void>::Failure(ErrorCode::InvalidArgument);
}

void LightBakeSession::Fail(ErrorCode error) noexcept {
    if (run_.Get() != nullptr) {
        // 오류는 보고에 있다.
        (void)run_->Fail(error);
        CloseIfFinished();
    }
}

void LightBakeSession::Cancel() noexcept {
    if (run_.Get() != nullptr) {
        run_->Cancel();
    }
}

bool LightBakeSession::IsCancelRequested() const noexcept {
    return run_.Get() != nullptr && run_->IsCancelRequested();
}

void LightBakeSession::SetPreviewHidden(bool isHidden) noexcept {
    if (run_.Get() != nullptr) {
        run_->SetPreviewHidden(isHidden);
    }
}

void LightBakeSession::SetPreviewBars(bool areShown) noexcept {
    if (run_.Get() != nullptr) {
        run_->SetPreviewBars(areShown);
    }
}

Span<const LightBakePreviewObject> LightBakeSession::PreviewObjects() const noexcept {
    const bake_preview::BakePreviewFeed* feed = run_.Get() != nullptr ? run_->Preview() : nullptr;
    return feed != nullptr ? feed->Objects() : Span<const LightBakePreviewObject>();
}

Result<void> LightBakeSession::SetPreviewPriority(Span<const LightBakeKey> objects) noexcept {
    bake_preview::BakePreviewFeed* feed = run_.Get() != nullptr ? run_->Preview() : nullptr;
    return feed != nullptr ? feed->SetPriority(objects) : Result<void>::Success();
}

LightBakePreviewStatus LightBakeSession::PreviewStatus() const noexcept {
    const bake_preview::BakePreviewFeed* feed = run_.Get() != nullptr ? run_->Preview() : nullptr;
    return feed != nullptr ? feed->Status() : LightBakePreviewStatus{};
}

void LightBakeSession::NoteEdited() noexcept {
    if (run_.Get() != nullptr) {
        run_->NoteEdited();
    }
}

void LightBakeSession::SetEditing(bool isEditing) noexcept {
    if (run_.Get() != nullptr) {
        run_->SetEditing(isEditing);
    }
}

Result<void> LightBakeSession::FlushEdits(World& world) noexcept {
    if (run_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto flushed = run_->FlushEdits(world);
    CloseIfFinished();
    return flushed;
}

void LightBakeSession::SetFollowingEdits(bool isFollowing) noexcept {
    if (run_.Get() != nullptr) {
        run_->SetFollowingEdits(isFollowing);
    }
}

LightBakeEditStatus LightBakeSession::EditStatus() const noexcept {
    return run_.Get() != nullptr ? run_->editStatus : LightBakeEditStatus{};
}

Span<const BakeDiagnostic> LightBakeSession::EditDiagnostics() const noexcept {
    return run_.Get() != nullptr ? run_->editDiagnostics.View() : Span<const BakeDiagnostic>();
}

LightBakeState LightBakeSession::State() const noexcept {
    if (run_.Get() != nullptr) {
        return run_->state;
    }

    return hasFinished_ ? LightBakeState::Finished : LightBakeState::Idle;
}

const LightBakeOutcome& LightBakeSession::Outcome() const noexcept {
    return outcome_;
}

void LightBakeSession::CloseIfFinished() noexcept {
    if (run_->state == LightBakeState::Finished) {
        run_.Reset();
    }
}

} // namespace rocks
