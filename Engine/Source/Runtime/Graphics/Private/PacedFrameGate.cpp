#include <Graphics/PacedFrameGate.h>

#include <Core/Assert.h>
#include <Platform/Clock.h>

namespace rocks::graphics {

PacedFrameTicket::~PacedFrameTicket() {
    if (gate_ != nullptr) {
        gate_->Return();
    }
}

PacedFrameTicket::PacedFrameTicket(PacedFrameTicket&& other) noexcept : gate_(other.Detach()) {
}

PacedFrameTicket& PacedFrameTicket::operator=(PacedFrameTicket&& other) noexcept {
    if (this != &other) {
        if (gate_ != nullptr) {
            gate_->Return();
        }

        gate_ = other.Detach();
    }

    return *this;
}

PacedFrameGate* PacedFrameTicket::Detach() noexcept {
    PacedFrameGate* gate = gate_;
    gate_ = nullptr;
    return gate;
}

PacedFrameGate::~PacedFrameGate() {
    ROCKS_ASSERT(Outstanding() == 0);
}

bool PacedFrameGate::Wait(uint32 timeoutMs) noexcept {
    const uint64 deadline = platform::MonotonicMilliseconds() + timeoutMs;
    platform::LockGuard lock(mutex_);
    while (outstanding_ > AllowedFrames) {
        uint32 remaining = timeoutMs;
        if (timeoutMs != platform::InfiniteTimeout) {
            const uint64 now = platform::MonotonicMilliseconds();
            if (now >= deadline) {
                return false;
            }

            remaining = static_cast<uint32>(deadline - now);
        }

        (void)returned_.Wait(mutex_, remaining);
    }

    return true;
}

PacedFrameTicket PacedFrameGate::Begin() noexcept {
    platform::LockGuard lock(mutex_);
    ++outstanding_;
    return PacedFrameTicket(*this);
}

void PacedFrameGate::Return() noexcept {
    // 잠금을 쥔 채 깨운다. 깨어난 쪽이 곧바로 이 객체를 부숴도 조건 변수를 더 만지지 않는다.
    platform::LockGuard lock(mutex_);
    ROCKS_ASSERT(outstanding_ > 0);
    --outstanding_;
    returned_.NotifyAll();
}

uint32 PacedFrameGate::Outstanding() const noexcept {
    platform::LockGuard lock(mutex_);
    return outstanding_;
}

} // namespace rocks::graphics
