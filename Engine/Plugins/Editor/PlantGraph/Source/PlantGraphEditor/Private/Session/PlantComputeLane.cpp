// 식물 그래프를 계산하는 전용 스레드다(Docs/Design/Foliage 21.4절).
#include "PlantComputeLane.h"

#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/Clock.h>

namespace rocks::plant {

PlantComputeLane::PlantComputeLane(Allocator& allocator, WorkerScheduler* scheduler) noexcept
    : allocator_(allocator), scheduler_(scheduler), runner_(allocator) {
}

PlantComputeLane::~PlantComputeLane() noexcept {
    Stop();
}

Result<void> PlantComputeLane::Start(BeforeRun&& beforeRun) noexcept {
    if (isStarted_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    beforeRun_ = Move(beforeRun);
    {
        platform::LockGuard lock(mutex_);
        isStopping_ = false;
    }

    // 편집기의 UI와 렌더가 먼저다.
    platform::ThreadOptions options;
    options.name = "PlantGraph";
    options.priority = platform::ThreadPriority::BelowNormal;
    if (thread_.Start(&PlantComputeLane::Enter, this, options) != platform::ThreadStatus::Success) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    isStarted_ = true;
    return Result<void>::Success();
}

void PlantComputeLane::Stop() noexcept {
    if (!isStarted_) {
        return;
    }

    {
        platform::LockGuard lock(mutex_);
        isStopping_ = true;
        waiting_.Reset();
        task_ = {};
        runningCancel_.Cancel();
    }

    changed_.NotifyAll();
    const bool isJoined = thread_.Join() == platform::ThreadStatus::Success;
    ROCKS_ASSERT(isJoined);
    isStarted_ = false;
    platform::LockGuard lock(mutex_);
    done_.Reset();
    isLent_ = false;
}

Result<uint64> PlantComputeLane::Submit(UniquePtr<PlantGraphPlan>&& plan,
                                        Running running) noexcept {
    ROCKS_ASSERT(plan && !plan->Targets().IsEmpty());
    if (!isStarted_) {
        return Result<uint64>::Failure(ErrorCode::NotReady);
    }

    auto cancel = CancelSource::Create(allocator_);
    if (!cancel) {
        return Result<uint64>::Failure(cancel.Error());
    }

    // 바꿔 버리는 계획은 잠금 밖에서 부순다.
    UniquePtr<PlantGraphPlan> dropped;
    uint64 job = 0;
    {
        platform::LockGuard lock(mutex_);
        dropped = Move(waiting_);
        waiting_ = Move(plan);
        waitingCancel_ = Move(cancel.Value());
        job = ++lastJob_;
        if (running == Running::Cancel) {
            runningCancel_.Cancel();
        }
    }

    changed_.NotifyAll();
    return Result<uint64>::Success(job);
}

Result<void> PlantComputeLane::Lend(Task&& task) noexcept {
    ROCKS_ASSERT(task.IsBound());
    if (!isStarted_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    {
        platform::LockGuard lock(mutex_);
        if (isLent_) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        task_ = Move(task);
        isLent_ = true;
    }

    changed_.NotifyAll();
    return Result<void>::Success();
}

bool PlantComputeLane::IsLent() const noexcept {
    platform::LockGuard lock(mutex_);
    return isLent_;
}

bool PlantComputeLane::Recall() noexcept {
    Task dropped;
    platform::LockGuard lock(mutex_);
    if (!task_.IsBound()) {
        return false;
    }

    dropped = Move(task_);
    task_ = {};
    isLent_ = false;
    return true;
}

void PlantComputeLane::Cancel() noexcept {
    UniquePtr<PlantGraphPlan> dropped;
    platform::LockGuard lock(mutex_);
    dropped = Move(waiting_);
    runningCancel_.Cancel();
}

void PlantComputeLane::ForgetResults() noexcept {
    platform::LockGuard lock(mutex_);
    forgets_ = true;
}

UniquePtr<PlantComputeOutcome> PlantComputeLane::Take() noexcept {
    platform::LockGuard lock(mutex_);
    return Move(done_);
}

bool PlantComputeLane::IsBusy() const noexcept {
    platform::LockGuard lock(mutex_);
    return waiting_ || isRunning_;
}

void PlantComputeLane::Enter(void* self) noexcept {
    static_cast<PlantComputeLane*>(self)->Loop();
}

void PlantComputeLane::Loop() noexcept {
    while (true) {
        UniquePtr<PlantGraphPlan> plan;
        CancelToken cancel;
        uint64 job = 0;
        bool forgets = false;
        Task task;
        {
            platform::LockGuard lock(mutex_);
            while (!waiting_ && !task_.IsBound() && !isStopping_) {
                (void)changed_.Wait(mutex_);
            }

            if (isStopping_) {
                return;
            }

            forgets = forgets_;
            forgets_ = false;
            if (task_.IsBound()) {
                task = Move(task_);
                task_ = {};
            } else {
                plan = Move(waiting_);
                runningCancel_ = Move(waitingCancel_);
                cancel = runningCancel_.Token();
                job = lastJob_;
                isRunning_ = true;
            }
        }

        if (!task.IsBound() && beforeRun_.IsBound()) {
            beforeRun_.Execute(job);
        }

        if (forgets) {
            runner_.ClearCache();
        }

        if (task.IsBound()) {
            task.Execute(runner_);
            platform::LockGuard lock(mutex_);
            isLent_ = false;
            continue;
        }

        auto made = UniquePtr<PlantComputeOutcome>::TryMake(allocator_, allocator_);
        if (made) {
            made.Value()->job = job;
            Run(*plan, cancel, *made.Value());
        }

        plan.Reset();
        UniquePtr<PlantComputeOutcome> older;
        platform::LockGuard lock(mutex_);
        isRunning_ = false;
        if (made) {
            older = Move(done_);
            done_ = Move(made.Value());
        }
    }
}

void PlantComputeLane::Run(const PlantGraphPlan& plan, const CancelToken& cancel,
                           PlantComputeOutcome& out) noexcept {
    const uint64 start = platform::MonotonicNanoseconds();
    PlantGraphRunner::Output output(allocator_);
    auto ran = runner_.Run(plan, cancel, output, scheduler_);
    out.problems = Move(output.problems);
    out.computedSteps = output.computedSteps;
    if (ran) {
        out.value = Move(output.values[0]);
        ran = BuildPlantPreview(out.value, cancel, out.draft);
    }

    out.error = ran ? ErrorCode::None : ran.Error();
    out.seconds =
        static_cast<float>(static_cast<double>(platform::MonotonicNanoseconds() - start) * 1.0e-9);
}

} // namespace rocks::plant
