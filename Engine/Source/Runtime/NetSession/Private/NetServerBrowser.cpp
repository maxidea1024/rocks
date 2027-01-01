#include <NetSession/NetServerBrowser.h>

#include <Core/Move.h>
#include <Crypto/Random.h>
#include <NetBase/NetTime.h>
#include <NetSocket/NetInterfaces.h>
#include <NetSocket/NetSocketStats.h>

#include "NetLanGroup.h"
#include "NetSessionLog.h"

namespace rocks::net {
namespace {

constexpr uint32 BrowserReceiveSlots = 16;
// 한 번의 Update가 읽는 묶음 수의 상한이다. 답이 몰려도 frame이 끝난다.
constexpr uint32 BrowserMaxReceiveBatches = 16;
// LAN 찾기 하나가 받아들이는 서버 수다. 꾸민 답으로 메모리를 쓰지 못한다.
constexpr usize BrowserMaxFoundServers = 256;
constexpr uint32 BrowserPortLimit = 65'536;
// 질의를 보내는 때다(시작부터). UDP는 잃을 수 있다.
constexpr uint64 BrowserSendTimesNs[] = {0, 250'000'000, 500'000'000, 1'000'000'000};

Result<void> AddUnique(Array<NetAddress>& targets, const NetAddress& address) noexcept {
    for (const NetAddress& target : targets) {
        if (target == address) {
            return Result<void>::Success();
        }
    }

    return targets.TryPushBack(address);
}

} // namespace

struct NetServerBrowser::Buffers {
    NetReceiveSlot slots[BrowserReceiveSlots];
    uint8 receiveBytes[BrowserReceiveSlots][NetMaxDatagramBytes];
    uint8 query[NetStatusQueryBytes];
};

NetServerBrowser::NetServerBrowser() noexcept = default;

NetServerBrowser::~NetServerBrowser() noexcept = default;

Result<void> NetServerBrowser::TryInitialize(const NetServerBrowserDesc& desc,
                                             NetServerBrowserHandler& handler) noexcept {
    if (IsReady()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (desc.lanPort == 0 || desc.lanPortCount == 0 || desc.timeoutMs == 0 ||
        uint32{desc.lanPort} + desc.lanPortCount > BrowserPortLimit) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto registered = TryRegisterNetSocketStats(); !registered) {
        return registered;
    }

    if (auto ready = lane_.TryInitialize(NetStatScope::Lane); !ready) {
        return ready;
    }

    auto buffers = UniquePtr<Buffers>::TryMake(NetAllocator());
    if (!buffers) {
        return Result<void>::Failure(buffers.Error());
    }

    for (uint32 index = 0; index < BrowserReceiveSlots; ++index) {
        buffers.Value()->slots[index].buffer = Span<uint8>(buffers.Value()->receiveBytes[index]);
    }

    ErrorCode error = ErrorCode::None;
    const uint32 count = desc.memoryNetwork != nullptr ? 1 : SocketCount;
    for (uint32 index = 0; index < count; ++index) {
        NetSocketDesc socketDesc;
        socketDesc.memoryNetwork = desc.memoryNetwork;
        if (desc.memoryNetwork == nullptr) {
            socketDesc.bindAddress =
                index == 0 ? NetAddress::Ipv4(Ipv4Bytes{}, 0) : NetAddress::Ipv6(Ipv6Bytes{}, 0);
            socketDesc.allowBroadcast = index == 0;
        }

        auto opened = NetSocket::TryOpen(socketDesc);
        if (!opened) {
            // 주소 체계 하나가 꺼진 기계다. 다른 쪽으로 찾는다.
            error = opened.Error();
            continue;
        }

        auto socket = UniquePtr<NetSocket>::TryMake(NetAllocator(), Move(opened.Value()));
        if (!socket) {
            return Result<void>::Failure(socket.Error());
        }

        sockets_[index] = Move(socket.Value());
    }

    if (!sockets_[0] && !sockets_[1]) {
        return Result<void>::Failure(error);
    }

    buffers_ = Move(buffers.Value());
    desc_ = desc;
    handler_ = &handler;
    reads_.Start(NowNs());
    return Result<void>::Success();
}

uint64 NetServerBrowser::NowNs() const noexcept {
    return sockets_[0] ? sockets_[0]->NowNs() : sockets_[1]->NowNs();
}

NetSocket* NetServerBrowser::SocketFor(const NetAddress& address) noexcept {
    if (desc_.memoryNetwork != nullptr) {
        return address.Kind() == NetAddressKind::Memory ? sockets_[0].Get() : nullptr;
    }

    switch (address.Kind()) {
    case NetAddressKind::Ipv4:
        return sockets_[0].Get();
    case NetAddressKind::Ipv6:
        return sockets_[1].Get();
    default:
        return nullptr;
    }
}

Result<uint32> NetServerBrowser::TryQuery(const NetAddress& address) noexcept {
    if (!IsReady() || !address.IsValid()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (SocketFor(address) == nullptr) {
        return Result<uint32>::Failure(ErrorCode::Unsupported);
    }

    auto query = UniquePtr<Query>::TryMake(NetAllocator());
    if (!query) {
        return Result<uint32>::Failure(query.Error());
    }

    if (auto added = query.Value()->targets.TryPushBack(address); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return TryStart(Move(query.Value()));
}

Result<uint32> NetServerBrowser::TrySearchLan() noexcept {
    if (!IsReady()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto query = UniquePtr<Query>::TryMake(NetAllocator());
    if (!query) {
        return Result<uint32>::Failure(query.Error());
    }

    query.Value()->searchesLan = true;
    if (auto added = TryAddLanTargets(query.Value()->targets); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return TryStart(Move(query.Value()));
}

Result<void> NetServerBrowser::TryAddLanTargets(Array<NetAddress>& targets) const noexcept {
    if (desc_.memoryNetwork != nullptr) {
        for (uint32 offset = 0; offset < desc_.lanPortCount; ++offset) {
            if (auto added = AddUnique(targets, NetAddress::Memory(desc_.lanPort + offset));
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Array<NetInterface> interfaces(NetAllocator());
    if (auto listed = TryListNetInterfaces(interfaces); !listed) {
        return listed;
    }

    Array<NetAddress> hosts(NetAllocator());
    // 망이 하나도 없어도 이 기계의 서버는 찾는다.
    if (auto added = AddUnique(hosts, NetAddress::Ipv4Loopback(0)); !added) {
        return added;
    }

    for (const NetInterface& entry : interfaces) {
        const bool linkLocal =
            entry.address.Kind() == NetAddressKind::Ipv6 && entry.address.Number() != 0;
        NetAddress host = entry.broadcast;
        if (linkLocal && entry.supportsMulticast && !entry.isLoopback) {
            host = NetLanMulticastGroup(entry.index);
        }

        if (host.IsValid()) {
            if (auto added = AddUnique(hosts, host); !added) {
                return added;
            }
        }
    }

    for (const NetAddress& host : hosts) {
        for (uint32 offset = 0; offset < desc_.lanPortCount; ++offset) {
            const uint16 port = static_cast<uint16>(desc_.lanPort + offset);
            if (auto added = targets.TryPushBack(host.WithPort(port)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<uint32> NetServerBrowser::TryStart(UniquePtr<Query> query) noexcept {
    // 보낼 때마다 난수가 달라야 어느 질의의 답인지 알아 RTT를 잰다.
    uint64 nonces[AttemptCount] = {};
    if (auto filled =
            crypto::TryFillRandom(Span<uint8>(reinterpret_cast<uint8*>(nonces), sizeof(nonces)));
        !filled) {
        return Result<uint32>::Failure(filled.Error());
    }

    for (uint32 index = 0; index < AttemptCount; ++index) {
        query->attempts[index].nonce = nonces[index];
    }

    query->id = nextId_;
    query->startedAt = reads_.Clock().At(NowNs());
    const uint32 id = query->id;
    if (auto added = queries_.TryPushBack(Move(query)); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    nextId_ = nextId_ + 1 == 0 ? 1 : nextId_ + 1;
    return Result<uint32>::Success(id);
}

void NetServerBrowser::Cancel(uint32 query) noexcept {
    // Update가 도는 중일 수 있어 표시만 한다. 다음 Update의 끝에서 뺀다.
    for (UniquePtr<Query>& entry : queries_) {
        entry->cancelled = entry->cancelled || entry->id == query;
        entry->finished = entry->finished || entry->cancelled;
    }
}

uint32 NetServerBrowser::PendingCount() const noexcept {
    uint32 count = 0;
    for (const UniquePtr<Query>& entry : queries_) {
        count += entry->finished ? 0 : 1;
    }

    return count;
}

Result<void> NetServerBrowser::Update() noexcept {
    if (!IsReady()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 beginNs = NowNs();
    const bool isAfterStall = reads_.BeginReceive(beginNs);
    bool isDrained = true;
    for (UniquePtr<NetSocket>& socket : sockets_) {
        if (socket) {
            auto received = Receive(*socket, isAfterStall);
            if (!received) {
                return Result<void>::Failure(received.Error());
            }

            isDrained = received.Value() && isDrained;
        }
    }

    const uint64 nowNs = NowNs();
    reads_.EndReceive(isDrained ? beginNs : 0, true, nowNs);
    const NetWatchedTime watched = reads_.Clock().Now();
    // 콜백이 질의를 더할 수 있어 번호로 돈다.
    for (usize index = 0; index < queries_.Size(); ++index) {
        Query& query = *queries_[index];
        if (query.finished) {
            continue;
        }

        if (watched.NsSince(query.startedAt) >= NetMsToNs(desc_.timeoutMs)) {
            Finish(query);
        } else if (auto sent = SendDue(query, nowNs); !sent) {
            return sent;
        }
    }

    usize index = 0;
    while (index < queries_.Size()) {
        if (queries_[index]->finished) {
            (void)queries_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }

    return Result<void>::Success();
}

Result<void> NetServerBrowser::SendDue(Query& query, uint64 nowNs) noexcept {
    static_assert(sizeof(BrowserSendTimesNs) / sizeof(BrowserSendTimesNs[0]) == AttemptCount);
    if (query.sentCount == AttemptCount ||
        reads_.Clock().Now().NsSince(query.startedAt) < BrowserSendTimesNs[query.sentCount]) {
        return Result<void>::Success();
    }

    Attempt& attempt = query.attempts[query.sentCount];
    // 송신 버퍼가 차서 뒤가 빠지더라도 늘 같은 곳이 빠지지 않게 차례마다 다른 곳에서 시작한다.
    const usize targetCount = query.targets.Size();
    const usize first = targetCount * query.sentCount / AttemptCount;
    ++query.sentCount;
    attempt.sentNs = nowNs;
    auto written = TryWriteStatusQuery(attempt.nonce, Span<uint8>(buffers_->query));
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    for (usize index = 0; index < targetCount; ++index) {
        const NetAddress& target = query.targets[(first + index) % targetCount];
        NetSocket* socket = SocketFor(target);
        if (socket == nullptr) {
            continue; // 이 주소 체계가 꺼진 기계다.
        }

        const NetSendDatagram datagram{target, Span<const uint8>(buffers_->query, written.Value())};
        // 송신 버퍼가 찼으면 손실로 둔다. 다음 차례에 다시 묻는다.
        if (auto sent = socket->TrySend(Span<const NetSendDatagram>(&datagram, 1), lane_); !sent) {
            return Result<void>::Failure(sent.Error());
        }
    }

    return Result<void>::Success();
}

Result<bool> NetServerBrowser::Receive(NetSocket& socket, bool isAfterStall) noexcept {
    bool isDrained = false;
    for (uint32 batch = 0; batch < BrowserMaxReceiveBatches; ++batch) {
        auto received = socket.TryReceive(Span<NetReceiveSlot>(buffers_->slots), lane_);
        if (!received) {
            return Result<bool>::Failure(received.Error());
        }

        const uint32 count = received.Value().count;
        for (uint32 index = 0; index < count; ++index) {
            HandleReply(buffers_->slots[index], isAfterStall);
        }

        isDrained = received.Value().isDrained;
        if (count == 0) {
            break;
        }
    }

    return Result<bool>::Success(isDrained);
}

void NetServerBrowser::HandleReply(const NetReceiveSlot& slot, bool isAfterStall) noexcept {
    uint64 nonce = 0;
    NetServerStatus status;
    if (!ReadStatusReply(Span<const uint8>(slot.buffer.Data(), slot.byteCount), nonce, status)) {
        return;
    }

    for (usize index = 0; index < queries_.Size(); ++index) {
        Query& query = *queries_[index];
        const Attempt* attempt = nullptr;
        for (uint32 sent = 0; sent < query.sentCount; ++sent) {
            attempt = query.attempts[sent].nonce == nonce ? &query.attempts[sent] : attempt;
        }

        if (attempt == nullptr || query.finished) {
            continue;
        }

        const Found server{status.instance, status.publicKey};
        const auto isSame = [&](const Found& known) noexcept {
            return known.instance == server.instance && known.key == server.key;
        };
        bool isKnown = false;
        for (const Found& known : query.found) {
            isKnown = isKnown || isSame(known);
        }

        usize held = 0;
        while (held < query.held.Size() && !isSame(query.held[held].server)) {
            ++held;
        }

        // 여러 망이나 다시 보낸 질의로 같은 서버가 또 답했다. 들고 있는 것이면 이번 왕복 시간이
        // 맞을 때만 쓴다.
        const bool isHeld = held != query.held.Size();
        if (isKnown && (!isHeld || isAfterStall)) {
            return;
        }

        if (!isKnown &&
            (query.found.Size() == BrowserMaxFoundServers || !query.found.TryPushBack(server))) {
            return;
        }

        const uint64 rttNs =
            slot.receiveTimeNs > attempt->sentNs ? slot.receiveTimeNs - attempt->sentNs : 0;
        if (isAfterStall && query.sentCount != AttemptCount &&
            TryHold(query, server, slot, rttNs)) {
            return;
        }

        if (isHeld) {
            (void)query.held.TryRemoveAt(held);
        }

        Report(query, NetFoundServer{status, slot.address, rttNs});
        return;
    }
}

bool NetServerBrowser::TryHold(Query& query, const Found& server, const NetReceiveSlot& slot,
                               uint64 rttNs) noexcept {
    Held held;
    held.server = server;
    held.address = slot.address;
    held.rttNs = rttNs;
    return held.reply.TryAppend(Span<const uint8>(slot.buffer.Data(), slot.byteCount)) &&
           query.held.TryPushBack(Move(held));
}

void NetServerBrowser::Report(Query& query, const NetFoundServer& server) noexcept {
    // 콜백이 Cancel을 부르거나 질의를 더해도 query는 Update의 끝까지 살아 있다.
    query.finished = !query.searchesLan;
    handler_->OnServerFound(query.id, server);
    if (!query.searchesLan && !query.cancelled) {
        handler_->OnQueryFinished(query.id, 1);
    }
}

void NetServerBrowser::Finish(Query& query) noexcept {
    for (usize index = 0; index < query.held.Size() && !query.finished; ++index) {
        const Held& held = query.held[index];
        uint64 nonce = 0;
        NetServerStatus status;
        if (ReadStatusReply(held.reply.View(), nonce, status)) {
            Report(query, NetFoundServer{status, held.address, held.rttNs});
        }
    }

    if (!query.finished) {
        query.finished = true;
        handler_->OnQueryFinished(query.id, static_cast<uint32>(query.found.Size()));
    }
}

} // namespace rocks::net
