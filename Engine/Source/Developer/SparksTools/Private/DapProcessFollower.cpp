#include "DapProcessFollower.h"

#include <Core/Move.h>
#include <Platform/Clock.h>

namespace rocks::sparks::tools::detail {

namespace {

// 목록을 보는 사이다.
constexpr uint32 LookMilliseconds = 1'000;

} // namespace

DapProcessFollower::~DapProcessFollower() noexcept {
    stop_.Signal();
    if (thread_.IsJoinable()) {
        static_cast<void>(thread_.Join());
    }
}

Result<void> DapProcessFollower::Start(uint32 own) noexcept {
    if (auto added = followed_.AddOwn(own); !added) {
        return added;
    }

    platform::ThreadOptions options;
    options.name = "SparksDapFollow";
    return thread_.Start(&Run, this, options) == platform::ThreadStatus::Success
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> DapProcessFollower::Take(Array<DapFollowStep>& steps) noexcept {
    steps.Clear();
    platform::LockGuard lock(mutex_);
    for (DapFollowStep& step : steps_) {
        if (auto pushed = steps.TryPushBack(Move(step)); !pushed) {
            return pushed;
        }
    }

    steps_.Clear();
    if (failed_) {
        failed_ = false;
        return Result<void>::Failure(failure_);
    }

    return Result<void>::Success();
}

void DapProcessFollower::Run(void* context) noexcept {
    DapProcessFollower& self = *static_cast<DapProcessFollower*>(context);
    do {
        if (auto looked = self.Look(); !looked) {
            {
                platform::LockGuard lock(self.mutex_);
                self.failed_ = true;
                self.failure_ = looked.Error();
            }

            self.notify_(self.context_);
            return;
        }
    } while (self.stop_.Wait(LookMilliseconds) == platform::WaitResult::TimedOut);
}

Result<void> DapProcessFollower::Look() noexcept {
    Array<DebugProcess> list(allocator_);
    if (auto listed = processes_.List(list); !listed) {
        return listed;
    }

    Array<DapFollowStep> found(allocator_);
    if (auto looked = followed_.Look(list, platform::MonotonicNanoseconds(), found); !looked) {
        return looked;
    }

    if (found.IsEmpty()) {
        return Result<void>::Success();
    }

    {
        platform::LockGuard lock(mutex_);
        for (DapFollowStep& step : found) {
            if (auto pushed = steps_.TryPushBack(Move(step)); !pushed) {
                return pushed;
            }
        }
    }

    notify_(context_);
    return Result<void>::Success();
}

} // namespace rocks::sparks::tools::detail
