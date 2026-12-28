#include "NetReplicationLog.h"
#include "NetRpcArguments.h"
#include "NetRpcHold.h"
#include "NetRpcNameCounts.h"
#include "NetRpcOutboxTarget.h"
#include "NetRpcReferences.h"
#include "NetRpcWire.h"
#include "NetStateWire.h"

#include <Core/Containers/HashMap.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetTransport/NetPacketWriter.h>

namespace rocks::net {
namespace {

constexpr uint32 EpochShift = 16;
// 없어지는 객체의 RPC를 잃었다는 경고의 간격이다.
constexpr uint64 CutWarningNs = 1'000'000'000;
static_assert(NetObjectId::IndexBits <= NetPacketItem::IdBits);
// 흐름 안의 두 RPC가 같은 순번을 갖지 않는다.
static_assert(NetRpcOutbox::MaxStreamCalls < (uint32{1} << 16));

NetPacketItem ItemOf(NetObjectId object, uint16 sequence, uint8 epoch) noexcept {
    return NetPacketItem{.kind = NetRpcItemKind,
                         .id = object.Index(),
                         .first = uint32{sequence} | uint32{epoch} << EpochShift,
                         .second = object.Generation()};
}

} // namespace

// 호출 하나다. 받을 연결이 함께 쓰고 바뀌지 않는다.
struct NetRpcOutbox::Call {
    explicit Call(Allocator& allocator) noexcept : bits(allocator), targets(allocator) {
    }

    StringView Name() const noexcept {
        return type->Rpcs()[number].FullName();
    }

    SharedPtr<const NetTypeSchema> type;
    Array<uint8> bits; // 인자의 bit다
    // 신뢰 RPC의 인자가 번호로 가리키는 다른 객체다.
    Array<NetObjectReference> targets;
    uint32 length = 0;
    uint32 part = 0; // NetObjectReference::part
    uint8 number = 0;
    bool reliable = false;
    uint64 calledNs = 0;
};

struct NetRpcOutbox::Entry {
    bool IsLive() const noexcept {
        return static_cast<bool>(call);
    }

    SharedPtr<const Call> call; // null이면 빈 순번이다
    uint16 sequence = 0;
    bool waited = false; // 비신뢰 RPC가 송신 패스 하나를 지났다
    bool inFlight = false;
    bool sent = false; // 한 번이라도 실었다
    // 인자가 가리키는 객체를 더 기다리지 않는다. 신뢰 RPC만 본다.
    bool cleared = false;
};

NetRpcItem NetRpcOutbox::ItemFor(const Entry& entry, bool reliable) noexcept {
    NetRpcItem item{.reliable = reliable, .live = entry.IsLive(), .sequence = entry.sequence};
    if (entry.IsLive()) {
        item.part = entry.call->part;
        item.number = entry.call->number;
        item.length = entry.call->length;
    }

    return item;
}

// 회차는 복제의 기록에 있다(Record::stream).
struct NetRpcOutbox::Stream {
    explicit Stream(uint32 slot) noexcept
        : index(slot), reliable(NetAllocator()), unreliable(NetAllocator()) {
    }

    bool IsEmpty() const noexcept {
        return reliable.IsEmpty() && unreliable.IsEmpty();
    }

    // 창 안에 있고 가는 중이 아닌 것을 앞에서부터 본다. visit가 거짓을 내면 멈춘다.
    template <class Visit>
    void VisitReady(Visit&& visit) const noexcept {
        for (uint32 at = 0; at < reliable.Size(); ++at) {
            const auto ahead = static_cast<uint16>(reliable[at].sequence - reliable[0].sequence);
            if (ahead >= NetRpcWindow) {
                return; // 앞의 것이 확정돼야 간다
            }

            if (reliable[at].IsLive() && !reliable[at].cleared) {
                return; // 인자가 가리키는 객체를 기다린다. 뒤의 것도 순서를 지킨다
            }

            if (!reliable[at].inFlight && !visit(at)) {
                return;
            }
        }
    }

    bool IsReady() const noexcept {
        bool ready = !unreliable.IsEmpty();
        VisitReady([&](uint32) noexcept {
            ready = true;
            return false;
        });
        return ready;
    }

    uint32 index; // 복제의 자리다
    uint16 next = 0;
    // 확정되지 않은 것이다. 순번 순서다.
    Array<Entry> reliable;
    Array<Entry> unreliable; // 부른 순서다
    usize bytes = 0;         // reliable의 인자의 byte 수
    bool warned = false;     // 상한의 절반을 넘은 것을 알렸다
    bool listed = false;     // Peer::busy에 있다
    uint8 crowded = 0;       // 필드에 이어서 밀린 정도다(NoteCrowded)
    bool waiting = false;    // cleared가 아닌 것이 있다
    bool sealed = false;     // 객체가 없어진다. 파괴 레코드가 나른다
    bool ended = false;      // 상대가 이 흐름을 더 받지 않는다. 다시 쓰면 풀린다
};

struct NetRpcOutbox::Peer {
    explicit Peer(uint32 connection) noexcept
        : number(connection), streams(NetAllocator()), busy(NetAllocator()) {
    }

    uint32 number;
    // 기록이 있는 동안 남는다. 다음 순번을 잊으면 받는 쪽이 새것을 중복으로 본다.
    HashMap<uint32, UniquePtr<Stream>> streams;
    // 내용이 있을 수 있는 흐름이다. BeginPass가 이것만 훑는다.
    Array<Stream*> busy;
    usize pendingBytes = 0;
    bool warned = false;
    NetRpcOutboxFailure failure = NetRpcOutboxFailure::None;
};

// 연결 하나가 호출 하나를 받는지다.
enum class NetRpcOutbox::Receiver : uint8 {
    No,
    Yes,
    Blocked, // 받아야 하지만 객체가 너무 커서 가지 못한다
};

NetRpcOutbox::NetRpcOutbox(NetServerReplication& replication, ObjectRegistry& registry,
                           const ObjectAccessContext& access, NetPlacedDirectory* placed) noexcept
    : replication_(&replication), registry_(&registry), access_(access), placed_(placed),
      peers_(NetAllocator()), written_(NetAllocator()) {
}

NetRpcOutbox::~NetRpcOutbox() {
    End();
}

void NetRpcOutbox::End() noexcept {
    replication_->RequireNotSending();
    EndHeld(NetRpcDrop::WorldEnded);
    for (const UniquePtr<Peer>& peer : peers_) {
        if (peer) {
            peer->streams.ForEach([&](const uint32&, UniquePtr<Stream>& stream) noexcept {
                Empty(*peer, *stream, NetRpcDrop::WorldEnded);
                MarkReady(*peer, *stream);
            });
        }
    }
}

Result<void> NetRpcOutbox::TryInitialize() noexcept {
    auto made = UniquePtr<NetRpcSharedReferences>::TryMake(NetAllocator(), *replication_,
                                                           *registry_, access_, placed_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    references_ = Move(made.Value());
    auto hold = UniquePtr<NetRpcHold>::TryMake(NetAllocator());
    if (!hold) {
        return Result<void>::Failure(hold.Error());
    }

    hold_ = Move(hold.Value());
    return written_.TryReserve(NetMaxPacketItems);
}

void NetRpcOutbox::Configure(const NetRpcSettings& settings, NetStatBlock* stats) noexcept {
    settings_ = settings;
    stats_ = stats;
}

void NetRpcOutbox::CountDrop(NetRpcDrop why, uint64 count) const noexcept {
    CountRpcDrop(stats_, NetRpcStage::Send, why, count);
}

NetRpcOutbox::Peer* NetRpcOutbox::FindPeer(uint32 connection) const noexcept {
    return connection != 0 && connection <= peers_.Size() ? peers_[connection - 1].Get() : nullptr;
}

NetRpcOutbox::Stream* NetRpcOutbox::FindStream(uint32 connection, uint32 index) const noexcept {
    Peer* peer = FindPeer(connection);
    UniquePtr<Stream>* stream = peer != nullptr ? peer->streams.Find(index) : nullptr;
    return stream != nullptr ? stream->Get() : nullptr;
}

Result<void> NetRpcOutbox::TryAddPeer(uint32 connection) noexcept {
    if (connection > peers_.Size()) {
        if (auto grown = peers_.TryResize(connection); !grown) {
            return grown;
        }
    }

    auto made = UniquePtr<Peer>::TryMake(NetAllocator(), connection);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    peers_[connection - 1] = Move(made.Value());
    return Result<void>::Success();
}

void NetRpcOutbox::RemovePeer(uint32 connection) noexcept {
    Peer& peer = *FindPeer(connection);
    peer.streams.ForEach([&](const uint32&, UniquePtr<Stream>& stream) noexcept {
        Empty(peer, *stream, NetRpcDrop::Disconnected);
    });
    peers_[connection - 1].Reset();
}

NetRpcOutbox::Target NetRpcOutbox::FindTarget(ObjectHandle object, uint32 rpc) const noexcept {
    Target target;
    target.drop = NetRpcDrop::NotRegistered;
    target.reference = replication_->FindReference(object);
    const NetObjectPart* part =
        target.reference.IsNull() ? nullptr : replication_->PartOf(target.reference);
    if (part != nullptr) {
        // 딸린 것은 두 쪽이 저마다 움직인다. 만들기와 없애기만 보낸다(6.59절).
        const NetObjectId id = target.reference.object;
        if (replication_->IsCompanion(id)) {
            return target;
        }

        target.type = replication_->Table().At(part->schema);
        target.root = replication_->Parts(id)[0].object;
        target.ready = IsJudged(id);
        target.rooted = target.ready;
    } else {
        target.root = host_ != nullptr ? host_->PendingRootOf(object) : ObjectHandle{};
        const auto type = target.root.IsNull() ? Result<TypeLease>::Failure(ErrorCode::NotFound)
                                               : registry_->AcquireType(access_, object);
        const uint32 schema =
            type ? replication_->Table().Find(type.Value().Id()) : NetSchemaTable::NotFound;
        if (schema == NetSchemaTable::NotFound) {
            return target;
        }

        target.type = replication_->Table().At(schema);
        const NetObjectId root = replication_->Find(target.root);
        target.rooted = !root.IsNull() && IsJudged(root);
    }

    if (rpc >= target.type->Rpcs().Size()) {
        return target; // 받는 쪽도 이 타입으로 안다. 여기에 없는 것은 부를 수 없다
    }

    target.drop = target.type->Rpcs()[rpc].Net().target == RpcTarget::Server ? NetRpcDrop::WrongSide
                                                                             : NetRpcDrop::None;
    return target;
}

bool NetRpcOutbox::IsJudged(NetObjectId object) const noexcept {
    const NetStateRef state = replication_->StateOf(replication_->Parts(object)[0]);
    return state.IsValid() && replication_->store_.Creation(state) != NetRevisionPending;
}

NetRpcDrop NetRpcOutbox::MissingAudience(const Target& target, uint32 rpc) const noexcept {
    const FunctionNetMeta& net = target.type->Rpcs()[rpc].Net();
    const uint32 index = target.reference.object.Index();
    if (net.target == RpcTarget::OwnerClient && replication_->slots_[index].owner == 0) {
        return NetRpcDrop::NoOwner;
    }

    for (uint32 number = 1; number <= peers_.Size(); ++number) {
        if (ReceiverOf(number, index, net) != Receiver::No) {
            return NetRpcDrop::None;
        }
    }

    return NetRpcDrop::NoRecipient;
}

NetRpcOutbox::Receiver NetRpcOutbox::ReceiverOf(uint32 connection, uint32 index,
                                                const FunctionNetMeta& net) const noexcept {
    const Peer* peer = FindPeer(connection);
    const NetServerReplication::Connection* known = replication_->ConnectionOf(connection);
    if (peer == nullptr || known == nullptr || peer->failure != NetRpcOutboxFailure::None) {
        return Receiver::No;
    }

    const NetServerReplication::Slot& slot = replication_->slots_[index];
    const bool owns = slot.owner == connection;
    if (net.target == RpcTarget::OwnerClient ? !owns : owns && net.skipOwner) {
        return Receiver::No;
    }

    const NetServerReplication::Record* record = NetServerReplication::FindRecord(*known, index);
    if (record == nullptr || record->paused) {
        return Receiver::No;
    }

    const bool binding = record->state == NetRecordState::Binding;
    if (binding ? record->end != NetServerReplication::NotEnded ||
                      !replication_->Reaches(slot, connection)
                : record->state != NetRecordState::Creating &&
                      record->state != NetRecordState::Present) {
        return Receiver::No;
    }

    return record->blocked ? Receiver::Blocked : Receiver::Yes;
}

NetRpcDrop NetRpcOutbox::Check(ObjectHandle object, uint32 rpc) const noexcept {
    const Target target = FindTarget(object, rpc);
    return target.drop == NetRpcDrop::None && target.ready && hold_->Find(target.root) == nullptr
               ? MissingAudience(target, rpc)
               : target.drop;
}

NetRpcSubmit NetRpcOutbox::Submit(ObjectHandle object, uint32 rpc,
                                  Span<const void* const> arguments, uint64 nowNs) noexcept {
    replication_->RequireNotSending();
    nowNs_ = nowNs;
    const Target target = FindTarget(object, rpc);
    if (target.drop != NetRpcDrop::None) {
        return {.drop = target.drop};
    }

    // 같은 루트의 앞의 것이 기다리면 뒤에 선다.
    const bool direct = target.ready && hold_->Find(target.root) == nullptr;
    if (direct) {
        if (const NetRpcDrop missing = MissingAudience(target, rpc); missing != NetRpcDrop::None) {
            return {.drop = missing};
        }
    }

    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    NetRpcArguments values;
    NetRpcLiterals literals;
    references_->Begin(stats_, literals);
    StringView failed;
    if (auto taken =
            values.TryCapture(schema, arguments, {.references = references_.Get()}, failed);
        !taken) {
        if (taken.Error() != ErrorCode::OutOfMemory) {
            return {.drop = NetRpcDrop::BadArgument, .parameter = failed, .error = taken.Error()};
        }

        if (target.ready && schema.Net().reliable) {
            FailReceivers(target, schema);
        }

        return {.drop = NetRpcDrop::NoMemory};
    }

    return direct && literals.unregistered.IsEmpty()
               ? Deliver(target, rpc, values, literals, nowNs)
               : Hold(target, object, rpc, Move(values), Move(literals), nowNs);
}

NetRpcSubmit NetRpcOutbox::Deliver(const Target& target, uint32 rpc, const NetRpcArguments& values,
                                   NetRpcLiterals& literals, uint64 calledNs) noexcept {
    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    const FunctionNetMeta& net = schema.Net();
    SharedPtr<const Call> call;
    if (const NetRpcSubmit encoded = Encode(target, rpc, values, literals, calledNs, call);
        encoded.drop != NetRpcDrop::None) {
        if (encoded.drop == NetRpcDrop::NoMemory && net.reliable) {
            FailReceivers(target, schema);
        }

        return encoded;
    }

    const uint32 index = target.reference.object.Index();
    bool added = false;
    for (uint32 number = 1; number <= peers_.Size(); ++number) {
        const Receiver receiver = ReceiverOf(number, index, net);
        if (receiver == Receiver::No) {
            continue;
        }

        if (stats_ != nullptr) {
            stats_->Add(StatRpcEnqueued);
        }

        if (receiver == Receiver::Blocked) {
            CountDrop(NetRpcDrop::ObjectTooLarge);
            continue;
        }

        added = true;
        Add(*FindPeer(number), index, call);
    }

    if (added) {
        // 저장된 그대로라 보내지 않던 객체면 받는 쪽이 회차를 모른다. 이제 보낸다.
        replication_->NoteTouch(index, NetTouch::Rpc);
    }

    return {};
}

NetRpcSubmit NetRpcOutbox::Encode(const Target& target, uint32 rpc, const NetRpcArguments& values,
                                  NetRpcLiterals& literals, uint64 calledNs,
                                  SharedPtr<const Call>& out) noexcept {
    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    references_->Begin(stats_, literals);
    references_->NoteUnregistered(literals);
    Call call(NetAllocator());
    uint8 encoded[NetGuaranteedContentBytes];
    NetBitWriter writer{Span<uint8>(encoded)};
    references_->CollectTargets(schema.Net().reliable ? &call.targets : nullptr);
    values.Write(writer, {.references = references_.Get()});
    const bool lost = references_->HasLostTarget();
    references_->CollectTargets(nullptr);
    if (writer.HasOverflowed() || writer.BitPosition() > NetStateRpcMaxArgumentBits) {
        return {.drop = NetRpcDrop::TooLarge};
    }

    // 자기의 것은 이 RPC를 싣는 레코드가 먼저 알린다.
    for (usize at = call.targets.Size(); at-- != 0;) {
        if (call.targets[at].object == target.reference.object) {
            (void)call.targets.TryRemoveAtSwap(at);
        }
    }

    call.type = target.type;
    call.length = static_cast<uint32>(writer.BitPosition());
    call.part = target.reference.part;
    call.number = static_cast<uint8>(rpc);
    call.reliable = schema.Net().reliable;
    call.calledNs = calledNs;
    if (lost || !call.bits.TryAppend(writer.View())) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    auto made = SharedPtr<Call>::TryMake(NetAllocator(), Move(call));
    if (!made) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    out = Move(made.Value());
    return {};
}

void NetRpcOutbox::FailCall(ObjectHandle object, uint32 rpc) noexcept {
    const Target target = FindTarget(object, rpc);
    if (target.drop == NetRpcDrop::None && target.ready &&
        target.type->Rpcs()[rpc].Net().reliable) {
        FailReceivers(target, target.type->Rpcs()[rpc]);
    }
}

// 도착을 약속한 것을 조용히 잃지 않는다.
void NetRpcOutbox::FailReceivers(const Target& target, const NetRpcSchema& schema) noexcept {
    const uint32 index = target.reference.object.Index();
    for (uint32 number = 1; number <= peers_.Size(); ++number) {
        if (ReceiverOf(number, index, schema.Net()) == Receiver::Yes) {
            FailMemory(*FindPeer(number), schema.FullName());
        }
    }
}

void NetRpcOutbox::FailMemory(Peer& peer, StringView name) noexcept {
    peer.failure = NetRpcOutboxFailure::Memory;
    Log::Error(LogNetRepl,
               "There is no memory to keep the reliable RPC {Rpc} for connection {Connection}, and "
               "the connection must close",
               name, peer.number);
}

NetRpcOutbox::Stream* NetRpcOutbox::OpenStream(Peer& peer, uint32 index) noexcept {
    Stream* stream = nullptr;
    if (UniquePtr<Stream>* known = peer.streams.Find(index)) {
        stream = known->Get();
    } else {
        auto made = UniquePtr<Stream>::TryMake(NetAllocator(), index);
        if (!made) {
            return nullptr;
        }

        stream = made.Value().Get();
        if (!peer.streams.Insert(index, Move(made.Value()))) {
            return nullptr;
        }
    }

    if (!stream->listed) {
        if (!peer.busy.TryPushBack(stream)) {
            return nullptr;
        }

        stream->listed = true;
    }

    stream->ended = false;
    return stream;
}

void NetRpcOutbox::Add(Peer& peer, uint32 index, const SharedPtr<const Call>& call) noexcept {
    Stream* stream = OpenStream(peer, index);
    NetRpcDrop drop = NetRpcDrop::NoMemory;
    if (stream != nullptr) {
        if (call->reliable) {
            drop = AddReliable(peer, *stream, call);
        } else if (stream->unreliable.TryPushBack(Entry{.call = call})) {
            drop = NetRpcDrop::None;
            if (stream->unreliable.Size() > MaxUnreliable) {
                (void)stream->unreliable.TryRemoveAt(0);
                CountDrop(NetRpcDrop::UnreliableExpired);
            }
        }
    }

    if (drop != NetRpcDrop::None) {
        CountDrop(drop);
        if (drop == NetRpcDrop::NoMemory && call->reliable) {
            FailMemory(peer, call->Name());
        }

        return;
    }

    MarkReady(peer, *stream);
    replication_->Refresh(*replication_->ConnectionOf(peer.number), index);
}

NetRpcDrop NetRpcOutbox::AddReliable(Peer& peer, Stream& stream,
                                     const SharedPtr<const Call>& call) noexcept {
    const usize bytes = call->bits.Size();
    if (stream.reliable.Size() >= MaxStreamCalls || stream.bytes + bytes > MaxStreamBytes ||
        peer.pendingBytes + bytes > settings_.maxPendingBytes) {
        peer.failure = NetRpcOutboxFailure::Overflow;
        StringBuilder<> pending(NetAllocator());
        (void)DescribePending(peer.number, pending);
        Log::Error(LogNetRepl,
                   "Too many reliable RPCs wait for connection {Connection}. {Rpc} of object "
                   "{Object} does not fit and the connection must close. Waiting: {Rpcs}",
                   peer.number, call->Name(), stream.index, pending.View());
        return NetRpcDrop::Disconnected;
    }

    const bool ready = !stream.waiting && !MustWait(peer.number, *call);
    if (!stream.reliable.TryPushBack(
            Entry{.call = call, .sequence = stream.next, .cleared = ready})) {
        return NetRpcDrop::NoMemory;
    }

    ++stream.next;
    stream.bytes += bytes;
    peer.pendingBytes += bytes;
    stream.waiting = !ready;
    if (stream.waiting &&
        (stream.reliable.Size() >= MaxStreamCalls / 2 || stream.bytes >= MaxStreamBytes / 2 ||
         peer.pendingBytes >= settings_.maxPendingBytes / 2)) {
        Clear(peer, stream, true);
        stream.warned = true; // 절반이 찬 것도 함께 알린다
        Log::Warning(LogNetRepl,
                     "Reliable RPCs of object {Object} waited for the objects in their arguments "
                     "and fill half of the limit. Connection {Connection} may get null for them. "
                     "The last one is {Rpc}",
                     stream.index, peer.number, call->Name());
    }

    WarnHalfFull(peer, stream, call->Name());
    return NetRpcDrop::None;
}

bool NetRpcOutbox::MustWait(uint32 connection, const Call& call) const noexcept {
    const NetServerReplication::Connection& known = *replication_->ConnectionOf(connection);
    for (const NetObjectReference& target : call.targets) {
        const NetObjectPart* part = replication_->PartOf(target);
        const uint32 index = target.object.Index();
        if (part == nullptr ||
            replication_->slots_[index].state != NetServerReplication::SlotState::Live) {
            continue;
        }

        if (!IsJudged(target.object)) {
            return true; // 연결마다의 기록은 첫 패스가 만든다
        }

        const NetServerReplication::Record* record = NetServerReplication::FindRecord(known, index);
        if (record == nullptr || record->paused || record->blocked) {
            continue;
        }

        if (record->state == NetRecordState::Creating ||
            (record->state == NetRecordState::Binding &&
             record->end == NetServerReplication::NotEnded &&
             replication_->Reaches(replication_->slots_[index], connection))) {
            return true;
        }

        // 실행 중에 더한 부분은 구성이 확정돼야 안다.
        if (record->state == NetRecordState::Present && part->serial != 0) {
            const NetStateRef state = replication_->StateOf(*part);
            if (!state.IsValid() || replication_->store_.Creation(state) > record->acked) {
                return true;
            }
        }
    }

    return false;
}

void NetRpcOutbox::Clear(const Peer& peer, Stream& stream, bool release) noexcept {
    stream.waiting = false;
    for (Entry& entry : stream.reliable) {
        if (!entry.IsLive() || entry.cleared) {
            continue;
        }

        if (!release && MustWait(peer.number, *entry.call)) {
            stream.waiting = true;
            return;
        }

        entry.cleared = true;
    }
}

void NetRpcOutbox::WarnHalfFull(Peer& peer, Stream& stream, StringView name) noexcept {
    const bool streamHalf = !stream.warned && (stream.reliable.Size() > MaxStreamCalls / 2 ||
                                               stream.bytes > MaxStreamBytes / 2);
    const bool wholeHalf = !peer.warned && peer.pendingBytes > settings_.maxPendingBytes / 2;
    if (!streamHalf && !wholeHalf) {
        return;
    }

    stream.warned = stream.warned || streamHalf;
    peer.warned = peer.warned || wholeHalf;
    StringBuilder<> pending(NetAllocator());
    (void)DescribePending(peer.number, pending);
    Log::Warning(
        LogNetRepl,
        "Reliable RPCs of {Scope} wait for connection {Connection} and fill more than half "
        "of the limit; the connection closes when it is full. The last one is {Rpc} of "
        "object {Object}. Waiting: {Rpcs}",
        streamHalf ? "one object" : "all objects", peer.number, name, stream.index, pending.View());
}

void NetRpcOutbox::ReleaseBytes(Peer& peer, Stream& stream, const Entry& entry) noexcept {
    const usize bytes = entry.IsLive() ? entry.call->bits.Size() : 0;
    stream.bytes -= bytes;
    peer.pendingBytes -= bytes;
}

void NetRpcOutbox::MarkReady(const Peer& peer, const Stream& stream) noexcept {
    NetServerReplication::RecordOf(*replication_->ConnectionOf(peer.number), stream.index).rpcs =
        stream.IsReady();
}

template <class Why>
bool NetRpcOutbox::DropWaiting(Peer& peer, Stream& stream, Why&& why) noexcept {
    bool changed = false;
    for (Entry& entry : stream.reliable) {
        // 가는 중인 것은 결말을 기다린다. 같은 순번이 두 내용으로 다니지 않는다.
        const NetRpcDrop drop =
            entry.inFlight || !entry.IsLive() ? NetRpcDrop::None : why(entry, *entry.call);
        if (drop != NetRpcDrop::None) {
            CountDrop(drop);
            ReleaseBytes(peer, stream, entry);
            entry.call = {};
            changed = true;
        }
    }

    for (usize at = 0; at < stream.unreliable.Size();) {
        const NetRpcDrop drop = why(stream.unreliable[at], *stream.unreliable[at].call);
        if (drop == NetRpcDrop::None) {
            ++at;
            continue;
        }

        CountDrop(drop);
        (void)stream.unreliable.TryRemoveAt(at);
        changed = true;
    }

    // 상대가 본 적이 없는 끝의 순번은 되돌린다. 빈 순번이 상한을 차지하지 않는다.
    while (!stream.reliable.IsEmpty() && !stream.reliable.Last().IsLive() &&
           !stream.reliable.Last().sent) {
        (void)stream.reliable.TryPopBack();
        --stream.next;
    }

    return changed;
}

void NetRpcOutbox::Empty(Peer& peer, Stream& stream, NetRpcDrop why) noexcept {
    uint64 live = stream.unreliable.Size();
    for (const Entry& entry : stream.reliable) {
        live += entry.IsLive() ? 1 : 0;
    }

    if (live != 0) {
        CountDrop(why, live);
    }

    peer.pendingBytes -= stream.bytes;
    stream.bytes = 0;
    stream.reliable.Clear();
    stream.unreliable.Clear();
    stream.waiting = false;
}

void NetRpcOutbox::Drop(uint32 connection, uint32 index, NetRpcDrop why) noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr) {
        return;
    }

    Peer& peer = *FindPeer(connection);
    Empty(peer, *stream, why);
    MarkReady(peer, *stream);
    stream->next = 0;
    stream->warned = false;
    stream->crowded = 0;
    stream->sealed = false;
    stream->ended = true;
    if (!stream->listed) {
        (void)peer.streams.Erase(index); // 아니면 BeginPass가 지운다
    }
}

void NetRpcOutbox::Suspend(uint32 connection, uint32 index, NetRpcDrop why) noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream != nullptr) {
        Peer& peer = *FindPeer(connection);
        (void)DropWaiting(peer, *stream, [&](const Entry&, const Call&) noexcept { return why; });
        MarkReady(peer, *stream);
    }
}

void NetRpcOutbox::Seal(uint32 index) noexcept {
    for (const UniquePtr<Peer>& peer : peers_) {
        Stream* stream = peer ? FindStream(peer->number, index) : nullptr;
        if (stream != nullptr && !stream->IsEmpty()) {
            SealStream(*peer, *stream);
            MarkReady(*peer, *stream);
        }
    }
}

void NetRpcOutbox::SealStream(Peer& peer, Stream& stream) noexcept {
    // 비신뢰 RPC는 싣지 않는다. 뒤의 빈 순번도 싣지 않는다.
    uint64 lost = stream.unreliable.Size();
    stream.unreliable.Clear();
    uint8 scratch[(NetRecordRpcMaxItemBits + NetBitsPerByte - 1) / NetBitsPerByte + 1];
    usize kept = 0;
    uint32 bits = 0;
    for (usize at = 0; at < stream.reliable.Size(); ++at) {
        const Entry& entry = stream.reliable[at];
        // 받는 쪽은 창 밖의 순번을 가릴 수 없다.
        if (static_cast<uint16>(entry.sequence - stream.reliable[0].sequence) >= NetRpcWindow) {
            break;
        }

        NetBitWriter writer{Span<uint8>(scratch)};
        WriteRecordRpc(writer, ItemFor(entry, true));
        bits +=
            static_cast<uint32>(writer.BitPosition()) + (entry.IsLive() ? entry.call->length : 0);
        if (bits > NetDestroyRpcBits) {
            break;
        }

        // 보낸 적이 있는 빈 순번 뒤의 것은 이미 도착해 이것을 기다리고 있을 수 있다.
        kept = entry.IsLive() || entry.sent ? at + 1 : kept;
    }

    NetRpcNameCounts names;
    uint64 cut = 0;
    // 버린 것 뒤의 것 가운데 이미 도착한 것이다. 받는 쪽이 앞을 기다리므로 이것도 돌지 않는다.
    const usize dropped = stream.reliable.Size() - kept;
    const usize behind =
        dropped != 0 ? static_cast<uint16>(stream.next - stream.reliable[kept].sequence) : 0;
    while (stream.reliable.Size() > kept) {
        const Entry& entry = stream.reliable.Last();
        if (entry.IsLive()) {
            names.Add(entry.call->Name());
            ++cut;
        }

        ReleaseBytes(peer, stream, entry);
        (void)stream.reliable.TryPopBack();
    }

    lost += cut;
    if (lost != 0) {
        CountDrop(NetRpcDrop::WithObject, lost);
    }

    if (cut != 0 && nowNs_ < nextCutWarningNs_) {
        quietCuts_ += cut;
    } else if (cut != 0) {
        StringBuilder<> text(NetAllocator());
        (void)names.Write(text);
        Log::Warning(LogNetRepl,
                     "Object {Object} was destroyed while more reliable RPCs waited than its last "
                     "record can carry. Connection {Connection} does not get the last {Count}: "
                     "{Rpcs}. {Arrived} later ones had arrived and do not run either. {Quiet} "
                     "others were lost this way since the last warning",
                     stream.index, peer.number, cut, text.View(), behind - dropped, quietCuts_);
        nextCutWarningNs_ = nowNs_ + CutWarningNs;
        quietCuts_ = 0;
    }

    for (Entry& entry : stream.reliable) {
        entry.cleared = true;
    }

    stream.waiting = false;
    stream.sealed = !stream.reliable.IsEmpty();
}

bool NetRpcOutbox::IsSealed(uint32 connection, uint32 index) const noexcept {
    const Stream* stream = FindStream(connection, index);
    return stream != nullptr && stream->sealed;
}

void NetRpcOutbox::WriteSealed(uint32 connection, uint32 index, uint8 number,
                               NetBitWriter& writer) const noexcept {
    // 앞의 레코드가 나른 것이 모두 도착했으면 비었다.
    const Stream* stream = FindStream(connection, index);
    const bool any = stream != nullptr && stream->sealed && !stream->reliable.IsEmpty();
    writer.WriteBool(any);
    if (!any) {
        return;
    }

    writer.WriteBits(number, NetRpcStreamBits);
    for (const Entry& entry : stream->reliable) {
        const NetRpcItem item = ItemFor(entry, true);
        WriteRecordRpc(writer, item);
        if (entry.IsLive()) {
            WriteRpcBits(writer, entry.call->bits.View(), item.length);
        }
    }

    writer.WriteBool(false);
}

bool NetRpcOutbox::CommitSealed(uint32 connection, uint32 index) noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr || !stream->sealed || stream->reliable.IsEmpty()) {
        return false;
    }

    uint64 resent = 0;
    for (Entry& entry : stream->reliable) {
        resent += entry.sent ? 1 : 0;
        entry.sent = true;
    }

    if (stats_ != nullptr) {
        stats_->Add(StatRpcResent, resent);
    }

    return true;
}

void NetRpcOutbox::ConfirmSealed(uint32 connection, uint32 index) noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr || !stream->sealed) {
        return;
    }

    uint64 confirmed = 0;
    for (const Entry& entry : stream->reliable) {
        confirmed += entry.IsLive() ? 1 : 0;
        ReleaseBytes(*FindPeer(connection), *stream, entry);
    }

    stream->reliable.Clear();
    if (stats_ != nullptr) {
        stats_->Add(StatRpcConfirmed, confirmed);
    }
}

bool NetRpcOutbox::HasCalls(uint32 connection, uint32 index) const noexcept {
    const Stream* stream = FindStream(connection, index);
    return stream != nullptr && !stream->IsEmpty();
}

void NetRpcOutbox::BeginPass(uint64 nowNs) noexcept {
    replication_->RequireNotSending();
    nowNs_ = nowNs;
    for (usize line = 0; line < hold_->Lines(); ++line) {
        DeliverHeld(hold_->At(line).root, nowNs, Release::None);
    }

    hold_->Trim();
    ReportHeld();
    const uint64 lifeNs = uint64{settings_.unreliableLifeMs} * 1'000'000;
    for (const UniquePtr<Peer>& entry : peers_) {
        if (!entry) {
            continue;
        }

        Peer& peer = *entry;
        for (usize at = peer.busy.Size(); at-- != 0;) {
            Stream& stream = *peer.busy[at];
            if (stream.IsEmpty()) {
                stream.listed = false;
                (void)peer.busy.TryRemoveAtSwap(at);
                if (stream.ended) {
                    (void)peer.streams.Erase(stream.index);
                }

                continue;
            }

            NetServerReplication::Connection& connection = *replication_->ConnectionOf(peer.number);
            const NetServerReplication::Slot& slot = replication_->slots_[stream.index];
            // 끝내는 중인 객체의 부분은 등록에서 이미 빠졌지만 받는 쪽에는 있다.
            const bool live = slot.state == NetServerReplication::SlotState::Live;
            const NetObjectId id(stream.index, slot.generation);
            const auto why = [&](const Entry& waiting, const Call& call) noexcept {
                if (live && replication_->PartOf({.object = id, .part = call.part}) == nullptr) {
                    return NetRpcDrop::PartGone;
                }

                return !call.reliable && waiting.waited && nowNs - call.calledNs >= lifeNs
                           ? NetRpcDrop::UnreliableExpired
                           : NetRpcDrop::None;
            };
            const bool changed = DropWaiting(peer, stream, why);
            for (Entry& waiting : stream.unreliable) {
                waiting.waited = true;
            }

            const bool waited = stream.waiting;
            if (waited) {
                Clear(peer, stream, false);
            }

            if (changed || waited) {
                MarkReady(peer, stream);
                // 다 비었으면 끝내는 객체를 이제 놓는다.
                replication_->Refresh(connection, stream.index);
            }
        }
    }
}

NetRpcOutbox::Batch NetRpcOutbox::Write(uint32 connection, uint32 index, NetBitWriter& writer,
                                        usize maxItems, uint32 tailBits) noexcept {
    Batch batch;
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr || stream->IsEmpty()) {
        return batch;
    }

    const auto take = [&](const Entry& entry, uint32 at, bool reliable) noexcept {
        if (written_.Size() == NetMaxPacketItems || (reliable && batch.count == maxItems)) {
            batch.left = true;
            return false;
        }

        const NetBitMark mark = writer.Mark();
        const NetRpcItem item = ItemFor(entry, reliable);
        WriteRecordRpc(writer, item);
        if (entry.IsLive()) {
            WriteRpcBits(writer, entry.call->bits.View(), item.length);
        }

        if (writer.HasOverflowed() || writer.RemainingBits() < tailBits) {
            writer.RollBack(mark);
            batch.left = true;
            batch.headLeft = batch.headLeft || (reliable && batch.count == 0);
            return false;
        }

        (void)written_.TryPushBack(Written{.stream = stream, .entry = at, .reliable = reliable});
        ++batch.count;
        return true;
    };

    stream->VisitReady([&](uint32 at) noexcept { return take(stream->reliable[at], at, true); });
    // 신뢰 RPC가 들어가지 않은 자리에도 작은 비신뢰 RPC는 들어갈 수 있다.
    for (uint32 at = 0; at < stream->unreliable.Size(); ++at) {
        if (!take(stream->unreliable[at], at, false)) {
            break;
        }
    }

    return batch;
}

void NetRpcOutbox::Track(uint32 connection, NetPacketWriter& packet, usize first) const noexcept {
    NetServerReplication::Connection& target = *replication_->ConnectionOf(connection);
    for (usize at = first; at < written_.Size(); ++at) {
        const Written& entry = written_[at];
        if (entry.reliable) {
            const uint32 index = entry.stream->index;
            const NetObjectId id(index, replication_->slots_[index].generation);
            packet.Track(ItemOf(id, entry.stream->reliable[entry.entry].sequence,
                                NetServerReplication::RecordOf(target, index).stream));
        }
    }
}

Result<void> NetRpcOutbox::TryListWritten(uint32 connection,
                                          Array<NetPacketItem>& out) const noexcept {
    NetServerReplication::Connection& target = *replication_->ConnectionOf(connection);
    for (const Written& entry : written_) {
        if (!entry.reliable) {
            continue;
        }

        const uint32 index = entry.stream->index;
        const NetObjectId id(index, replication_->slots_[index].generation);
        if (auto added =
                out.TryPushBack(ItemOf(id, entry.stream->reliable[entry.entry].sequence,
                                       NetServerReplication::RecordOf(target, index).stream));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool NetRpcOutbox::NoteCrowded(uint32 connection, uint32 index, bool alone) noexcept {
    constexpr uint8 Limit = 8;
    Stream& stream = *FindStream(connection, index);
    const auto after = static_cast<uint32>(stream.crowded + (alone ? Limit / 2 : 1));
    stream.crowded = static_cast<uint8>(after < Limit ? after : Limit);
    return stream.crowded == Limit;
}

void NetRpcOutbox::DropWritten(usize first) noexcept {
    (void)written_.TryResize(first);
}

void NetRpcOutbox::CommitWritten(uint32 connection) noexcept {
    uint64 resent = 0;
    uint64 unreliable = 0;
    for (const Written& written : written_) {
        Stream& stream = *written.stream;
        if (written.reliable) {
            Entry& entry = stream.reliable[written.entry];
            resent += entry.sent ? 1 : 0;
            entry.sent = true;
            entry.inFlight = true;
            stream.crowded = 0;
        } else {
            // 앞에서부터 실었다.
            (void)stream.unreliable.TryRemoveAt(0);
            ++unreliable;
        }
    }

    // 한 흐름의 것은 이어져 있다.
    const Stream* marked = nullptr;
    for (const Written& written : written_) {
        if (written.stream != marked) {
            marked = written.stream;
            MarkReady(*FindPeer(connection), *marked);
        }
    }

    written_.Clear();
    if (stats_ != nullptr) {
        stats_->Add(StatRpcResent, resent);
        stats_->Add(StatRpcUnreliableSent, unreliable);
    }
}

void NetRpcOutbox::OnItem(uint32 connection, const NetPacketItem& item, bool delivered) noexcept {
    const uint32 index = item.id;
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr) {
        return;
    }

    const NetServerReplication::Record& record =
        NetServerReplication::RecordOf(*replication_->ConnectionOf(connection), index);
    const NetObjectId id(index, replication_->slots_[index].generation);
    Peer& peer = *FindPeer(connection);
    for (usize at = 0; at < stream->reliable.Size(); ++at) {
        Entry& entry = stream->reliable[at];
        const NetPacketItem mine = ItemOf(id, entry.sequence, record.stream);
        if (!entry.inFlight || mine.first != item.first || mine.second != item.second) {
            continue;
        }

        entry.inFlight = false;
        if (delivered) {
            if (entry.IsLive() && stats_ != nullptr) {
                stats_->Add(StatRpcConfirmed);
            }

            ReleaseBytes(peer, *stream, entry);
            (void)stream->reliable.TryRemoveAt(at);
        } else if (entry.IsLive() && (record.paused || record.blocked)) {
            // 멈춘 동안 잃었다. 돌아와도 옛일이다.
            CountDrop(record.paused ? NetRpcDrop::OutOfScope : NetRpcDrop::ObjectTooLarge);
            ReleaseBytes(peer, *stream, entry);
            entry.call = {};
        }

        break;
    }

    MarkReady(peer, *stream);
}

NetRpcOutboxFailure NetRpcOutbox::FailureOf(uint32 connection) const noexcept {
    const Peer* peer = FindPeer(connection);
    return peer != nullptr ? peer->failure : NetRpcOutboxFailure::None;
}

usize NetRpcOutbox::PendingCalls(uint32 connection) const noexcept {
    const Peer* peer = FindPeer(connection);
    usize count = 0;
    for (usize at = 0; peer != nullptr && at < peer->busy.Size(); ++at) {
        count += peer->busy[at]->unreliable.Size();
        for (const Entry& entry : peer->busy[at]->reliable) {
            count += entry.IsLive() ? 1 : 0;
        }
    }

    return count;
}

Result<void> NetRpcOutbox::DescribePending(uint32 connection,
                                           StringBuilderBase& out) const noexcept {
    NetRpcNameCounts names;
    const Peer* peer = FindPeer(connection);
    for (usize at = 0; peer != nullptr && at < peer->busy.Size(); ++at) {
        for (const Entry& entry : peer->busy[at]->reliable) {
            if (entry.IsLive()) {
                names.Add(entry.call->Name());
            }
        }
    }

    return names.Write(out);
}

} // namespace rocks::net
