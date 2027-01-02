// 편집기 창 하나가 보는 노드를 계산한다(Docs/Design/Foliage 21.4절).
#include "PlantGraphSession.h"

#include <Core/Move.h>

namespace rocks::plant {

namespace {

// 메시를 불러오기만 하면 되는지다.
bool IsOnlyLoading(Span<const PlantGraphProblem> problems) noexcept {
    for (const PlantGraphProblem& problem : problems) {
        if (problem.kind != PlantGraphProblemKind::MeshLoading && !problem.IsWarning()) {
            return false;
        }
    }

    return !problems.IsEmpty();
}

} // namespace

Result<void> PlantGraphSession::Start(MakePlan&& makePlan,
                                      PlantComputeLane::BeforeRun&& beforeRun) noexcept {
    if (auto started = lane_.Start(Move(beforeRun)); !started) {
        return started;
    }

    makePlan_ = Move(makePlan);
    isStarted_ = true;
    Invalidate(Change::Settled);
    return Result<void>::Success();
}

void PlantGraphSession::Stop() noexcept {
    lane_.Stop();
    isStarted_ = false;
    isDirty_ = false;
}

void PlantGraphSession::Invalidate(Change change) noexcept {
    isDirty_ = isStarted_;
    isSettled_ |= change == Change::Settled;
}

void PlantGraphSession::Regenerate() noexcept {
    lane_.ForgetResults();
    requested_.Reset();
    Invalidate(Change::Settled);
}

void PlantGraphSession::Interrupt() noexcept {
    if (!isDirty_ && state_ != PlantSessionState::Computing &&
        state_ != PlantSessionState::Loading) {
        return;
    }

    lane_.Cancel();
    requested_.Reset();
    job_ = 0;
    isDirty_ = false;
    isSettled_ = false;
    state_ = PlantSessionState::Stopped;
}

bool PlantGraphSession::NeedsUpdate() const noexcept {
    return isStarted_ && (isDirty_ || state_ == PlantSessionState::Computing ||
                          state_ == PlantSessionState::Loading);
}

bool PlantGraphSession::Update() noexcept {
    if (!isStarted_) {
        return false;
    }

    const bool isChanged = Receive();
    // 끄는 동안에는 도는 계산을 먼저 마친다.
    const bool waits = !isSettled_ && state_ == PlantSessionState::Computing;
    if ((isDirty_ && !waits) || state_ == PlantSessionState::Loading) {
        Plan();
    }

    return isChanged;
}

bool PlantGraphSession::Receive() noexcept {
    UniquePtr<PlantComputeOutcome> outcome = lane_.Take();
    if (!outcome || outcome->job != job_) {
        // 결과 없이 끝났다면 결과를 담을 메모리가 없었다.
        if (!outcome && state_ == PlantSessionState::Computing && !lane_.IsBusy()) {
            outcome = lane_.Take();
            if (!outcome) {
                Fail(ErrorCode::OutOfMemory);
                return false;
            }
        }

        if (!outcome || outcome->job != job_) {
            return false;
        }
    }

    ++problemRevision_;
    if (outcome->error == ErrorCode::None) {
        problems_.Clear();
        (void)problems_.TryAppend(outcome->problems.View());
        shown_ = Move(outcome);
        state_ = PlantSessionState::Current;
        return true;
    }

    const bool isExplained = !outcome->problems.IsEmpty() && !outcome->problems.Last().IsWarning();
    problems_ = Move(outcome->problems);
    if (isExplained) {
        error_ = ErrorCode::None;
        state_ = PlantSessionState::Failed;
    } else {
        Fail(outcome->error);
    }

    return false;
}

void PlantGraphSession::Fail(ErrorCode error) noexcept {
    error_ = error;
    ++problemRevision_;
    requested_.Reset();
    state_ = PlantSessionState::Failed;
}

void PlantGraphSession::Plan() noexcept {
    const auto running =
        isSettled_ ? PlantComputeLane::Running::Cancel : PlantComputeLane::Running::Finish;
    isDirty_ = false;
    isSettled_ = false;
    error_ = ErrorCode::None;
    auto plan = UniquePtr<PlantGraphPlan>::TryMake(allocator_, allocator_);
    if (!plan) {
        Fail(plan.Error());
        return;
    }

    Array<PlantGraphProblem> problems(allocator_);
    auto made = makePlan_.Execute(*plan.Value(), problems);
    if (made && !plan.Value()->Targets().IsEmpty()) {
        const ContentHash& wanted = plan.Value()->Steps()[plan.Value()->Targets()[0]].fingerprint;
        if (requested_.HasValue() && requested_.Value() == wanted &&
            state_ != PlantSessionState::Loading) {
            // 도는 중이거나 보이거나 이미 실패한 것과 같다.
            return;
        }

        const ContentHash fingerprint = wanted;
        auto job = lane_.Submit(Move(plan.Value()), running);
        if (!job) {
            Fail(job.Error());
            return;
        }

        job_ = job.Value();
        requested_ = fingerprint;
        state_ = PlantSessionState::Computing;
        return;
    }

    // 지금 문서의 것이 아닌 계산은 필요 없다.
    lane_.Cancel();
    job_ = 0;
    requested_.Reset();
    problems_ = Move(problems);
    ++problemRevision_;
    if (made) {
        shown_.Reset();
        state_ = PlantSessionState::Empty;
    } else if (IsOnlyLoading(problems_.View())) {
        state_ = PlantSessionState::Loading;
    } else if (problems_.IsEmpty()) {
        Fail(made.Error());
    } else {
        state_ = PlantSessionState::Failed;
    }
}

} // namespace rocks::plant
