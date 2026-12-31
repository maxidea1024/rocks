#include <NetSocket/NetSocket.h>

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>

#include "NetHeldPacket.h"
#include "NetSocketBackend.h"

namespace rocks::net {
namespace {

constexpr uint64 WaitNanosecondsPerMillisecond = 1'000'000;

#if ROCKS_WITH_NET_SIMULATION
// 시뮬레이터가 모두 삼킨 묶음을 이어서 읽는 횟수다. 쏟아지는 것을 모두 버리는 동안에도 부른
// 쪽으로 돌아간다. 남은 것은 다음 대기가 바로 알린다.
constexpr uint32 MaxSwallowedBatches = 64;
#endif

} // namespace

struct NetSocket::State {
    UniquePtr<NetSocketBackend> backend;
    // Wake가 불렸는지다. 송신 스레드가 시뮬레이터 때문에 깨운 것과 가른다.
    platform::Atomic<bool> wakeRequested{false};
#if ROCKS_WITH_NET_SIMULATION
    NetConditionSimulator simulator;
    // 때가 된 패킷을 빼서 보내는 동안 쥔다. 두 스레드가 내보내는 순서를 섞지 않게 한다.
    platform::Mutex releaseMutex;
    // 때가 된 송신 패킷이 있으나 송신 버퍼가 차 있다. 대기가 쉬지 않고 돌지 않게 한다.
    platform::Atomic<bool> releaseBlocked{false};

    // 때가 된 송신 패킷을 내보낸다.
    Result<void> ReleaseOutgoing(NetStatBlock& stats) noexcept {
        using Flow = NetConditionSimulator::Flow;
        platform::LockGuard guard(releaseMutex);
        releaseBlocked.Store<platform::MemoryOrder::Relaxed>(false);
        while (NetHeldPacket* packet = simulator.TakeDue(Flow::Outgoing, backend->NowNs())) {
            const NetSendDatagram datagram{packet->address, packet->bytes.View()};
            auto sent = backend->Send(Span<const NetSendDatagram>(&datagram, 1), stats);
            if (sent && sent.Value() == 0) {
                simulator.PutBack(Flow::Outgoing, *packet);
                releaseBlocked.Store<platform::MemoryOrder::Relaxed>(true);
                break;
            }

            simulator.Recycle(*packet);
            if (!sent) {
                return Result<void>::Failure(sent.Error());
            }
        }

        return Result<void>::Success();
    }

    // 때가 된 수신 패킷으로 slots를 채운다.
    uint32 ReleaseIncoming(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept {
        using Flow = NetConditionSimulator::Flow;
        uint32 count = 0;
        while (count < slots.Size()) {
            NetHeldPacket* packet = simulator.TakeDue(Flow::Incoming, backend->NowNs());
            if (packet == nullptr) {
                break;
            }

            NetReceiveSlot& slot = slots[count];
            const usize size = packet->bytes.Size();
            if (size > slot.buffer.Size()) {
                stats.Add(StatSocketRecvTruncated);
            } else {
                platform::MemoryCopy(slot.buffer.Data(), packet->bytes.Data(), size);
                slot.address = packet->address;
                slot.byteCount = static_cast<uint32>(size);
                slot.receiveTimeNs = packet->dueNs;
                ++count;
            }

            simulator.Recycle(*packet);
        }

        return count;
    }

    Result<NetReceived> ReceiveSimulated(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept {
        for (uint32 batch = 0; batch < MaxSwallowedBatches; ++batch) {
            if (const uint32 released = ReleaseIncoming(slots, stats); released != 0) {
                return Result<NetReceived>::Success({.count = released});
            }

            auto received = backend->Receive(slots, stats);
            if (!received || received.Value().count == 0) {
                return received;
            }

            for (const NetReceiveSlot& slot : slots.Left(received.Value().count)) {
                simulator.Submit(NetConditionSimulator::Flow::Incoming, slot.address,
                                 slot.buffer.Left(slot.byteCount), slot.receiveTimeNs, stats);
            }
        }

        return Result<NetReceived>::Success({.count = ReleaseIncoming(slots, stats)});
    }
#endif
};

NetSocket::NetSocket(UniquePtr<State> state) noexcept : state_(Move(state)) {
}

NetSocket::NetSocket(NetSocket&& other) noexcept = default;
NetSocket& NetSocket::operator=(NetSocket&& other) noexcept = default;
NetSocket::~NetSocket() noexcept = default;

Result<NetSocket> NetSocket::TryOpen(const NetSocketDesc& desc) noexcept {
    const bool memory = desc.memoryNetwork != nullptr;
    if (desc.bindAddress.IsValid() && (memory || !desc.bindAddress.IsIp())) {
        return Result<NetSocket>::Failure(ErrorCode::InvalidArgument);
    }

    auto state = UniquePtr<State>::TryMake(NetAllocator());
    if (!state) {
        return Result<NetSocket>::Failure(state.Error());
    }

#if ROCKS_WITH_NET_SIMULATION
    if (auto ready = state.Value()->simulator.TryInitialize(); !ready) {
        return Result<NetSocket>::Failure(ready.Error());
    }
#endif

    auto backend =
        memory ? TryOpenMemorySocket(*desc.memoryNetwork, desc.port) : TryOpenUdpSocket(desc);
    if (!backend) {
        return Result<NetSocket>::Failure(backend.Error());
    }

    state.Value()->backend = Move(backend.Value());
    return Result<NetSocket>::Success(NetSocket(Move(state.Value())));
}

Result<NetReceived> NetSocket::TryReceive(Span<NetReceiveSlot> slots,
                                          NetStatBlock& stats) noexcept {
#if ROCKS_WITH_NET_SIMULATION
    const bool isSimulated = state_->simulator.IsActive();
    if (isSimulated) {
        if (auto released = state_->ReleaseOutgoing(stats); !released) {
            return Result<NetReceived>::Failure(released.Error());
        }
    }
#endif

    if (slots.IsEmpty()) {
        return Result<NetReceived>::Success({});
    }

#if ROCKS_WITH_NET_SIMULATION
    if (isSimulated) {
        return state_->ReceiveSimulated(slots, stats);
    }
#endif

    return state_->backend->Receive(slots, stats);
}

Result<uint32> NetSocket::TrySend(Span<const NetSendDatagram> datagrams,
                                  NetStatBlock& stats) noexcept {
#if ROCKS_WITH_NET_SIMULATION
    if (state_->simulator.IsActive()) {
        const uint64 nowNs = state_->backend->NowNs();
        for (const NetSendDatagram& datagram : datagrams) {
            state_->simulator.Submit(NetConditionSimulator::Flow::Outgoing, datagram.address,
                                     datagram.bytes, nowNs, stats);
        }

        if (auto released = state_->ReleaseOutgoing(stats); !released) {
            return Result<uint32>::Failure(released.Error());
        }

        if (state_->simulator.HeldCount() != 0) {
            // 기다리는 스레드가 새로 붙잡은 패킷의 시각에 맞춰 깨도록 다시 재게 한다.
            state_->backend->Wake();
        }

        return Result<uint32>::Success(static_cast<uint32>(datagrams.Size()));
    }
#endif

    return state_->backend->Send(datagrams, stats);
}

Result<NetWaitOutcome> NetSocket::TryWaitReadable(uint32 timeoutMs) noexcept {
    using Waited = Result<NetWaitOutcome>;
    const uint64 startNs = platform::MonotonicNanoseconds();
    while (true) {
        // 남은 시간은 실제 시각으로 잰다. 메모리 소켓도 스레드가 멈춰 있는 시간은 실제 시간이다.
        uint32 remainingMs = timeoutMs;
        if (timeoutMs != 0 && timeoutMs != platform::InfiniteTimeout) {
            const uint64 elapsedMs =
                (platform::MonotonicNanoseconds() - startNs) / WaitNanosecondsPerMillisecond;
            remainingMs = elapsedMs < timeoutMs ? timeoutMs - static_cast<uint32>(elapsedMs) : 0;
        }

        // 시뮬레이터의 다음 시각에 맞춰 호출자의 시간보다 먼저 깨는지다.
        bool shortened = false;
#if ROCKS_WITH_NET_SIMULATION
        if (state_->simulator.IsActive()) {
            const uint64 dueNs = state_->simulator.NextDueNs();
            const uint64 nowNs = state_->backend->NowNs();
            const bool blocked = state_->releaseBlocked.Load<platform::MemoryOrder::Relaxed>();
            if (dueNs <= nowNs && !blocked) {
                return Waited::Success(NetWaitOutcome::Readable);
            }

            // 먼저 깨서 다시 재지 않도록 올림한다.
            const uint64 dueMs =
                dueNs <= nowNs ? 1 : (dueNs - nowNs - 1) / WaitNanosecondsPerMillisecond + 1;
            if (dueMs < remainingMs) {
                remainingMs = static_cast<uint32>(dueMs);
                shortened = true;
            }
        }
#endif

        auto waited = state_->backend->Wait(remainingMs);
        if (!waited) {
            return waited;
        }

        if (waited.Value() == NetWaitOutcome::Woken &&
            !state_->wakeRequested.Exchange<platform::MemoryOrder::AcquireRelease>(false)) {
            continue; // 송신 스레드가 다시 재라고 깨웠다.
        }

#if ROCKS_WITH_NET_SIMULATION
        if (waited.Value() == NetWaitOutcome::TimedOut && state_->simulator.IsActive() &&
            state_->simulator.NextDueNs() <= state_->backend->NowNs()) {
            return Waited::Success(NetWaitOutcome::Readable);
        }
#endif

        if (waited.Value() == NetWaitOutcome::TimedOut && shortened) {
            continue; // 송신 스레드가 먼저 내보냈거나 시각이 미뤄졌다. 호출자의 시간은 남았다.
        }

        return waited;
    }
}

void NetSocket::Wake() noexcept {
    state_->wakeRequested.Store<platform::MemoryOrder::Release>(true);
    state_->backend->Wake();
}

Result<void> NetSocket::TryRebind() noexcept {
    return state_->backend->Rebind();
}

NetAddress NetSocket::LocalAddress() const noexcept {
    return state_->backend->LocalAddress();
}

uint64 NetSocket::NowNs() const noexcept {
    return state_->backend->NowNs();
}

NetConditionSimulator* NetSocket::Simulator() noexcept {
#if ROCKS_WITH_NET_SIMULATION
    return &state_->simulator;
#else
    return nullptr;
#endif
}

} // namespace rocks::net
