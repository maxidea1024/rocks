#include "NetLaneKeepAlive.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetTime.h>
#include <NetTransport/NetConnection.h>
#include <NetTransport/NetTransportStats.h>

#include "NetSendBacklog.h"

namespace rocks::net {
namespace {

// 두 스레드가 읽은 시각이라 앞선 것이 더 클 수 있다.
constexpr uint64 ElapsedSince(uint64 fromNs, uint64 nowNs) noexcept {
    return nowNs > fromNs ? nowNs - fromNs : 0;
}

} // namespace

NetLaneKeepAlive::NetLaneKeepAlive() noexcept : kept_(NetAllocator()) {
}

Result<void> NetLaneKeepAlive::TryInitialize(const NetLaneKeepAliveDesc& desc) noexcept {
    if (auto ready = kept_.TryReserve(desc.maxConnections); !ready) {
        return ready;
    }

    desc_ = desc;
    intervalNs_ = NetMsToNs(desc.intervalMs);
    const uint64 nowNs = desc.socket->NowNs();
    NoteSent(nowNs);
    NoteActive(nowNs);
    return Result<void>::Success();
}

NetLaneKeepAliveReport NetLaneKeepAlive::Rewrite(Span<UniquePtr<NetConnection>> connections,
                                                 uint64 nowNs) noexcept {
    NetLaneKeepAliveReport report;
    report.stallNs = ElapsedSince(sentNs_.Load<platform::MemoryOrder::Relaxed>(), nowNs);
    for (const Kept& kept : kept_) {
        const uint32 count = kept.connection->CollectLanePings(nowNs, report.stallNs);
        report.pingCount += count;
        report.connectionCount += count != 0 ? 1 : 0;
    }

    kept_.Clear();
    for (UniquePtr<NetConnection>& connection : connections) {
        connection->isKept_ =
            connection->accepted_ && connection->state_ == NetConnectionState::Open;
        if (connection->isKept_) {
            [[maybe_unused]] const bool added =
                static_cast<bool>(kept_.TryPushBack({.connection = connection.Get(),
                                                     .address = connection->remote_,
                                                     .remoteIndex = connection->remoteIndex_}));
            ROCKS_ASSERT(added); // 최대 연결 수만큼 미리 잡았다
        }
    }

    return report;
}

Result<uint64> NetLaneKeepAlive::Run(NetStatBlock& stats) noexcept {
    using Next = Result<uint64>;
    const uint64 nowNs = desc_.socket->NowNs();
    const uint64 sentNs = sentNs_.Load<platform::MemoryOrder::Acquire>();
    const uint64 passedNs = ElapsedSince(math::Max(sentNs, triedNs_), nowNs);
    if (passedNs < intervalNs_) {
        return Next::Success(intervalNs_ - passedNs);
    }

    // 보내지 못해도 시도다. 그래야 헛돌지 않는다.
    triedNs_ = nowNs;
    const uint64 stalledNs = ElapsedSince(activeNs_.Load<platform::MemoryOrder::Acquire>(), nowNs);
    if (stalledNs >= NetMsToNs(desc_.limitMs) || !desc_.gate->TryLock()) {
        return Next::Success(intervalNs_);
    }

    // 잡는 사이에 게임 스레드가 보냈을 수 있다.
    const uint64 sentAgainNs = sentNs_.Load<platform::MemoryOrder::Relaxed>();
    const bool isDue = ElapsedSince(sentAgainNs, desc_.socket->NowNs()) >= intervalNs_;
    auto sent = isDue ? SendPings(stats) : Result<void>::Success();
    desc_.gate->Unlock();
    return sent ? Next::Success(intervalNs_) : Next::Failure(sent.Error());
}

Result<void> NetLaneKeepAlive::SendPings(NetStatBlock& stats) noexcept {
    // 번호가 앞선 것보다 Ping이 먼저 닿으면 앞선 것이 늦은 패킷으로 버려진다.
    if (auto flushed = desc_.backlog->TrySend(*desc_.socket, stats); !flushed) {
        return Result<void>::Failure(flushed.Error());
    }

    usize next = 0;
    while (desc_.backlog->IsEmpty() && next < kept_.Size()) {
        uint32 count = 0;
        for (; count < BatchCount && next < kept_.Size(); ++next) {
            const Kept& kept = kept_[next];
            const Span<uint8> buffer(bytes_[count]);
            const usize byteCount = kept.connection->SealLanePing(kept.remoteIndex, buffer);
            if (byteCount != 0) {
                senders_[count] = kept.connection;
                sends_[count].address = kept.address;
                sends_[count].bytes = Span<const uint8>(buffer.Data(), byteCount);
                ++count;
            }
        }

        if (count == 0) {
            break;
        }

        auto sent = desc_.socket->TrySend(Span<const NetSendDatagram>(sends_, count), stats);
        if (!sent) {
            return Result<void>::Failure(sent.Error());
        }

        for (uint32 index = 0; index < sent.Value(); ++index) {
            ++senders_[index]->lanePingCount_;
        }

        stats.Add(StatSocketLanePings, sent.Value());
        if (sent.Value() != count) {
            // 송신 버퍼가 찼다. 들고 있을 만한 것이 아니다. 다음 차례에 새로 보낸다.
            stats.Add(StatSocketSendDropped, count - sent.Value());
            break;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::net
