#include <ShaderCompiler/ShaderWorkerQueue.h>

#include <ShaderCompiler/ShaderWorkerChannel.h>
#include <ShaderCompiler/ShaderWorkerCompletions.h>

// 워커 채널의 공유 큐(Docs/Design/ShaderSystem 16.7절 SSD108)다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks::shader {

ShaderWorkerQueue::ShaderWorkerQueue(Allocator& allocator) noexcept : seats_(allocator) {
}

Result<uint32> ShaderWorkerQueue::Join() noexcept {
    platform::LockGuard lock(mutex_);
    if (!seats_.TryPushBack(Seat{})) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(static_cast<uint32>(seats_.Size() - 1));
}

void ShaderWorkerQueue::Stop(uint32 seat) noexcept {
    platform::LockGuard lock(mutex_);
    seats_[seat].isStopping = true;
    seats_[seat].isIdle = false;
    changed_.NotifyAll();
}

void ShaderWorkerQueue::Post(Span<ShaderWorkerTicket* const> tickets) noexcept {
    platform::LockGuard lock(mutex_);
    const bool isOpen = HasLiveSeat();
    usize seat = 0;
    for (ShaderWorkerTicket* ticket : tickets) {
        ticket->next = nullptr;
        if (!isOpen) {
            ticket->out->outcome = ShaderWorkerBatchOutcome::ShutDown;
            ShaderWorkerCompletions::Finish(*ticket);
            continue;
        }

        while (seat < seats_.Size() && !seats_[seat].isIdle) {
            ++seat;
        }

        if (seat < seats_.Size()) {
            seats_[seat].assigned = ticket;
            seats_[seat].isIdle = false;
        } else if (last_ != nullptr) {
            last_->next = ticket;
            last_ = ticket;
        } else {
            first_ = ticket;
            last_ = ticket;
        }
    }

    changed_.NotifyAll();
}

ShaderWorkerTicket* ShaderWorkerQueue::Next(uint32 seat, ShaderWorkerTicket* finished) noexcept {
    platform::LockGuard lock(mutex_);
    ShaderWorkerTicket* next = Take(seats_[seat]);
    seats_[seat].isIdle = next == nullptr && !seats_[seat].isStopping;
    if (finished != nullptr) {
        // 기다리던 쪽이 곧 묶음을 없앨 수 있으므로 이 뒤에는 finished를 보지 않는다.
        ShaderWorkerCompletions::Finish(*finished);
    }

    // Post와 Stop이 빈 상태를 끝낸다. 자리 목록은 기다리는 동안 자랄 수 있어 번호로 다시 읽는다.
    while (seats_[seat].isIdle) {
        (void)changed_.Wait(mutex_);
    }

    return next != nullptr ? next : Take(seats_[seat]);
}

bool ShaderWorkerQueue::HasLiveSeat() const noexcept {
    for (const Seat& seat : seats_) {
        if (!seat.isStopping) {
            return true;
        }
    }

    return false;
}

// 자리가 지금 돌 묶음이다. 자기에게 바로 온 묶음이 먼저다.
ShaderWorkerTicket* ShaderWorkerQueue::Take(Seat& seat) noexcept {
    ShaderWorkerTicket* ticket = seat.assigned;
    if (ticket != nullptr) {
        seat.assigned = nullptr;
    } else if (first_ != nullptr && (!seat.isStopping || !HasLiveSeat())) {
        ticket = first_;
        first_ = ticket->next;
        if (first_ == nullptr) {
            last_ = nullptr;
        }

        ticket->next = nullptr;
    }

    return ticket;
}

} // namespace rocks::shader
