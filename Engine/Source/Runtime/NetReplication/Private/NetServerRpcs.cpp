#include "NetReferenceChecks.h"
#include "NetReplicationLog.h"
#include "NetRpcArguments.h"
#include "NetRpcRates.h"
#include "NetRpcReferences.h"
#include "NetRpcWait.h"
#include "NetStateTextParts.h"
#include "NetRpcWire.h"

#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetServerRpcs.h>
#include <Object/FunctionCall.h>
#include <Object/RpcSend.h>
#include <Platform/Fatal.h>

namespace rocks::net {

// 읽어서 돌릴 수 있게 된 RPC 하나다.
struct NetServerRpcs::Call {
    Call() noexcept : placed(NetAllocator()) {
    }

    const NetRpcSchema& Schema() const noexcept {
        return type->Rpcs()[number];
    }

    // arguments보다 오래 살아야 하므로 앞에 둔다.
    SharedPtr<const NetTypeSchema> type;
    NetRpcArguments arguments;
    Array<NetPlacedName> placed;
    NetObjectReference target{};
    ObjectHandle object{};
    uint64 serverTick = 0;
    RpcTime time{};
    uint32 connection = 0;
    uint32 rate = 0;     // NetRpcRates의 번호
    uint32 cost = 0;     // NetRpcCost
    usize bytes = 0;     // 대기열의 상한에 세는 크기
    uint16 sequence = 0; // 신뢰 RPC만
    uint8 number = 0;
    bool reliable = false;
    bool large = false;
    bool deferred = false; // 빈도 때문에 미룬 것을 세었다
    // 마지막 Run에서 돌지 못한 까닭이다. Run을 지나지 않았으면 Behind다.
    NetRpcWait wait = NetRpcWait::Behind;
    NetRpcHeadWatch watch{}; // 맨 앞이 된 때부터 본다
};

// 앞의 것보다 먼저 온 RPC 하나다.
struct NetServerRpcs::Held {
    uint16 sequence = 0;
    UniquePtr<Call> call;
};

struct NetServerRpcs::Stream {
    explicit Stream(uint8 given) noexcept : epoch(given), held(NetAllocator()) {
    }

    usize FindHeld(uint16 sequence) const noexcept {
        usize at = 0;
        while (at < held.Size() && held[at].sequence != sequence) {
            ++at;
        }

        return at;
    }

    NetObjectId object{};
    uint8 epoch;
    uint16 expected = 0;
    Array<Held> held;
    // 앞의 것보다 먼저 온 순번 가운데 돌릴 것이 없는 것이다. bit n이 expected + 1 + n이다. 보내는
    // 데 비용이 거의 들지 않으므로 메모리를 잡지 않는다.
    uint32 empty = 0;
    static_assert(NetRpcWindow - 1 <= 32);
    // 대기열에 있는 이 객체의 신뢰 RPC의 수다. 그동안 지우지 않는다. blockedRun을 잃으면 뒤의 것이
    // 앞의 것보다 먼저 돈다.
    uint32 queued = 0;
    // 이 번째 Run에서는 이 객체의 신뢰 RPC를 더 돌리지 않는다.
    uint64 blockedRun = 0;
};

struct NetServerRpcs::Connection {
    Connection(uint32 number, const NetRpcSettings& settings, uint64 startNs) noexcept
        : id(number), rates(settings, startNs), streams(NetAllocator()) {
    }

    void Stop(NetRpcDrop reason) noexcept {
        if (!stopped) {
            stopped = true;
            why = reason;
        }
    }

    uint32 id;
    NetRpcRates rates;
    HashMap<uint32, UniquePtr<Stream>> streams; // 객체의 자리로 찾는다
    usize queued = 0;
    usize queuedBytes = 0; // 큰 인자는 빼고 센다
    usize queuedLarge = 0; // 큰 인자의 수다
    usize heldBytes = 0;
    bool started = false;
    // 남은 것을 돌리지 않는다. 까닭은 why다.
    bool stopped = false;
    bool removed = false; // 도는 중에 뺐다. 끝나면 지운다
    bool warnedFull = false;
    NetRpcStallLimit stalls{};
    NetRpcDrop why = NetRpcDrop::None;
};

// 항목 하나를 어떻게 할지다.
struct NetServerRpcs::Judged {
    NetRpcDrop drop = NetRpcDrop::None;
    // 지금은 받을 수 없다. 상대가 다시 보낸다. 신뢰 RPC에만 있다.
    bool retry = false;
    bool flood = false;
    bool full = false;  // 대기열이 찼다
    bool noted = false; // 이 RPC로 세었다. rate가 있다
    uint32 rate = 0;
    uint32 cost = 0;
    const NetRpcSchema* schema = nullptr; // null이면 그런 RPC가 없다
    StringView rpc{};
    StringView violation{};
    UniquePtr<Call> call;

    void Refuse(NetRpcDrop why) noexcept {
        drop = why;
        call.Reset();
    }

    void Violate(StringView what) noexcept {
        Refuse(NetRpcDrop::Violation);
        violation = what;
    }

    // 자리나 메모리가 없다. 비신뢰는 다시 오지 않으므로 버린다.
    void Postpone(bool reliable, NetRpcDrop why) noexcept {
        call.Reset();
        retry = reliable;
        drop = reliable ? NetRpcDrop::None : why;
    }
};

namespace {

// 이 연결이 객체를 받았거나 받는 중인지다. 맞는 회차를 아는 것이 받았다는 증거다.
bool MayCall(const NetRpcPeer& peer) noexcept {
    switch (peer.state) {
    case NetRecordState::Creating:
    case NetRecordState::Present:
    case NetRecordState::Paused:
    case NetRecordState::Binding:
        return true;
    case NetRecordState::None:
    case NetRecordState::Destroying:
        break;
    }

    return false;
}

} // namespace

NetServerRpcs::NetServerRpcs(NetServerReplication& replication, ObjectRegistry& registry,
                             const ObjectAccessContext& access, NetServerRpcHost& host,
                             const NetServerRpcsDesc& desc) noexcept
    : replication_(&replication), registry_(&registry), access_(access), host_(&host),
      placed_(desc.placed), stats_(desc.stats), settings_(desc.settings),
      connections_(NetAllocator()), queue_(NetAllocator()), maxLeadTicks_(desc.maxLeadTicks) {
}

NetServerRpcs::~NetServerRpcs() {
    RequireIdle();
    Clear();
}

void NetServerRpcs::RequireIdle() const noexcept {
    if (running_ || reading_) {
        platform::Fatal("NetServerRpcs was used again while an RPC was running or being read");
    }
}

void NetServerRpcs::SetSettings(const NetRpcSettings& settings) noexcept {
    settings_ = settings;
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            connection->rates.SetSettings(settings);
        }
    }
}

NetServerRpcs::Connection* NetServerRpcs::FindConnection(uint32 connection) const noexcept {
    return connection != 0 && connection <= connections_.Size() ? connections_[connection - 1].Get()
                                                                : nullptr;
}

Result<void> NetServerRpcs::AddConnection(uint32 connection, uint64 nowNs) noexcept {
    RequireIdle();
    if (connection == 0 || FindConnection(connection) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<Connection>::TryMake(NetAllocator(), connection, settings_, nowNs);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (connection > connections_.Size()) {
        if (auto grown = connections_.TryResize(connection); !grown) {
            return grown;
        }
    }

    connections_[connection - 1] = Move(made.Value());
    return Result<void>::Success();
}

void NetServerRpcs::RemoveConnection(uint32 connection, NetRpcDrop why) noexcept {
    Connection* found = FindConnection(connection);
    if (found == nullptr) {
        return;
    }

    found->Stop(why);
    found->removed = true;
    if (!running_ && !reading_) {
        EraseConnection(connection);
        PublishGauges();
    }
}

void NetServerRpcs::EraseConnection(uint32 connection) noexcept {
    Connection& gone = *FindConnection(connection);
    gone.streams.ForEach([&](const uint32&, UniquePtr<Stream>& stream) noexcept {
        DropHeld(gone, *stream, gone.why);
    });
    usize kept = 0;
    for (usize at = 0; at < queue_.Size(); ++at) {
        if (queue_[at]->connection == connection) {
            CountDrop(gone.why, *queue_[at]);
            continue;
        }

        if (kept != at) {
            queue_[kept] = Move(queue_[at]);
        }

        ++kept;
    }

    (void)queue_.TryRemoveAt(kept, queue_.Size() - kept);
    connections_[connection - 1].Reset();
}

void NetServerRpcs::EraseRemoved() noexcept {
    for (usize at = 0; at < connections_.Size(); ++at) {
        if (connections_[at] && connections_[at]->removed) {
            EraseConnection(static_cast<uint32>(at + 1));
        }
    }
}

void NetServerRpcs::SetStarted(uint32 connection) noexcept {
    if (Connection* found = FindConnection(connection)) {
        found->started = true;
    }
}

void NetServerRpcs::Clear() noexcept {
    for (usize at = 0; at < connections_.Size(); ++at) {
        RemoveConnection(static_cast<uint32>(at + 1), NetRpcDrop::WorldEnded);
    }
}

void NetServerRpcs::CountDrop(NetRpcDrop why, const NetRpcSchema* rpc,
                              const NetRpcLogLine& line) noexcept {
    CountRpcDrop(stats_, NetRpcStage::Receive, why);
    if (rpc != nullptr) {
        replication_->RpcMeter().AddDrop(rpc->function->id, NetRpcStage::Receive, why);
    }

    replication_->RpcLog().WriteDrop("received and dropped", why, line);
}

void NetServerRpcs::CountDrop(NetRpcDrop why, uint32 connection, const NetRpcItem& item,
                              const NetRpcSchema* rpc) noexcept {
    CountDrop(why, rpc,
              {.rpc = rpc != nullptr ? rpc->FullName() : StringView(),
               .object = {.object = item.object, .part = item.part},
               .connection = replication_->LogNumberOf(connection),
               .hasSequence = item.reliable,
               .sequence = item.sequence});
}

NetRpcLogLine NetServerRpcs::LineOf(const Call& call) const noexcept {
    return {.rpc = call.Schema().FullName(),
            .object = call.target,
            .connection = replication_->LogNumberOf(call.connection),
            .hasSequence = call.reliable,
            .sequence = call.sequence,
            .arguments = &call.arguments,
            .references = references_.Get()};
}

void NetServerRpcs::CountDrop(NetRpcDrop why, const Call& call) noexcept {
    NetRpcLogLine line;
    if (replication_->RpcLog().IsOn()) {
        references_->Begin(call.connection, const_cast<Array<NetPlacedName>&>(call.placed));
        line = LineOf(call);
    }

    CountDrop(why, &call.Schema(), line);
}

void NetServerRpcs::CountReceived(const NetRpcSchema* rpc) noexcept {
    if (stats_ != nullptr) {
        stats_->Add(StatRpcReceived);
    }

    if (rpc != nullptr) {
        replication_->RpcMeter().Add(rpc->function->id, NetRpcTally::Received);
    }
}

void NetServerRpcs::PublishGauges() noexcept {
    if (stats_ != nullptr) {
        stats_->Set(StatRpcQueueDepth, static_cast<double>(queue_.Size()));
        stats_->Set(StatRpcWaiting, static_cast<double>(heldCount_));
    }
}

Result<void> NetServerRpcs::TryPrepare() noexcept {
    if (!references_) {
        auto made = UniquePtr<NetRpcReceivedReferences>::TryMake(NetAllocator(), *replication_,
                                                                 *registry_, access_, placed_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        references_ = Move(made.Value());
    }

    return Result<void>::Success();
}

NetServerRpcs::Connection* NetServerRpcs::BeginRead(uint32 connection, const NetBitReader& reader,
                                                    const NetRpcHeader& header,
                                                    NetFrameOutcome& outcome) noexcept {
    outcome = NetFrameOutcome::Accepted;
    if (reader.HasFailed()) {
        outcome = NetFrameOutcome::Rejected;
        return nullptr;
    }

    // World를 바꾸는 동안 엇갈린 것이다. 그 World의 객체는 이제 없다.
    if (header.worldEpoch != (replication_->WorldEpoch() & NetWorldEpochMask)) {
        if (stats_ != nullptr) {
            stats_->Add(StatRpcEpochSkipped);
        }

        return nullptr;
    }

    if (header.indexBits != replication_->IndexBits()) {
        outcome = NetFrameOutcome::Rejected;
        return nullptr;
    }

    Connection* from = FindConnection(connection);
    if (from == nullptr || from->stopped) {
        return nullptr;
    }

    reading_ = true;
    if (from->started && TryPrepare()) {
        return from;
    }

    if (from->started) {
        outcome = NetFrameOutcome::Retry;
    } else {
        CountDrop(NetRpcDrop::NotStarted, nullptr, {.connection = connection});
        CountReceived(nullptr);

        host_->OnViolation(connection, {}, "sends RPCs before it has started");
    }

    EndRead();
    return nullptr;
}

void NetServerRpcs::EndRead() noexcept {
    reading_ = false;
    EraseRemoved();
    PublishGauges();
}

NetFrameOutcome NetServerRpcs::ReadFrame(uint32 connection, NetBitReader& reader, uint64 nowNs,
                                         uint64 serverTick) noexcept {
    RequireIdle();
    const NetRpcHeader header = ReadRpcHeader(reader);
    NetFrameOutcome outcome{};
    Connection* from = BeginRead(connection, reader, header, outcome);
    if (from == nullptr) {
        return outcome;
    }

    Optional<RpcTime> lastTime;
    while (outcome == NetFrameOutcome::Accepted && !from->stopped && reader.ReadBool()) {
        const NetRpcItem item = ReadRpcItem(reader, header.indexBits, replication_->MaxObjects(),
                                            lastTime ? &*lastTime : nullptr);
        if (item.live) {
            lastTime = item.time;
        }

        outcome = reader.HasFailed() ? NetFrameOutcome::Rejected
                                     : ReadItem(*from, item, reader, nowNs, serverTick);
    }

    if (outcome == NetFrameOutcome::Accepted && !from->stopped) {
        reader.AlignToByte();
        outcome =
            reader.HasFailed() || reader.RemainingBits() != 0 ? NetFrameOutcome::Rejected : outcome;
    }

    EndRead();
    return outcome;
}

NetFrameOutcome NetServerRpcs::ReadMessage(uint32 connection, Span<const uint8> message,
                                           uint64 nowNs, uint64 serverTick) noexcept {
    RequireIdle();
    NetBitReader reader(message);
    if (reader.ReadBits(NetBitsPerByte) != NetRpcMessageKind) {
        return NetFrameOutcome::Rejected;
    }

    const NetRpcHeader header = ReadRpcHeader(reader);
    NetFrameOutcome outcome{};
    Connection* from = BeginRead(connection, reader, header, outcome);
    if (from == nullptr) {
        return outcome;
    }

    const NetRpcItem item =
        ReadRpcMessage(reader, header.indexBits, replication_->MaxObjects(), nullptr);
    outcome = reader.HasFailed() ? NetFrameOutcome::Rejected
                                 : ReadItem(*from, item, reader, nowNs, serverTick);
    EndRead();
    return outcome;
}

RpcTime NetServerRpcs::Trust(RpcTime time, uint64 serverTick) const noexcept {
    const uint64 farthest = serverTick + maxLeadTicks_;
    if (time.tick > farthest) {
        time.tick = farthest;
        time.fraction = 0.0F;
    }

    // 서버가 아직 돌리지 않은 것은 볼 수 없다.
    const uint64 newest = math::Min(time.tick, serverTick);
    if (time.viewTick >= newest && time.viewTick != 0) {
        const bool passed = time.viewTick > newest || newest == serverTick;
        time.viewTick = newest;
        time.viewFraction = passed ? 0.0F : math::Min(time.viewFraction, time.fraction);
    }

    return time;
}

NetFrameOutcome NetServerRpcs::ReadItem(Connection& from, const NetRpcItem& item,
                                        NetBitReader& reader, uint64 nowNs,
                                        uint64 serverTick) noexcept {
    const NetBitReader arguments = reader;
    reader.SkipBits(item.length);
    const auto count = [&](const NetStat& stat) noexcept {
        if (stats_ != nullptr) {
            stats_->Add(stat);
        }
    };

    const uint32 cost = NetRpcCost(item.length);
    const auto stopFlood = [&](StringView rpc) noexcept {
        from.Stop(NetRpcDrop::CallerGone);
        host_->OnFlood(from.id, rpc);
    };

    const NetRpcPeer peer = replication_->RpcPeerOf(from.id, item.object);
    if (!MayCall(peer) || peer.stream != item.stream) {
        // 순번을 적지 않는다. 지금 흐름의 것이 아니다.
        const NetRpcSchema* rpc = SchemaOf(item);
        CountReceived(rpc);
        CountDrop(MayCall(peer) ? NetRpcDrop::StaleEpoch : NetRpcDrop::NoObject, from.id, item,
                  rpc);
        if (from.rates.NoteItem(cost, nowNs)) {
            stopFlood({});
        }

        return NetFrameOutcome::Accepted;
    }

    Stream* stream = nullptr;
    uint32 ahead = 0;
    if (item.reliable) {
        stream = OpenStream(from, item.object, item.stream);
        if (stream == nullptr) {
            count(StatRpcRetried);
            return NetFrameOutcome::Retry;
        }

        if (item.large && item.sequence != stream->expected) {
            // 앞의 것이 모두 확정된 뒤에만 보낸다. 순번은 적지 않는다.
            CountReceived(SchemaOf(item));
            CountDrop(NetRpcDrop::Violation, from.id, item, SchemaOf(item));
            if (from.rates.NoteItem(cost, nowNs)) {
                stopFlood(NameOf(item));
            } else {
                Report(from, NameOf(item), "sends a large RPC out of order");
            }

            return NetFrameOutcome::Accepted;
        }

        const int32 offset = NetRpcSequenceOffset(stream->expected, item.sequence);
        const auto sequence = static_cast<uint16>(stream->expected + offset);
        if (offset < 0 || (offset > 0 && (stream->empty >> (offset - 1) & 1) != 0) ||
            stream->FindHeld(sequence) < stream->held.Size()) {
            count(StatRpcDuplicate);
            return NetFrameOutcome::Accepted;
        }

        ahead = static_cast<uint32>(offset);
    }

    // 메시지는 받을 때까지 다시 온다. 그때마다 풀지 않게 자리부터 본다. 크기는 세지 않으므로 풀기
    // 전에 알 수 있다.
    if (item.large && !HasRoomForLarge(from, *stream)) {
        // 큰 것 여럿이 한 프레임에 오는 것은 정상이다. 오래 돌지 못하면 막힘 경고가 알린다.
        count(StatRpcRetried);
        return NetFrameOutcome::Retry;
    }

    // 내용이 없거나 뒤의 검사에서 끝나는 것도 센다. 중복은 세지 않는다. 다른 항목 때문에 패킷을
    // 물리면 정상 클라이언트도 이미 받은 것을 다시 보낸다.
    if (from.rates.NoteItem(cost, nowNs)) {
        const NetRpcSchema* rpc = SchemaOf(item);
        CountReceived(rpc);
        if (item.live) {
            CountDrop(NetRpcDrop::Rate, from.id, item, rpc);
        } else {
            count(StatRpcEmpty);
        }

        stopFlood(NameOf(item));
        return NetFrameOutcome::Accepted;
    }

    const auto postpone = [&](const Judged& judged) noexcept {
        from.rates.ForgetItem(cost);
        if (judged.noted) {
            from.rates.ForgetCall(judged.rate);
        }

        count(StatRpcRetried);
        return NetFrameOutcome::Retry;
    };

    Judged judged;
    if (item.live) {
        judged = Judge(from, item, peer, arguments, ahead != 0, nowNs);
        if (judged.call) {
            judged.call->serverTick = serverTick;
            judged.call->time = Trust(item.time, serverTick);
            judged.call->sequence = item.sequence;
        }
    }

    if (judged.full) {
        WarnFull(from, judged.rpc);
    }

    if (judged.retry) {
        return postpone(judged);
    }

    if (stream != nullptr) {
        // 넘쳐서 끊을 연결이면 자리를 보지 않는다. 대기열도 곧 비운다.
        if (ahead == 0 && !judged.flood &&
            !HasRoomToRelease(from, *stream, judged.call ? 1 : 0,
                              judged.call && !item.large ? judged.call->bytes : 0)) {
            WarnFull(from, judged.rpc);
            return postpone(judged);
        }

        if (!TryAccept(from, *stream, ahead, judged.call)) {
            return postpone(judged);
        }
    } else if (judged.call) {
        if (queue_.TryEnsureCapacity(queue_.Size() + 1)) {
            Enqueue(from, nullptr, Move(judged.call));
        } else {
            judged.Refuse(NetRpcDrop::NoMemory);
        }
    }

    CountReceived(judged.schema);
    if (!item.live) {
        count(StatRpcEmpty);
    }

    if (judged.drop != NetRpcDrop::None) {
        CountDrop(judged.drop, from.id, item, judged.schema);
    }

    // 알림은 순번을 적은 뒤다. 연결을 닫을 수 있다.
    if (judged.flood) {
        stopFlood(judged.rpc);
    } else if (judged.drop == NetRpcDrop::Violation) {
        Report(from, judged.rpc, judged.violation);
    }

    return NetFrameOutcome::Accepted;
}

void NetServerRpcs::Report(Connection& from, StringView rpc, StringView what) noexcept {
    host_->OnViolation(from.id, rpc, what);
    // 닫았으면 같은 frame의 나머지를 읽지 않는다.
    if (NetRpcSender sender; !host_->FindSender(from.id, sender)) {
        from.Stop(NetRpcDrop::CallerGone);
    }
}

NetServerRpcs::Stream* NetServerRpcs::OpenStream(Connection& from, NetObjectId id,
                                                 uint8 epoch) noexcept {
    if (UniquePtr<Stream>* known = from.streams.Find(id.Index())) {
        Stream& stream = **known;
        if (stream.object != id || stream.epoch != epoch) {
            DropHeld(from, stream, NetRpcDrop::StaleEpoch);
            stream.object = id;
            stream.epoch = epoch;
            stream.expected = 0;
            stream.empty = 0;
        }

        return &stream;
    }

    auto made = UniquePtr<Stream>::TryMake(NetAllocator(), epoch);
    if (!made) {
        return nullptr;
    }

    Stream* stream = made.Value().Get();
    stream->object = id;
    return from.streams.Insert(id.Index(), Move(made.Value())) ? stream : nullptr;
}

NetServerRpcs::Judged NetServerRpcs::Judge(Connection& from, const NetRpcItem& item,
                                           const NetRpcPeer& peer, const NetBitReader& reader,
                                           bool waits, uint64 nowNs) noexcept {
    Judged judged;
    judged.schema = SchemaOf(item);
    if (!peer.owned) {
        // 소유가 아님을 확인한 뒤에 보낸 것이면 엇갈린 것일 수 없다. 메시지는 조각을 다시 보내는
        // 동안 소유가 바뀔 수 있다.
        if (peer.roleConfirmed && !item.large) {
            judged.Violate("calls an RPC of an object that it does not own");
        } else {
            judged.Refuse(NetRpcDrop::NotOwner);
        }

        return judged;
    }

    const NetObjectReference target{.object = item.object, .part = item.part};
    const NetObjectPart* part = replication_->PartOf(target);
    if (part == nullptr) {
        judged.Refuse(NetRpcDrop::NoObject);
        return judged;
    }

    const SharedPtr<const NetTypeSchema>& type = replication_->Table().At(part->schema);
    if (item.number >= type->Rpcs().Size()) {
        judged.Violate("calls an RPC that does not exist");
        return judged;
    }

    const NetRpcSchema& schema = type->Rpcs()[item.number];
    judged.rpc = schema.FullName();
    if (schema.Net().target != RpcTarget::Server || schema.Net().reliable != item.reliable) {
        judged.Violate(schema.Net().target != RpcTarget::Server
                           ? StringView("calls an RPC that only the server may call")
                           : StringView("sends an RPC with the wrong reliability"));
        return judged;
    }

    const auto rate = from.rates.Find(schema);
    if (!rate) {
        judged.Postpone(item.reliable, NetRpcDrop::NoMemory);
        return judged;
    }

    judged.rate = rate.Value();
    judged.cost = NetRpcCost(item.length);
    judged.noted = true;
    judged.flood = from.rates.NoteCall(judged.rate, nowNs);
    // 신뢰 RPC의 빈도는 돌릴 때 본다.
    if (judged.flood ||
        (!item.reliable && !TryTakeRate(from, schema, judged.rate, judged.cost, nowNs))) {
        judged.Refuse(NetRpcDrop::Rate);
        return judged;
    }

    // 비어 있으면 크기와 무관하게 하나는 받는다. 앞의 것을 기다리지 않는 것은 붙잡는 상한에 걸리지
    // 않는다. 그것이 와야 붙잡은 것이 풀린다.
    const auto isFull = [&](usize bytes) noexcept {
        if (item.large) {
            return false; // HasRoomForLarge가 보았다
        }

        return waits ? from.heldBytes != 0 && from.heldBytes + bytes > MaxHeldBytes
                     : from.queued >= MaxQueuedCalls ||
                           (from.queuedBytes != 0 && from.queuedBytes + bytes > MaxQueuedBytes);
    };
    const usize bytes = sizeof(Call) + judged.cost + schema.arguments->StateSize();
    if (isFull(bytes)) {
        judged.full = !waits;
        judged.Postpone(item.reliable, NetRpcDrop::Rate);
        return judged;
    }

    auto made = UniquePtr<Call>::TryMake(NetAllocator());
    if (!made) {
        judged.Postpone(item.reliable, NetRpcDrop::NoMemory);
        return judged;
    }

    judged.call = Move(made.Value());
    judged.call->type = type;
    judged.call->target = target;
    judged.call->object = part->object;
    judged.call->connection = from.id;
    judged.call->rate = judged.rate;
    judged.call->cost = judged.cost;
    judged.call->bytes = bytes;
    judged.call->number = item.number;
    judged.call->reliable = item.reliable;
    judged.call->large = item.large;
    ReadCall(from, item, schema, reader, judged);
    // 짧은 인자가 큰 배열로 풀릴 수 있으므로 읽은 뒤에 다시 본다.
    if (judged.call && isFull(judged.call->bytes)) {
        judged.full = !waits;
        judged.Postpone(item.reliable, NetRpcDrop::Rate);
    }

    return judged;
}

void NetServerRpcs::ReadCall(Connection& from, const NetRpcItem& item, const NetRpcSchema& schema,
                             const NetBitReader& reader, Judged& judged) noexcept {
    NetBitReader arguments = reader;
    references_->Begin(from.id, judged.call->placed);
    usize blockBytes = 0;
    const auto read = judged.call->arguments.TryRead(
        schema, arguments, {.references = references_.Get(), .blockBytes = &blockBytes});
    judged.call->bytes += blockBytes + judged.call->placed.Size() * sizeof(NetPlacedName);
    if (!read && IsTransient(read.Error())) {
        judged.Postpone(item.reliable, NetRpcDrop::NoMemory);
        return;
    }

    // 푼 것이 null이 되어 뒤의 검사에 걸렸을 수 있다. 상대의 잘못이 아니다.
    if (references_->HasUnresolved()) {
        judged.Refuse(NetRpcDrop::ArgUnresolved);
        return;
    }

    if (!read || arguments.HasFailed() ||
        arguments.BitPosition() - reader.BitPosition() != item.length) {
        judged.Violate("sends RPC arguments that cannot be read");
    }
}

bool NetServerRpcs::HasRoomToRelease(const Connection& from, const Stream& stream, usize count,
                                     usize bytes) const noexcept {
    uint32 empty = stream.empty;
    uint16 next = stream.expected;
    for (bool known = true; known;) {
        ++next;
        known = (empty & 1) != 0;
        empty >>= 1;
        if (const usize at = stream.FindHeld(next); at < stream.held.Size()) {
            ++count;
            bytes += stream.held[at].call->bytes;
            known = true;
        }
    }

    // queuedBytes에는 큰 것이 들지 않으므로 수와 크기를 따로 본다.
    return count == 0 || ((from.queued == 0 || from.queued + count <= MaxQueuedCalls) &&
                          (from.queuedBytes == 0 || from.queuedBytes + bytes <= MaxQueuedBytes));
}

bool NetServerRpcs::HasRoomForLarge(const Connection& from, const Stream& stream) const noexcept {
    // 큰 것도 대기열의 수에 든다. 뒤에 붙잡힌 것이 함께 풀릴 자리까지 본다. 여기서 빠뜨린 것이
    // 있으면 다시 올 때마다 풀고 버린다.
    return from.stopped ||
           (from.queuedLarge < MaxQueuedLarge && HasRoomToRelease(from, stream, 1, 0));
}

bool NetServerRpcs::TryAccept(Connection& from, Stream& stream, uint32 ahead,
                              UniquePtr<Call>& call) noexcept {
    if (ahead != 0 && !call) {
        stream.empty |= uint32{1} << (ahead - 1);
        return true;
    }

    if (ahead != 0) {
        if (!stream.held.TryEnsureCapacity(stream.held.Size() + 1)) {
            return false;
        }

        from.heldBytes += call->bytes;
        ++heldCount_;
        return stream.held
            .TryPushBack(
                Held{.sequence = static_cast<uint16>(stream.expected + ahead), .call = Move(call)})
            .IsOk();
    }

    if (!queue_.TryEnsureCapacity(queue_.Size() + 1 + stream.held.Size())) {
        return false;
    }

    if (call) {
        Enqueue(from, &stream, Move(call));
    }

    for (bool known = true; known;) {
        ++stream.expected;
        known = (stream.empty & 1) != 0;
        stream.empty >>= 1;
        if (const usize at = stream.FindHeld(stream.expected); at < stream.held.Size()) {
            UniquePtr<Call> ready = Move(stream.held[at].call);
            (void)stream.held.TryRemoveAtSwap(at);
            from.heldBytes -= ready->bytes;
            --heldCount_;
            Enqueue(from, &stream, Move(ready));
            known = true;
        }
    }

    return true;
}

const NetRpcSchema* NetServerRpcs::SchemaOf(const NetRpcItem& item) const noexcept {
    const NetObjectPart* part =
        item.live ? replication_->PartOf({.object = item.object, .part = item.part}) : nullptr;
    if (part == nullptr) {
        return nullptr;
    }

    const auto rpcs = replication_->Table().At(part->schema)->Rpcs();
    return item.number < rpcs.Size() ? &rpcs[item.number] : nullptr;
}

StringView NetServerRpcs::NameOf(const NetRpcItem& item) const noexcept {
    const NetRpcSchema* rpc = SchemaOf(item);
    return rpc != nullptr ? rpc->FullName() : StringView();
}

void NetServerRpcs::WarnFull(Connection& from, StringView rpc) noexcept {
    if (from.warnedFull) {
        return;
    }

    from.warnedFull = true;
    Log::Warning(LogNetRepl,
                 "Connection {Connection} sends RPCs faster than this server runs them: {Count} "
                 "wait and {Rpc} does not fit. Clients must not have higher net.rpc limits than "
                 "the server",
                 replication_->LogNumberOf(from.id), from.queued,
                 rpc.IsEmpty() ? StringView("another one") : rpc);
}

void NetServerRpcs::Enqueue(Connection& from, Stream* stream, UniquePtr<Call> call) noexcept {
    ++from.queued;
    if (stream != nullptr) {
        ++stream->queued;
    }

    from.queuedBytes += call->large ? 0 : call->bytes;
    from.queuedLarge += call->large ? 1 : 0;
    if (!queue_.TryPushBack(Move(call))) {
        platform::Fatal("a received RPC had no reserved place in the queue");
    }
}

void NetServerRpcs::DropHeld(Connection& from, Stream& stream, NetRpcDrop why) noexcept {
    for (const Held& held : stream.held) {
        from.heldBytes -= held.call->bytes;
        --heldCount_;
        CountDrop(why, *held.call);
    }

    stream.held.Clear();
}

void NetServerRpcs::Run(uint64 nowNs) noexcept {
    RequireIdle();
    running_ = true;
    ++runs_;
    usize kept = 0;
    // 도는 동안에는 더해지지 않는다. 받는 것은 다음 수신 단계다.
    for (usize at = 0; at < queue_.Size(); ++at) {
        // 본문이 net.object나 net.rpcs를 물을 수 있다. 도는 것은 대기열에서 빠져 있다.
        UniquePtr<Call> running = Move(queue_[at]);
        Call& call = *running;
        Connection& from = *FindConnection(call.connection);
        if (Execute(from, call, nowNs)) {
            --from.queued;
            from.queuedBytes -= call.large ? 0 : call.bytes;
            from.queuedLarge -= call.large ? 1 : 0;
            if (call.reliable) {
                --(*from.streams.Find(call.target.object.Index()))->queued;
            }

            continue;
        }

        NoteStall(from, call, nowNs);
        queue_[kept++] = Move(running);
    }

    (void)queue_.TryRemoveAt(kept, queue_.Size() - kept);
    for (const UniquePtr<Connection>& from : connections_) {
        if (uint64 quiet = 0; from && from->stalls.TryFlush(nowNs, quiet)) {
            WarnNetRpcStalls(replication_->LogNumberOf(from->id), true, quiet);
        }
    }

    SweepStreams();
    running_ = false;
    EraseRemoved();
    PublishGauges();
}

bool NetServerRpcs::TryTakeRate(Connection& from, const NetRpcSchema& schema, uint32 rate,
                                uint32 cost, uint64 nowNs) noexcept {
    const bool taken = from.rates.TryTake(rate, cost, nowNs);
    replication_->RpcMeter().NoteRate(schema.function->id, from.rates.UsedOf(rate));
    return taken;
}

bool NetServerRpcs::Execute(Connection& from, Call& call, uint64 nowNs) noexcept {
    // 대기열에 있는 동안 흐름은 지우지 않는다.
    Stream* stream = call.reliable ? from.streams.Find(call.target.object.Index())->Get() : nullptr;
    if (!from.stopped && stream != nullptr && stream->blockedRun == runs_) {
        call.wait = NetRpcWait::Behind;
        return false; // 같은 객체의 앞의 것이 남았다
    }

    NetRpcSender sender;
    const NetObjectPart* part = replication_->PartOf(call.target);
    NetRpcDrop why = NetRpcDrop::None;
    if (from.stopped) {
        why = from.why;
    } else if (!host_->FindSender(from.id, sender)) {
        why = NetRpcDrop::CallerGone;
    } else if (part == nullptr || part->object != call.object || !host_->CanRun(call.object)) {
        why = NetRpcDrop::NoObject;
    } else if (replication_->OwnerOf(call.target.object) != from.id) {
        why = NetRpcDrop::NotOwner;
    }

    const NetRpcSchema& schema = call.Schema();
    if (why != NetRpcDrop::None) {
        CountDrop(why, call);
        return true;
    }

    if (stream != nullptr) {
        if (!TryTakeRate(from, schema, call.rate, call.cost, nowNs)) {
            if (!call.deferred && stats_ != nullptr) {
                stats_->Add(StatRpcDeferredRate);
            }

            call.deferred = true;
            call.wait = NetRpcWait::Rate;
            stream->blockedRun = runs_;
            return false;
        }
    }

    bool later = false;
    why = Invoke(from, call, sender, later);
    if (later && stream != nullptr) {
        from.rates.Return(call.rate, call.cost);
        call.wait = NetRpcWait::Memory;
        stream->blockedRun = runs_;
        return false;
    }

    if (why != NetRpcDrop::None) {
        CountDrop(why, call);
        return true;
    }

    if (stats_ != nullptr) {
        stats_->Add(StatRpcExecuted);
    }

    replication_->RpcMeter().Add(schema.function->id, NetRpcTally::Executed);

    return true;
}

void NetServerRpcs::NoteStall(Connection& from, Call& call, uint64 nowNs) noexcept {
    // 앞의 것이 막혀 있으면 그것이 알린다.
    uint64 quiet = 0;
    if (call.wait == NetRpcWait::Behind || !call.watch.Note(call.sequence, nowNs) ||
        !from.stalls.TryTake(nowNs, quiet)) {
        return;
    }

    WarnNetRpcStall({.object = call.target.object,
                     .rpc = call.Schema().FullName(),
                     .wait = call.wait,
                     .waitedNs = call.watch.WaitedNs(call.sequence, nowNs),
                     .count = (*from.streams.Find(call.target.object.Index()))->queued},
                    replication_->LogNumberOf(from.id), true, quiet);
}

Result<void> NetServerRpcs::DescribeStream(NetObjectId object, const NetObjectTextOptions& options,
                                           StringBuilderBase& out) const noexcept {
    for (const UniquePtr<Connection>& from : connections_) {
        const UniquePtr<Stream>* found = from ? from->streams.Find(object.Index()) : nullptr;
        if (found == nullptr || !((*found)->object == object) ||
            (options.connection != 0 && options.connection != from->id)) {
            continue;
        }

        const Stream& stream = **found;
        out.AppendFormat("  RPCs from conn {}: epoch {}, expects {}, ",
                         ShownConnection(options, from->id), stream.epoch, stream.expected);
        NetRpcWaitList list(out);
        for (const UniquePtr<Call>& call : queue_) {
            if (!call || call->connection != from->id || !(call->target.object == object)) {
                continue; // 도는 중이거나 이번 Run에서 끝났다
            }

            if (call->reliable) {
                list.Add(call->sequence, call->Schema().FullName(), call->wait);
            } else {
                list.AddUnreliable(call->Schema().FullName());
            }
        }

        for (const Held& held : stream.held) {
            list.Add(held.sequence, held.call->Schema().FullName(), NetRpcWait::Earlier);
        }

        list.Finish();
        out.Append("\n");
    }

    return out.Status();
}

Result<void> NetServerRpcs::DescribeWaiting(const Guid& rpc, const NetObjectTextOptions& options,
                                            StringBuilderBase& out) const noexcept {
    NetRpcWaitingStreams streams(out);
    for (const UniquePtr<Connection>& from : connections_) {
        if (!from) {
            continue;
        }

        from->streams.ForEach([&](const uint32&, const UniquePtr<Stream>& stream) noexcept {
            usize count = 0;
            NetRpcWait first = NetRpcWait::Earlier;
            for (const UniquePtr<Call>& call : queue_) {
                if (call && call->reliable && call->connection == from->id &&
                    call->target.object == stream->object && call->Schema().function->id == rpc) {
                    first = count++ == 0 ? call->wait : first;
                }
            }

            for (const Held& held : stream->held) {
                count += held.call->Schema().function->id == rpc ? 1 : 0;
            }

            streams.Add(ShownConnection(options, from->id), stream->object, count, first);
        });
    }

    streams.Finish();
    return out.Status();
}

NetRpcDrop NetServerRpcs::Invoke(Connection& from, const Call& call, const NetRpcSender& sender,
                                 bool& later) noexcept {
    // 메모리가 없으면 신뢰 RPC는 다음에 다시 한다.
    const auto postpone = [&later](ErrorCode error, NetRpcDrop otherwise) noexcept {
        later = IsTransient(error);
        return later ? NetRpcDrop::NoMemory : otherwise;
    };

    auto function = call.type->AcquireRpc(call.number);
    if (!function) {
        return postpone(function.Error(), NetRpcDrop::NoObject);
    }

    FunctionCall frame(NetAllocator(), Move(function.Value()));
    if (auto prepared = frame.Prepare(); !prepared) {
        return postpone(prepared.Error(), NetRpcDrop::NoMemory);
    }

    references_->Begin(from.id, const_cast<Array<NetPlacedName>&>(call.placed));
    const auto stored = call.arguments.Store(frame, {.references = references_.Get()});
    if (!stored || references_->HasUnresolved()) {
        return postpone(stored ? ErrorCode::None : stored.Error(), NetRpcDrop::ArgUnresolved);
    }

    const rocks::detail::RpcScope scope({.registry = registry_,
                                         .object = call.object,
                                         .target = RpcTarget::Server,
                                         .serverTick = call.serverTick,
                                         .time = call.time,
                                         .fromNetwork = true,
                                         .connection = sender.connection,
                                         .caller = sender.player});
    const auto allowed = frame.Validate(*registry_, access_, call.object);
    if (!allowed) {
        return NetRpcDrop::NoObject;
    }

    if (!allowed.Value()) {
        from.Stop(NetRpcDrop::CallerGone);
        host_->OnValidationFailed(from.id, call.Schema().FullName());
        return NetRpcDrop::ValidationFailed;
    }

    if (!host_->CanRun(call.object)) {
        return NetRpcDrop::NoObject; // 검증 함수가 없앴다
    }

    // 본문이 부르는 것의 줄보다 앞에 온다.
    if (replication_->RpcLog().IsOn()) {
        replication_->RpcLog().Write("runs:", LineOf(call));
    }

    return frame.Invoke(*registry_, access_, call.object) ? NetRpcDrop::None : NetRpcDrop::NoObject;
}

void NetServerRpcs::SweepStreams() noexcept {
    if (connections_.IsEmpty()) {
        return;
    }

    sweep_ = sweep_ + 1 < connections_.Size() ? sweep_ + 1 : 0;
    Connection* from = connections_[sweep_].Get();
    if (from == nullptr) {
        return;
    }

    (void)from->streams.EraseIf([&](const uint32&, const UniquePtr<Stream>& stream) noexcept {
        const NetRpcPeer peer = replication_->RpcPeerOf(from->id, stream->object);
        if (MayCall(peer) && peer.stream == stream->epoch) {
            return false;
        }

        DropHeld(*from, *stream, MayCall(peer) ? NetRpcDrop::StaleEpoch : NetRpcDrop::NoObject);
        return stream->queued == 0;
    });
}

} // namespace rocks::net
