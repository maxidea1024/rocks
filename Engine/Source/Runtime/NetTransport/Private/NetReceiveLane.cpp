#include "NetReceiveLane.h"

#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <NetBase/NetTime.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

namespace rocks::net {
namespace {

// 조용한 소켓도 이만큼마다 다시 본다. 다 읽은 때가 이보다 뒤처지지 않는다.
constexpr uint32 LaneMaxWaitMs = 50;

} // namespace

NetReceiveLane::NetReceiveLane(Allocator& allocator) noexcept
    : allocator_(allocator), bytes_(allocator), lane_(allocator) {
}

NetReceiveLane::~NetReceiveLane() noexcept {
    Stop();
}

Result<void> NetReceiveLane::TryInitialize(const NetReceiveLaneDesc& desc) noexcept {
    if (slotCount_ != 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (desc.slotCount == 0 || desc.slotCount > NetReceiveLaneMaxSlots) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 count = 2; // 줄의 최소 용량이다
    while (count < desc.slotCount) {
        count *= 2;
    }

    if (auto ready = bytes_.TryResize(usize{count} * NetMaxDatagramBytes); !ready) {
        return ready;
    }

    if (auto ready = received_.Initialize(allocator_, count); !ready) {
        return ready;
    }

    if (auto ready = free_.Initialize(allocator_, count); !ready) {
        return ready;
    }

    if (auto ready = stats_.TryInitialize(NetStatScope::Lane); !ready) {
        return ready;
    }

    slotCount_ = count;
    isThreaded_ = desc.isThreaded;
    launch_ = desc.launch;
    launchContext_ = desc.launchContext;
    work_ = desc.work;
    workContext_ = desc.workContext;
    for (uint32 slot = 0; slot < count; ++slot) {
        ReturnSlot(slot);
    }

    return Result<void>::Success();
}

Result<void> NetReceiveLane::TryStart(NetSocket& socket) noexcept {
    if (slotCount_ == 0 || socket_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (isThreaded_) {
        DedicatedLaneConfig config;
        config.thread.name = "NetReceive";
        // worker가 코어를 다 쓰는 동안에도 도착 시각이 밀리지 않게 한다.
        config.thread.priority = platform::ThreadPriority::AboveNormal;
        config.launch = launch_;
        config.launchContext = launchContext_;
        if (auto started = lane_.Start(config); !started) {
            return started;
        }
    }

    socket_ = &socket;
    if (auto resumed = Resume(); !resumed) {
        Stop();
        return resumed;
    }

    return Result<void>::Success();
}

void NetReceiveLane::Pause() noexcept {
    if (!isRunning_) {
        return;
    }

    isRunning_ = false;
    if (!isThreaded_) {
        FillQueue();
        return;
    }

    isAsked_.Store<platform::MemoryOrder::Release>(true);
    socket_->Wake();
    slotsReturned_.Signal();
    if (!lane_.Flush()) {
        platform::Fatal("The receive lane could not be paused");
    }
}

Result<void> NetReceiveLane::Resume() noexcept {
    if (isRunning_ || socket_ == nullptr) {
        return Result<void>::Success();
    }

    isRunning_ = true;
    if (!isThreaded_ || Error() != ErrorCode::None) {
        return Result<void>::Success();
    }

    isAsked_.Store<platform::MemoryOrder::Release>(false);
    auto task = Function<void()>::TryCreate(allocator_, [this]() noexcept { ReadUntilAsked(); });
    auto posted = task ? lane_.Post(Move(task.Value())) : Result<void>::Failure(task.Error());
    if (!posted) {
        error_.Store<platform::MemoryOrder::Release>(posted.Error());
    }

    return posted;
}

void NetReceiveLane::Stop() noexcept {
    Pause();
    if (!lane_.Shutdown()) {
        platform::Fatal("A receive lane must be stopped on the thread that created it");
    }

    socket_ = nullptr;
}

void NetReceiveLane::Step() noexcept {
    if (!isThreaded_ && isRunning_ && Error() == ErrorCode::None) {
        FillQueue();
    }
}

void NetReceiveLane::ForgetError() noexcept {
    error_.Store<platform::MemoryOrder::Release>(ErrorCode::None);
}

void NetReceiveLane::ReturnSlot(uint32 slot) noexcept {
    if (!free_.TryPush(slot)) {
        platform::Fatal("A receive slot was returned twice");
    }
}

uint32 NetReceiveLane::MissingSlotCount() noexcept {
    // 돌아온 번호와 읽는 쪽이 든 번호를 모두 한 번씩 센다. 거듭 센 것은 다른 번호가 빈 것이다.
    uint32 found = 0;
    for (uint32 slot = 0; slot < slotCount_; ++slot) {
        bytes_[usize{slot} * NetMaxDatagramBytes] = 0;
    }

    const auto mark = [&](uint32 slot) noexcept {
        uint8& isSeen = bytes_[usize{slot} * NetMaxDatagramBytes];
        found += isSeen == 0 ? 1 : 0;
        isSeen = 1;
    };
    for (uint32 index = 0; index < heldCount_; ++index) {
        mark(held_[index]);
    }

    const usize count = free_.ApproximateSize();
    for (usize index = 0; index < count; ++index) {
        uint32 slot = 0;
        (void)free_.TryPop(slot);
        mark(slot);
        ReturnSlot(slot);
    }

    return slotCount_ - found;
}

NetReceiveLane::ReadOutcome NetReceiveLane::ReadBatch() noexcept {
    while (heldCount_ < BatchCount && free_.TryPop(held_[heldCount_])) {
        ++heldCount_;
    }

    // 찬 채로 거듭 깨도 한 번 멈춘 것이다.
    const bool wasFull = isFull_;
    isFull_ = heldCount_ == 0;
    if (isFull_) {
        stats_.Add(StatSocketRecvQueueFull, wasFull ? 0 : 1);
        return ReadOutcome::Full;
    }

    for (uint32 index = 0; index < heldCount_; ++index) {
        slots_[index].buffer = BufferOf(held_[index]);
    }

    const uint64 beginNs = socket_->NowNs();
    auto received = socket_->TryReceive(Span<NetReceiveSlot>(slots_, heldCount_), stats_);
    if (!received) {
        error_.Store<platform::MemoryOrder::Release>(received.Error());
        return ReadOutcome::Failed;
    }

    // 소켓은 자리끼리 buffer를 바꿀 수 있다. 번호는 buffer의 주소로 정한다.
    const auto slotOf = [this](const NetReceiveSlot& slot) noexcept {
        return static_cast<uint32>(static_cast<usize>(slot.buffer.Data() - bytes_.Data()) /
                                   NetMaxDatagramBytes);
    };
    const uint32 count = received.Value().count;
    for (const NetReceiveSlot& slot : Span<const NetReceiveSlot>(slots_, count)) {
        if (!received_.TryPush({.address = slot.address,
                                .receiveTimeNs = slot.receiveTimeNs,
                                .byteCount = slot.byteCount,
                                .slot = slotOf(slot)})) {
            platform::Fatal("The receive queue holds more datagrams than it has slots");
        }
    }

    for (uint32 index = count; index < heldCount_; ++index) {
        held_[index - count] = slotOf(slots_[index]);
    }

    heldCount_ -= count;
    if (received.Value().isDrained) {
        // 줄에 넣은 뒤에 적는다. 이 값을 본 쪽은 그 앞의 것도 줄에서 본다.
        readThroughNs_.Store<platform::MemoryOrder::Release>(beginNs);
    }

    return count != 0 ? ReadOutcome::Some : ReadOutcome::Empty;
}

void NetReceiveLane::ReadUntilAsked() noexcept {
    for (;;) {
        // 읽기 앞에 본다. 그래야 요청 앞에 와 있던 것을 읽은 뒤에 끝난다.
        const bool isAsked = isAsked_.Load<platform::MemoryOrder::Acquire>();
        uint32 timeoutMs = platform::InfiniteTimeout;
        const uint64 beginNs = platform::MonotonicNanoseconds();
        const bool isWorkDone = work_ == nullptr || RunWork(timeoutMs);
        const ReadOutcome outcome = isWorkDone ? ReadBatch() : ReadOutcome::Failed;
        stats_.Add(StatSocketLaneBusy, platform::MonotonicNanoseconds() - beginNs);
        if (outcome == ReadOutcome::Some) {
            continue;
        }

        if (isAsked || outcome == ReadOutcome::Failed) {
            return;
        }

        if (outcome == ReadOutcome::Full) {
            WaitForSlots(timeoutMs);
            continue;
        }

        if (auto waited = socket_->TryWaitReadable(math::Min(timeoutMs, LaneMaxWaitMs)); !waited) {
            error_.Store<platform::MemoryOrder::Release>(waited.Error());
            return;
        }
    }
}

bool NetReceiveLane::RunWork(uint32& timeoutMs) noexcept {
    auto next = work_(workContext_, stats_);
    if (!next) {
        error_.Store<platform::MemoryOrder::Release>(next.Error());
        return false;
    }

    // 먼저 깨서 다시 재지 않도록 올림한다.
    const uint64 waitMs = next.Value() / NetMsToNs(1) + (next.Value() % NetMsToNs(1) != 0 ? 1 : 0);
    timeoutMs = static_cast<uint32>(math::Min(waitMs, uint64{platform::InfiniteTimeout} - 1));
    return true;
}

void NetReceiveLane::WaitForSlots(uint32 timeoutMs) noexcept {
    // 내린 뒤에 다시 본다. 그 뒤에 돌아온 자리나 요청은 신호를 다시 올린다.
    slotsReturned_.Reset();
    if (free_.IsEmpty() && !isAsked_.Load<platform::MemoryOrder::Acquire>()) {
        (void)slotsReturned_.Wait(timeoutMs);
    }
}

void NetReceiveLane::FillQueue() noexcept {
    while (Error() == ErrorCode::None && ReadBatch() == ReadOutcome::Some) {
    }
}

} // namespace rocks::net
