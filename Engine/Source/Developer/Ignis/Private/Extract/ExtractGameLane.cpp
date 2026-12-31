#include "ExtractGameLane.h"

#include "../IgnisAllocator.h"
#include "../OpenPackages.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Progress/ProgressBindingSuspend.h>

namespace rocks::bake_extract {

namespace ExtractGameLane_cpp {

namespace {

// 일을 마친 추출 스레드가 깨어나 다음 일을 맡길 때까지 봐 주는 시간이다. 짧은 일이 수백 개여도 한
// 프레임에 하나씩 하지 않게 한다. 시간 제한이 있는 대기는 Windows에서 15 ms까지 늦게 깨므로 돌면서
// 기다린다.
constexpr uint64 NextWorkNanoseconds = 300'000;

} // namespace

} // namespace ExtractGameLane_cpp

ExtractGameLane::ExtractGameLane(World& world, EditorPackageSet& packages) noexcept
    : world_(world), packages_(packages), isDeferred_(false),
      now_(&platform::MonotonicNanoseconds) {
}

ExtractGameLane::ExtractGameLane(World& world, EditorPackageSet& packages, CancelSource stop,
                                 ClockFunction now) noexcept
    : world_(world), packages_(packages), isDeferred_(true), stop_(Move(stop)), now_(now) {
}

ExtractGameLane::~ExtractGameLane() {
    packages_.RemoveOutsideReadStop(readStop_);
}

Result<void> ExtractGameLane::Open() noexcept {
    auto added = packages_.AddOutsideReadStop(
        Delegate<void()>::CreateLambda([this]() noexcept { StopReading(); }));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    readStop_ = added.Value();
    return Result<void>::Success();
}

void ExtractGameLane::StopReading() noexcept {
    Close();
    platform::LockGuard lock(mutex_);
    while (readers_ != 0) {
        (void)changed_.Wait(mutex_);
    }
}

Result<void> ExtractGameLane::Read(const bake_bulk::BakeBulk& bulk, Array<uint8>& out) noexcept {
    {
        platform::LockGuard lock(mutex_);
        if (isClosed_) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        ++readers_;
    }

    auto read = bake_bulk::ReadBakeBulk(packages_.Files(), bulk, out);
    {
        platform::LockGuard lock(mutex_);
        --readers_;
    }

    changed_.NotifyAll();
    return read;
}

Result<void> ExtractGameLane::RunJob(Job& job) noexcept {
    if (!isDeferred_) {
        return RunHere(job);
    }

    platform::LockGuard lock(mutex_);
    if (isClosed_) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    ROCKS_ASSERT(job_ == nullptr);
    job_ = &job;
    hasWork_.Store<platform::MemoryOrder::Release>(true);
    while (!job.isDone && (!isClosed_ || isServing_)) {
        (void)changed_.Wait(mutex_);
    }

    job_ = nullptr;
    hasWork_.Store<platform::MemoryOrder::Release>(false);
    return isClosed_ ? Result<void>::Failure(ErrorCode::Cancelled) : Move(job.result);
}

Result<void> ExtractGameLane::RunHere(Job& job) noexcept {
    ROCKS_ASSERT(!isRunningHere_);
    isRunningHere_ = true;
    Result<void> result = Result<void>::Success();
    for (; result && job.next < job.count; ++job.next) {
        if (isClosed_) {
            result = Result<void>::Failure(ErrorCode::Cancelled);
            break;
        }

        ExtractGame game{world_, packages_};
        result = job.run(job.context, game, job.next);
    }

    isRunningHere_ = false;
    return result;
}

Result<void> ExtractGameLane::Serve(uint64 budgetNanoseconds) noexcept {
    if (!HasWork()) {
        return Result<void>::Success();
    }

    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = detail::ListOpenPackages(packages_, before); !listed) {
        Close();
        return listed;
    }

    // 부른 쪽의 진행 표시를 추출의 일이 움직이지 않게 한다.
    ProgressBindingSuspend suspend;
    const uint64 deadline = now_() + budgetNanoseconds;
    do {
        Job* job = Take();
        if (job == nullptr) {
            break;
        }

        RunItems(*job, deadline);
        Put(*job);
    } while (now_() < deadline && WaitForWork(deadline));

    const uint64 start = now_();
    auto closed = packages_.CloseTemporary(before.View());
    Record(ExtractJobKind::ClosePackages, now_() - start, 0);
    if (!closed) {
        Close();
    }

    return closed;
}

ExtractGameLane::Job* ExtractGameLane::Take() noexcept {
    platform::LockGuard lock(mutex_);
    if (isClosed_ || job_ == nullptr || job_->isDone) {
        return nullptr;
    }

    isServing_ = true;
    return job_;
}

void ExtractGameLane::RunItems(Job& job, uint64 deadline) noexcept {
    do {
        const uint64 start = now_();
        ExtractGame game{world_, packages_};
        job.result = job.run(job.context, game, job.next);
        ++job.next;
        Record(job.kind, now_() - start, game.openNanoseconds);
    } while (job.result && job.next < job.count && now_() < deadline && !IsClosed());
}

void ExtractGameLane::Put(Job& job) noexcept {
    {
        platform::LockGuard lock(mutex_);
        isServing_ = false;
        if (job.result && job.next < job.count && !isClosed_) {
            return;
        }

        job.isDone = true;
        // 추출 스레드가 깨기 전에 다시 집지 않게 한다.
        hasWork_.Store<platform::MemoryOrder::Release>(false);
    }

    changed_.NotifyAll();
}

bool ExtractGameLane::WaitForWork(uint64 deadline) const noexcept {
    const uint64 until = math::Min(deadline, now_() + ExtractGameLane_cpp::NextWorkNanoseconds);
    platform::SpinBackoff backoff;
    while (!HasWork()) {
        if (now_() >= until) {
            return false;
        }

        backoff.Pause();
    }

    return true;
}

void ExtractGameLane::Close() noexcept {
    {
        platform::LockGuard lock(mutex_);
        isClosed_ = true;
        stop_.Cancel();
    }

    changed_.NotifyAll();
}

bool ExtractGameLane::IsClosed() const noexcept {
    platform::LockGuard lock(mutex_);
    return isClosed_;
}

void ExtractGameLane::Record(ExtractJobKind kind, uint64 nanoseconds,
                             uint64 openNanoseconds) noexcept {
    if (nanoseconds > stats_.longestNanoseconds) {
        stats_ = {kind, nanoseconds, openNanoseconds};
    }
}

} // namespace rocks::bake_extract
