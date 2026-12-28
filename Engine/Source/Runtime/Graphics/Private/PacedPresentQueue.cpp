#include <Graphics/PacedPresentQueue.h>

#include <Core/Assert.h>
#include <Platform/Clock.h>

namespace rocks::graphics {

bool PacedPresentQueue::AnyPair(PairState state, uint32& index) const noexcept {
    for (uint32 pair = 0; pair < PairCount; ++pair) {
        if (pairs_[pair].state == state) {
            index = pair;
            return true;
        }
    }

    return false;
}

ErrorCode PacedPresentQueue::TakeErrorLocked() noexcept {
    const ErrorCode error = error_;
    if (error != ErrorCode::Destroyed) {
        error_ = ErrorCode::None;
    }

    return error;
}

ErrorCode PacedPresentQueue::TakeError() noexcept {
    platform::LockGuard lock(mutex_);
    return TakeErrorLocked();
}

Result<uint32> PacedPresentQueue::Acquire(uint32 timeoutMs) noexcept {
    const uint64 deadline = platform::MonotonicMilliseconds() + timeoutMs;
    platform::LockGuard lock(mutex_);
    uint32 pair = 0;
    if (AnyPair(PairState::Acquired, pair)) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    // 둘 다 표시 쪽에 있으면 Complete나 Stop이 깨울 때까지 기다린다.
    while (error_ == ErrorCode::None && !stopping_ && !AnyPair(PairState::Free, pair)) {
        uint32 remaining = timeoutMs;
        if (timeoutMs != platform::InfiniteTimeout) {
            const uint64 now = platform::MonotonicMilliseconds();
            if (now >= deadline) {
                break;
            }

            remaining = static_cast<uint32>(deadline - now);
        }

        (void)returned_.Wait(mutex_, remaining);
    }

    if (const ErrorCode error = TakeErrorLocked(); error != ErrorCode::None) {
        return Result<uint32>::Failure(error);
    }

    if (stopping_) {
        return Result<uint32>::Failure(ErrorCode::ShuttingDown);
    }

    if (!AnyPair(PairState::Free, pair)) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    const uint32 other = (lastAcquired_ + 1) % PairCount;
    if (pairs_[other].state == PairState::Free) {
        pair = other;
    }

    lastAcquired_ = pair;
    pairs_[pair].state = PairState::Acquired;
    return Result<uint32>::Success(pair);
}

Result<void> PacedPresentQueue::Submit(const Submission& submission) noexcept {
    {
        platform::LockGuard lock(mutex_);
        if (submission.pair >= PairCount || pairs_[submission.pair].state != PairState::Acquired) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        pairs_[submission.pair].state = PairState::Queued;
        ROCKS_ASSERT(queuedCount_ < PairCount);
        queued_[queuedCount_++] = submission;
    }

    submitted_.NotifyOne();
    return Result<void>::Success();
}

Result<void> PacedPresentQueue::Release() noexcept {
    platform::LockGuard lock(mutex_);
    uint32 pair = 0;
    if (!AnyPair(PairState::Acquired, pair)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pairs_[pair].state = PairState::Free;
    return Result<void>::Success();
}

bool PacedPresentQueue::IsAcquired(uint32& index) const noexcept {
    platform::LockGuard lock(mutex_);
    return AnyPair(PairState::Acquired, index);
}

void PacedPresentQueue::WaitIdle() noexcept {
    platform::LockGuard lock(mutex_);
    uint32 pair = 0;
    while (AnyPair(PairState::Queued, pair) || AnyPair(PairState::Presenting, pair)) {
        (void)returned_.Wait(mutex_);
    }
}

void PacedPresentQueue::Stop() noexcept {
    {
        platform::LockGuard lock(mutex_);
        stopping_ = true;
    }

    submitted_.NotifyAll();
    returned_.NotifyAll();
}

bool PacedPresentQueue::Take(Submission& submission) noexcept {
    platform::LockGuard lock(mutex_);
    while (queuedCount_ == 0) {
        if (stopping_) {
            return false;
        }

        (void)submitted_.Wait(mutex_);
    }

    submission = queued_[0];
    --queuedCount_;
    for (uint32 index = 0; index < queuedCount_; ++index) {
        queued_[index] = queued_[index + 1];
    }

    pairs_[submission.pair].state = PairState::Presenting;
    return true;
}

void PacedPresentQueue::Complete() noexcept {
    {
        platform::LockGuard lock(mutex_);
        uint32 pair = 0;
        if (AnyPair(PairState::Presenting, pair)) {
            pairs_[pair].state = PairState::Free;
        }
    }

    returned_.NotifyAll();
}

void PacedPresentQueue::Fail(ErrorCode error) noexcept {
    platform::LockGuard lock(mutex_);
    if (error_ == ErrorCode::None || error == ErrorCode::Destroyed) {
        error_ = error;
    }
}

} // namespace rocks::graphics
