#include "NetReferenceChecks.h"
#include "NetReplicationLog.h"
#include "NetRpcArguments.h"
#include "NetRpcRates.h"
#include "NetRpcReferences.h"
#include "NetRpcWire.h"

#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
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
    uint32 connection = 0;
    uint32 rate = 0; // NetRpcRates의 번호
    uint32 cost = 0; // NetRpcCost
    usize bytes = 0; // 대기열의 상한에 세는 크기
    uint8 number = 0;
    bool reliable = false;
    bool deferred = false; // 빈도 때문에 미룬 것을 세었다
};

// 앞의 것보다 먼저 온 순번 하나다. 돌릴 것이 없으면 call이 null이다.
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
    // 이 번째 Run에서는 이 객체의 신뢰 RPC를 더 돌리지 않는다.
    uint64 blockedRun = 0;
};

struct NetServerRpcs::Connection {
    Connection(uint32 number, const NetRpcSettings& settings) noexcept
        : id(number), rates(settings), streams(NetAllocator()) {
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
    usize queuedBytes = 0;
    usize heldBytes = 0;
    bool started = false;
    // 남은 것을 돌리지 않는다. 까닭은 why다.
    bool stopped = false;
    bool removed = false; // 도는 중에 뺐다. 끝나면 지운다
    NetRpcDrop why = NetRpcDrop::None;
};

// 항목 하나를 어떻게 할지다.
struct NetServerRpcs::Judged {
    NetRpcDrop drop = NetRpcDrop::None;
    // 지금은 받을 수 없다. 상대가 다시 보낸다. 신뢰 RPC에만 있다.
    bool retry = false;
    bool flood = false;
    bool noted = false; // 받은 빈도에 세었다. rate와 cost가 있다
    uint32 rate = 0;
    uint32 cost = 0;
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

NetServerRpcs::NetServerRpcs(const NetServerReplication& replication, ObjectRegistry& registry,
                             const ObjectAccessContext& access, NetServerRpcHost& host,
                             const NetServerRpcsDesc& desc) noexcept
    : replication_(&replication), registry_(&registry), access_(access), host_(&host),
      placed_(desc.placed), stats_(desc.stats), settings_(desc.settings),
      connections_(NetAllocator()), queue_(NetAllocator()) {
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

Result<void> NetServerRpcs::AddConnection(uint32 connection) noexcept {
    RequireIdle();
    if (connection == 0 || FindConnection(connection) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<Connection>::TryMake(NetAllocator(), connection, settings_);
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
            CountDrop(gone.why);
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

void NetServerRpcs::CountDrop(NetRpcDrop why) noexcept {
    CountRpcDrop(stats_, NetRpcStage::Receive, why);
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

NetFrameOutcome NetServerRpcs::ReadFrame(uint32 connection, NetBitReader& reader, uint64 nowNs,
                                         uint64 serverTick) noexcept {
    RequireIdle();
    const NetRpcHeader header = ReadRpcHeader(reader);
    if (reader.HasFailed()) {
        return NetFrameOutcome::Rejected;
    }

    // World를 바꾸는 동안 엇갈린 것이다. 그 World의 객체는 이제 없다.
    if (header.worldEpoch != (replication_->WorldEpoch() & NetWorldEpochMask)) {
        if (stats_ != nullptr) {
            stats_->Add(StatRpcEpochSkipped);
        }

        return NetFrameOutcome::Accepted;
    }

    if (header.indexBits != replication_->IndexBits()) {
        return NetFrameOutcome::Rejected;
    }

    Connection* from = FindConnection(connection);
    if (from == nullptr || from->stopped) {
        return NetFrameOutcome::Accepted;
    }

    reading_ = true;
    NetFrameOutcome outcome = NetFrameOutcome::Accepted;
    if (!from->started) {
        CountDrop(NetRpcDrop::NotStarted);
        if (stats_ != nullptr) {
            stats_->Add(StatRpcReceived);
        }

        host_->OnViolation(connection, {}, "sends RPCs before it has started");
    } else if (!TryPrepare()) {
        outcome = NetFrameOutcome::Retry;
    } else {
        while (outcome == NetFrameOutcome::Accepted && !from->stopped && reader.ReadBool()) {
            const NetRpcItem item =
                ReadRpcItem(reader, header.indexBits, replication_->MaxObjects());
            outcome = reader.HasFailed() ? NetFrameOutcome::Rejected
                                         : ReadItem(*from, item, reader, nowNs, serverTick);
        }

        if (outcome == NetFrameOutcome::Accepted && !from->stopped) {
            reader.AlignToByte();
            outcome = reader.HasFailed() || reader.RemainingBits() != 0 ? NetFrameOutcome::Rejected
                                                                        : outcome;
        }
    }

    reading_ = false;
    EraseRemoved();
    PublishGauges();
    return outcome;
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

    const NetRpcPeer peer = replication_->RpcPeerOf(from.id, item.object);
    if (!MayCall(peer) || peer.stream != item.stream) {
        // 순번을 적지 않는다. 지금 흐름의 것이 아니다.
        count(StatRpcReceived);
        CountDrop(MayCall(peer) ? NetRpcDrop::StaleEpoch : NetRpcDrop::NoObject);
        return NetFrameOutcome::Accepted;
    }

    const auto postpone = [&](const Judged& judged) noexcept {
        if (judged.noted) {
            from.rates.ForgetReceived(judged.rate, judged.cost);
        }

        count(StatRpcRetried);
        return NetFrameOutcome::Retry;
    };

    Stream* stream = nullptr;
    uint32 ahead = 0;
    if (item.reliable) {
        stream = OpenStream(from, item.object, item.stream);
        if (stream == nullptr) {
            return postpone({});
        }

        const int32 offset = NetRpcSequenceOffset(stream->expected, item.sequence);
        const auto sequence = static_cast<uint16>(stream->expected + offset);
        if (offset < 0 || stream->FindHeld(sequence) < stream->held.Size()) {
            count(StatRpcDuplicate);
            return NetFrameOutcome::Accepted;
        }

        ahead = static_cast<uint32>(offset);
    }

    Judged judged;
    if (item.live) {
        judged = Judge(from, item, peer, arguments, ahead != 0, nowNs);
        if (judged.call) {
            judged.call->serverTick = serverTick;
        }
    }

    if (judged.retry) {
        return postpone(judged);
    }

    if (stream != nullptr) {
        if (!TryAccept(from, *stream, ahead, judged.call)) {
            return postpone(judged);
        }
    } else if (judged.call) {
        if (queue_.TryEnsureCapacity(queue_.Size() + 1)) {
            Enqueue(from, Move(judged.call));
        } else {
            judged.Refuse(NetRpcDrop::NoMemory);
        }
    }

    count(StatRpcReceived);
    if (!item.live) {
        count(StatRpcEmpty);
    }

    if (judged.drop != NetRpcDrop::None) {
        CountDrop(judged.drop);
    }

    // 알림은 순번을 적은 뒤다. 연결을 닫을 수 있다.
    if (judged.flood) {
        from.Stop(NetRpcDrop::CallerGone);
        host_->OnFlood(from.id, judged.rpc);
    } else if (judged.drop == NetRpcDrop::Violation) {
        host_->OnViolation(from.id, judged.rpc, judged.violation);
    }

    return NetFrameOutcome::Accepted;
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
    if (!peer.owned) {
        // 소유가 아님을 확인한 뒤에 보낸 것이면 엇갈린 것일 수 없다.
        if (peer.roleConfirmed) {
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
    judged.rpc = schema.Name();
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
    judged.flood = from.rates.NoteReceived(judged.rate, judged.cost, nowNs);
    // 신뢰 RPC의 빈도는 돌릴 때 본다.
    if (judged.flood || (!item.reliable && !from.rates.TryTake(judged.rate, judged.cost, nowNs))) {
        judged.Refuse(NetRpcDrop::Rate);
        return judged;
    }

    // 비어 있으면 크기와 무관하게 하나는 받는다. 앞의 것을 기다리지 않는 것은 붙잡는 상한에 걸리지
    // 않는다. 그것이 와야 붙잡은 것이 풀린다.
    const usize bytes = judged.cost + schema.arguments->StateSize();
    const bool full = waits ? from.heldBytes != 0 && from.heldBytes + bytes > MaxHeldBytes
                            : from.queued >= MaxQueuedCalls ||
                                  (from.queued != 0 && from.queuedBytes + bytes > MaxQueuedBytes);
    if (full) {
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
    ReadCall(from, item, schema, reader, judged);
    return judged;
}

void NetServerRpcs::ReadCall(Connection& from, const NetRpcItem& item, const NetRpcSchema& schema,
                             const NetBitReader& reader, Judged& judged) noexcept {
    NetBitReader arguments = reader;
    references_->Begin(from.id, judged.call->placed);
    const auto read =
        judged.call->arguments.TryRead(schema, arguments, {.references = references_.Get()});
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

bool NetServerRpcs::TryAccept(Connection& from, Stream& stream, uint32 ahead,
                              UniquePtr<Call>& call) noexcept {
    if (ahead != 0) {
        if (!stream.held.TryEnsureCapacity(stream.held.Size() + 1)) {
            return false;
        }

        from.heldBytes += call ? call->bytes : 0;
        heldCount_ += call ? 1 : 0;
        return stream.held
            .TryPushBack(
                Held{.sequence = static_cast<uint16>(stream.expected + ahead), .call = Move(call)})
            .IsOk();
    }

    if (!queue_.TryEnsureCapacity(queue_.Size() + 1 + stream.held.Size())) {
        return false;
    }

    if (call) {
        Enqueue(from, Move(call));
    }

    ++stream.expected;
    for (usize at = stream.FindHeld(stream.expected); at < stream.held.Size();
         at = stream.FindHeld(stream.expected)) {
        if (UniquePtr<Call> ready = Move(stream.held[at].call)) {
            from.heldBytes -= ready->bytes;
            --heldCount_;
            Enqueue(from, Move(ready));
        }

        (void)stream.held.TryRemoveAtSwap(at);
        ++stream.expected;
    }

    return true;
}

void NetServerRpcs::Enqueue(Connection& from, UniquePtr<Call> call) noexcept {
    ++from.queued;
    from.queuedBytes += call->bytes;
    if (!queue_.TryPushBack(Move(call))) {
        platform::Fatal("a received RPC had no reserved place in the queue");
    }
}

void NetServerRpcs::DropHeld(Connection& from, Stream& stream, NetRpcDrop why) noexcept {
    for (const Held& held : stream.held) {
        if (held.call) {
            from.heldBytes -= held.call->bytes;
            --heldCount_;
            CountDrop(why);
        }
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
        Call& call = *queue_[at];
        Connection& from = *FindConnection(call.connection);
        if (Execute(from, call, nowNs)) {
            --from.queued;
            from.queuedBytes -= call.bytes;
            queue_[at].Reset();
            continue;
        }

        if (kept != at) {
            queue_[kept] = Move(queue_[at]);
        }

        ++kept;
    }

    (void)queue_.TryRemoveAt(kept, queue_.Size() - kept);
    SweepStreams();
    running_ = false;
    EraseRemoved();
    PublishGauges();
}

bool NetServerRpcs::Execute(Connection& from, Call& call, uint64 nowNs) noexcept {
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

    if (why != NetRpcDrop::None) {
        CountDrop(why);
        return true;
    }

    Stream* stream = nullptr;
    if (call.reliable) {
        UniquePtr<Stream>* found = from.streams.Find(call.target.object.Index());
        stream = found != nullptr ? found->Get() : nullptr;
        if (stream != nullptr && stream->blockedRun == runs_) {
            return false; // 같은 객체의 앞의 것이 남았다
        }

        if (!from.rates.TryTake(call.rate, call.cost, nowNs)) {
            if (!call.deferred && stats_ != nullptr) {
                stats_->Add(StatRpcDeferredRate);
            }

            call.deferred = true;
            if (stream != nullptr) {
                stream->blockedRun = runs_;
            }

            return false;
        }
    }

    bool later = false;
    why = Invoke(from, call, sender, later);
    if (later && call.reliable) {
        from.rates.Return(call.rate, call.cost);
        if (stream != nullptr) {
            stream->blockedRun = runs_;
        }

        return false;
    }

    if (why != NetRpcDrop::None) {
        CountDrop(why);
    } else if (stats_ != nullptr) {
        stats_->Add(StatRpcExecuted);
    }

    return true;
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
                                         .fromNetwork = true,
                                         .connection = sender.connection,
                                         .caller = sender.player});
    const auto allowed = frame.Validate(*registry_, access_, call.object);
    if (!allowed) {
        return NetRpcDrop::NoObject;
    }

    if (!allowed.Value()) {
        from.Stop(NetRpcDrop::CallerGone);
        host_->OnValidationFailed(from.id, call.Schema().Name());
        return NetRpcDrop::ValidationFailed;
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
        if (MayCall(replication_->RpcPeerOf(from->id, stream->object))) {
            return false;
        }

        DropHeld(*from, *stream, NetRpcDrop::NoObject);
        return true;
    });
}

} // namespace rocks::net
