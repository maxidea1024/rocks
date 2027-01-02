#include "NetReplicationLog.h"
#include "NetRpcArguments.h"
#include "NetRpcHold.h"
#include "NetRpcNameCounts.h"
#include "NetRpcNotes.h"
#include "NetRpcOutboxStream.h"
#include "NetRpcOutboxTarget.h"
#include "NetRpcReferences.h"
#include "NetRpcWire.h"
#include "NetStateWire.h"
#include "NetStateWriter.h"

#include <Core/Containers/HashMap.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetTime.h>
#include <NetReplication/NetMessageSender.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateNotes.h>
#include <NetTransport/NetPacketWriter.h>
#include <Platform/Fatal.h>

namespace rocks::net {
namespace {

// 같은 까닭의 경고를 다시 내기까지의 간격이다.
constexpr uint64 CutWarningNs = 1'000'000'000;
// 흐름 안의 두 RPC가 같은 순번을 갖지 않는다.
static_assert(NetRpcOutbox::MaxStreamCalls < (uint32{1} << 16));

} // namespace

NetRpcItem NetRpcOutbox::ItemFor(const Entry& entry, bool reliable) noexcept {
    NetRpcItem item{.reliable = reliable, .live = entry.IsLive(), .sequence = entry.sequence};
    if (entry.IsLive()) {
        item.part = entry.call->part;
        item.number = entry.call->number;
        item.length = entry.call->length;
    }

    return item;
}

// 연결 하나가 호출 하나를 받는지다.
enum class NetRpcOutbox::Receiver : uint8 {
    No,
    Yes,
    Blocked, // 받아야 하지만 객체가 너무 커서 가지 못한다
};

NetRpcOutbox::NetRpcOutbox(NetServerReplication& replication, ObjectRegistry& registry,
                           const ObjectAccessContext& access, NetPlacedDirectory* placed) noexcept
    : replication_(&replication), registry_(&registry), access_(access), placed_(placed),
      peers_(NetAllocator()), scratch_(NetAllocator()), message_(NetAllocator()) {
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
    return Result<void>::Success();
}

void NetRpcOutbox::Configure(const NetRpcSettings& settings, NetStatBlock* stats) noexcept {
    settings_ = settings;
    stats_ = stats;
}

void NetRpcOutbox::CountDrop(NetRpcDrop why, const Peer& peer, uint32 index, const Call& call,
                             const uint16* sequence) noexcept {
    CountRpcDrop(stats_.Get(), NetRpcStage::Send, why);
    replication_->RpcMeter().AddDrop(call.Schema().function->id, NetRpcStage::Send, why);
    if (NetRpcLog& log = replication_->RpcLog(); log.IsOn()) {
        log.WriteDrop(
            "not sent", why,
            {.rpc = call.Name(),
             .object = {.object = NetObjectId(index, replication_->slots_[index].generation),
                        .part = call.part},
             .connection = replication_->LogNumberOf(peer.number),
             .hasSequence = sequence != nullptr,
             .sequence = sequence != nullptr ? *sequence : uint16{0}});
    }
}

void NetRpcOutbox::CountDrop(NetRpcDrop why, const Peer& peer, const Stream& stream,
                             const Entry& entry) noexcept {
    CountDrop(why, peer, stream.index, *entry.call,
              entry.call->reliable ? &entry.sequence : nullptr);
}

void NetRpcOutbox::LogCall(const Target& target, const NetRpcSchema& schema, const Call& call,
                           const NetRpcArguments& values, NetRpcLiterals& literals) noexcept {
    // 순번은 연결마다 다르다. 버림의 줄과 받는 쪽의 줄을 이것으로 잇는다.
    constexpr usize MaxShown = 8;
    StringBuilder<> to(NetAllocator());
    usize count = 0;
    for (const UniquePtr<Peer>& peer : peers_) {
        const Stream* stream =
            peer ? FindStream(peer->number, target.reference.object.Index()) : nullptr;
        if (stream == nullptr) {
            continue;
        }

        const Array<Entry>& entries = call.reliable ? stream->reliable : stream->unreliable;
        if (entries.IsEmpty() || entries.Last().call.Get() != &call || ++count > MaxShown) {
            continue;
        }

        to.AppendFormat("{}{}", count == 1 ? "" : ", ", replication_->LogNumberOf(peer->number));
        if (call.reliable) {
            to.AppendFormat(" (number {})", uint32{entries.Last().sequence});
        }
    }

    if (count > MaxShown) {
        to.AppendFormat(", {} more", count - MaxShown);
    }

    references_->Begin(stats_.Get(), literals);
    replication_->RpcLog().Write("called:", {.rpc = schema.FullName(),
                                             .object = target.reference,
                                             .receivers = to.View(),
                                             .arguments = &values,
                                             .references = references_.Get()});
}

void NetRpcOutbox::Count(const NetStat& stat, NetRpcTally what, const NetRpcSchema& rpc) noexcept {
    if (stats_) {
        stats_->Add(stat);
    }

    replication_->RpcMeter().Add(rpc.function->id, what);
}

void NetRpcOutbox::CountSent(const Entry& entry, const SentCounts& counts) const noexcept {
    if (entry.sent && counts.stats != nullptr) {
        counts.stats->Add(StatRpcResent); // 빈 순번도 다시 실은 것이다
    }

    if (!entry.IsLive()) {
        return;
    }

    const NetRpcMeter& meter = replication_->RpcMeter();
    const Guid& rpc = entry.call->Schema().function->id;
    meter.AddTo(*counts.rpcs, rpc, NetRpcTally::SentBytes, entry.call->bits.Size());
    if (entry.sent) {
        meter.AddTo(*counts.rpcs, rpc, NetRpcTally::Resent);
    }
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
        target.captured = IsCaptured(id);
        target.rooted = target.captured;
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
        target.rooted = !root.IsNull() && IsCaptured(root);
    }

    if (rpc >= target.type->Rpcs().Size()) {
        return target; // 받는 쪽도 이 타입으로 안다. 여기에 없는 것은 부를 수 없다
    }

    target.drop = target.type->Rpcs()[rpc].Net().target == RpcTarget::Server ? NetRpcDrop::WrongSide
                                                                             : NetRpcDrop::None;
    return target;
}

bool NetRpcOutbox::IsCaptured(NetObjectId object) const noexcept {
    const NetStateRef state = replication_->StateOf(replication_->Parts(object)[0]);
    return state.IsValid() && replication_->store_.Creation(state) != NetRevisionPending;
}

bool NetRpcOutbox::IsJudged(NetObjectId object) const noexcept {
    // 하나만 빠져도, 받을 연결이 없다고 쥔 신뢰 RPC를 버린다.
    return replication_->IsJudged(object.Index()) && IsCaptured(object);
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
    if (peer == nullptr || known == nullptr || peer->failure != NetRpcOutboxFailure::None ||
        replication_->HasFailed(connection)) {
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
                      !replication_->Reaches(index, connection)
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
    references_->Begin(stats_.Get(), literals);
    StringView failed;
    if (auto taken =
            values.TryCapture(schema, arguments, {.references = references_.Get()}, failed);
        !taken) {
        if (taken.Error() != ErrorCode::OutOfMemory) {
            return {.drop = NetRpcDrop::BadArgument, .parameter = failed, .error = taken.Error()};
        }

        if (target.captured && schema.Net().reliable) {
            FailReceivers(target, schema);
        }

        return {.drop = NetRpcDrop::NoMemory};
    }

    const CallTime called{.ns = nowNs, .watched = clock_.At(nowNs)};
    return direct && literals.unregistered.IsEmpty()
               ? Deliver(target, rpc, values, literals, called)
               : Hold(target, object, rpc, Move(values), Move(literals), called);
}

NetRpcSubmit NetRpcOutbox::Deliver(const Target& target, uint32 rpc, const NetRpcArguments& values,
                                   NetRpcLiterals& literals, const CallTime& called) noexcept {
    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    const FunctionNetMeta& net = schema.Net();
    SharedPtr<const Call> call;
    if (const NetRpcSubmit encoded = Encode(target, rpc, values, literals, called, call);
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

        Count(StatRpcEnqueued, NetRpcTally::Enqueued, schema);
        if (receiver == Receiver::Blocked) {
            CountDrop(NetRpcDrop::ObjectTooLarge, *FindPeer(number), index, *call, nullptr);
            continue;
        }

        added = true;
        Add(*FindPeer(number), index, call);
    }

    if (replication_->RpcLog().IsOn()) {
        LogCall(target, schema, *call, values, literals);
    }

    if (added) {
        // 저장된 그대로라 보내지 않던 객체면 받는 쪽이 회차를 모른다. 이제 보낸다.
        replication_->NoteTouch(index, NetTouch::Rpc);
    }

    return {};
}

NetRpcSubmit NetRpcOutbox::Encode(const Target& target, uint32 rpc, const NetRpcArguments& values,
                                  NetRpcLiterals& literals, const CallTime& called,
                                  SharedPtr<const Call>& out) noexcept {
    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    const auto buffer = TryTakeRpcBuffer(scratch_, settings_, schema.Net().reliable);
    if (!buffer) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    references_->Begin(stats_.Get(), literals);
    references_->NoteUnregistered(literals);
    Call call(NetAllocator());
    NetBitWriter writer{buffer.Value()};
    references_->CollectTargets(schema.Net().reliable ? &call.targets : nullptr);
    values.Write(writer, {.references = references_.Get()});
    const bool lost = references_->HasLostTarget();
    references_->CollectTargets(nullptr);
    if (writer.HasOverflowed() ||
        !CanSendRpc(static_cast<uint32>(writer.BitPosition()), NetStateRpcMaxArgumentBits,
                    settings_, schema.Net().reliable)) {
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
    call.called = called;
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
    if (target.drop == NetRpcDrop::None && target.captured &&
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
               name, replication_->LogNumberOf(peer.number));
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
                CountDrop(NetRpcDrop::UnreliableExpired, peer, *stream, stream->unreliable[0]);
                (void)stream->unreliable.TryRemoveAt(0);
            }
        }
    }

    if (drop != NetRpcDrop::None) {
        CountDrop(drop, peer, index, *call, nullptr);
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
    const usize small = call->IsLarge() ? 0 : bytes;
    if (stream.reliable.Size() >= MaxStreamCalls || stream.bytes + small > MaxStreamBytes ||
        peer.pendingBytes + bytes > settings_.maxPendingBytes) {
        peer.failure = NetRpcOutboxFailure::Overflow;
        StringBuilder<> pending(NetAllocator());
        (void)DescribePending(peer.number, pending);
        Log::Error(LogNetRepl,
                   "Too many reliable RPCs wait for connection {Connection}. {Rpc} of object "
                   "{Object} does not fit and the connection must close. Waiting: {Rpcs}",
                   replication_->LogNumberOf(peer.number), call->Name(), stream.index,
                   pending.View());
        return NetRpcDrop::Disconnected;
    }

    // 인자의 객체가 이 연결에 있을지는 이번 패스의 판정이 정한다. 그 뒤의 BeginPass가 본다.
    const bool ready = !stream.waiting && call->targets.IsEmpty();
    if (!stream.reliable.TryPushBack(
            Entry{.call = call, .sequence = stream.next, .cleared = ready})) {
        return NetRpcDrop::NoMemory;
    }

    ++stream.next;
    stream.bytes += small;
    peer.pendingBytes += bytes;
    stream.waiting = !ready;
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

        const NetServerReplication::Record* record = NetServerReplication::FindRecord(known, index);
        if (record != nullptr && (record->paused || record->blocked)) {
            continue;
        }

        const NetRecordState state = record != nullptr ? record->state : NetRecordState::None;
        switch (state) {
        case NetRecordState::Creating:
            return true;
        case NetRecordState::Binding:
            if (record->end == NetServerReplication::NotEnded &&
                replication_->Reaches(index, connection)) {
                return true;
            }

            break;
        case NetRecordState::None:
        case NetRecordState::Destroying:
            // 판정받지 못하는 것이 뒤의 RPC까지 영영 막지 않게 한다.
            if (!IsJudged(target.object) &&
                clock_.Now().NsSince(call.called.watched) < NetMsToNs(MaxArgumentWaitMs)) {
                return true;
            }

            break;
        default:
            break;
        }

        // 실행 중에 더한 부분은 구성이 확정돼야 안다.
        if (state == NetRecordState::Present && part->serial != 0) {
            const NetStateRef added = replication_->StateOf(*part);
            if (!added.IsValid() || replication_->store_.Creation(added) > record->acked) {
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

void NetRpcOutbox::ReleaseHalfFull(const Peer& peer, Stream& stream) noexcept {
    if (!stream.waiting ||
        (stream.reliable.Size() < MaxStreamCalls / 2 && stream.bytes < MaxStreamBytes / 2 &&
         peer.pendingBytes < settings_.maxPendingBytes / 2)) {
        return;
    }

    Clear(peer, stream, true);
    if (nowNs_ < nextReleaseWarningNs_) {
        ++quietReleases_;
        return;
    }

    StringView name;
    for (const Entry& entry : stream.reliable) {
        name = entry.IsLive() ? entry.call->Name() : name;
    }

    Log::Warning(LogNetRepl,
                 "Reliable RPCs of object {Object} waited for the objects in their arguments and "
                 "fill half of the limit. Connection {Connection} may get null for them. The last "
                 "one is {Rpc}. {Quiet} others were released this way since the last warning",
                 stream.index, replication_->LogNumberOf(peer.number), name, quietReleases_);
    nextReleaseWarningNs_ = nowNs_ + CutWarningNs;
    quietReleases_ = 0;
}

void NetRpcOutbox::WarnUnjudged(ObjectHandle root, usize count) noexcept {
    if (count == 0) {
        return;
    }

    if (nowNs_ < nextUnjudgedWarningNs_) {
        quietUnjudged_ += count;
        return;
    }

    Log::Warning(LogNetRepl,
                 "{Count} reliable RPCs of object {Object} went only to the connections that "
                 "already had it, because too many were called or too long passed before its "
                 "distance was judged. {Quiet} others were sent this way since the last warning",
                 count, replication_->Find(root).Index(), quietUnjudged_);
    nextUnjudgedWarningNs_ = nowNs_ + CutWarningNs;
    quietUnjudged_ = 0;
}

void NetRpcOutbox::WarnQuiet() noexcept {
    // 뒤에 같은 일이 없으면 위의 경고들이 이 수를 말할 기회가 없다.
    if (quietReleases_ != 0 && nowNs_ >= nextReleaseWarningNs_) {
        Log::Warning(LogNetRepl,
                     "The reliable RPCs of {Count} more objects waited for the objects in their "
                     "arguments and filled half of the limit; they may have got null for them",
                     quietReleases_);
        nextReleaseWarningNs_ = nowNs_ + CutWarningNs;
        quietReleases_ = 0;
    }

    if (quietUnjudged_ != 0 && nowNs_ >= nextUnjudgedWarningNs_) {
        Log::Warning(LogNetRepl,
                     "{Count} more reliable RPCs went only to the connections that already had "
                     "their objects, because the distance was not judged",
                     quietUnjudged_);
        nextUnjudgedWarningNs_ = nowNs_ + CutWarningNs;
        quietUnjudged_ = 0;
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
        streamHalf ? "one object" : "all objects", replication_->LogNumberOf(peer.number), name,
        stream.index, pending.View());
}

void NetRpcOutbox::ReleaseBytes(Peer& peer, Stream& stream, const Entry& entry) noexcept {
    const usize bytes = entry.IsLive() ? entry.call->bits.Size() : 0;
    stream.bytes -= entry.IsLarge() ? 0 : bytes;
    peer.pendingBytes -= bytes;
}

void NetRpcOutbox::MarkReady(const Peer& peer, const Stream& stream) const noexcept {
    // 객체가 끝난 뒤에도 빈 흐름은 다음 BeginPass까지 남는다. 그사이 레코드의 자리가 먼저 놓일 수
    // 있다. 자리가 없으면 처음 값이고, 그것이 "실을 것이 없다"이다.
    NetServerReplication::Connection& connection = *replication_->ConnectionOf(peer.number);
    if (connection.pages.Has(stream.index)) {
        NetServerReplication::RecordOf(connection, stream.index).rpcs = stream.IsReady();
    } else {
        ROCKS_ASSERT(!stream.IsReady());
    }
}

template <class Why>
bool NetRpcOutbox::DropWaiting(Peer& peer, Stream& stream, Why&& why) noexcept {
    bool changed = false;
    for (Entry& entry : stream.reliable) {
        // 가는 중인 것은 결말을 기다린다. 같은 순번이 두 내용으로 다니지 않는다.
        const NetRpcDrop drop =
            entry.inFlight || !entry.IsLive() ? NetRpcDrop::None : why(entry, *entry.call);
        if (drop != NetRpcDrop::None) {
            CountDrop(drop, peer, stream, entry);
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

        CountDrop(drop, peer, stream, stream.unreliable[at]);
        (void)stream.unreliable.TryRemoveAt(at);
        changed = true;
    }

    TrimTail(stream);
    return changed;
}

// 빈 순번이 상한을 차지하지 않는다.
void NetRpcOutbox::TrimTail(Stream& stream) noexcept {
    while (!stream.reliable.IsEmpty() && !stream.reliable.Last().IsLive() &&
           !stream.reliable.Last().sent && !stream.HasPassed(stream.reliable.Size() - 1)) {
        (void)stream.reliable.TryPopBack();
        --stream.next;
    }

    if (stream.reliable.IsEmpty()) {
        stream.watch.Reset(); // 다음 RPC가 버린 순번을 다시 쓴다
    }
}

void NetRpcOutbox::Empty(Peer& peer, Stream& stream, NetRpcDrop why) noexcept {
    for (const Entry& entry : stream.reliable) {
        if (entry.IsLive()) {
            CountDrop(why, peer, stream, entry);
        }

        ReleaseBytes(peer, stream, entry);
    }

    for (const Entry& entry : stream.unreliable) {
        CountDrop(why, peer, stream, entry);
    }

    stream.reliable.Clear();
    stream.unreliable.Clear();
    stream.waiting = false;
    stream.watch.Reset();
}

void NetRpcOutbox::Drop(uint32 connection, uint32 index, NetRpcDrop why) noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr) {
        return;
    }

    Empty(*FindPeer(connection), *stream, why);
    EndIdle(connection, index);
}

void NetRpcOutbox::EndIdle(uint32 connection, uint32 index) const noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr) {
        return;
    }

    if (!stream->IsEmpty()) {
        platform::Fatal("NetRpcOutbox: a stream that still carries RPCs was ended as idle");
    }

    Peer& peer = *FindPeer(connection);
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
    for (const Entry& entry : stream.unreliable) {
        CountDrop(NetRpcDrop::WithObject, peer, stream, entry);
    }

    stream.unreliable.Clear();
    NetRpcNameCounts names;
    uint64 cut = 0;
    // 큰 인자는 파괴 레코드에 들어가지 않는다. 가는 중이던 것이 먼저 닿으면 받는 쪽이 빈 순번을
    // 중복으로 거른다.
    for (Entry& entry : stream.reliable) {
        if (entry.IsLarge()) {
            names.Add(entry.call->Name());
            ++cut;
            CountDrop(NetRpcDrop::WithObject, peer, stream, entry);
            ReleaseBytes(peer, stream, entry);
            entry.call = {};
        }
    }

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

        // 보낸 적이 있거나 뒤의 것이 먼저 간 빈 순번이면, 도착한 것이 이것을 기다리고 있을 수 있다.
        kept = entry.IsLive() || entry.sent || stream.HasPassed(at) ? at + 1 : kept;
    }

    // 버린 것 뒤의 것 가운데 이미 도착한 것이다. 받는 쪽이 앞을 기다리므로 이것도 돌지 않는다.
    const usize dropped = stream.reliable.Size() - kept;
    const usize behind =
        dropped != 0 ? static_cast<uint16>(stream.next - stream.reliable[kept].sequence) : 0;
    while (stream.reliable.Size() > kept) {
        const Entry& entry = stream.reliable.Last();
        if (entry.IsLive()) {
            names.Add(entry.call->Name());
            ++cut;
            CountDrop(NetRpcDrop::WithObject, peer, stream, entry);
        }

        ReleaseBytes(peer, stream, entry);
        (void)stream.reliable.TryPopBack();
    }

    if (cut != 0 && nowNs_ < nextCutWarningNs_) {
        quietCuts_ += cut;
    } else if (cut != 0) {
        StringBuilder<> text(NetAllocator());
        (void)names.Write(text);
        Log::Warning(
            LogNetRepl,
            "Object {Object} was destroyed while reliable RPCs waited that its last record "
            "cannot carry. Connection {Connection} may not get {Count} of them: {Rpcs}. "
            "{Arrived} later ones were confirmed and do not run either. {Quiet} "
            "others were lost this way since the last warning",
            stream.index, replication_->LogNumberOf(peer.number), cut, text.View(),
            behind - dropped, quietCuts_);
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

template <class Visit>
void NetRpcOutbox::VisitSealed(uint32 connection, uint32 index, uint8 number, NetBitWriter& writer,
                               Visit&& visit) const noexcept {
    // 앞의 레코드가 나른 것이 모두 도착했으면 비었다.
    const Stream* stream = FindStream(connection, index);
    const bool any = stream != nullptr && stream->sealed && !stream->reliable.IsEmpty();
    writer.WriteBool(any);
    if (!any) {
        return;
    }

    writer.WriteBits(number, NetRpcStreamBits);
    for (const Entry& entry : stream->reliable) {
        const usize start = writer.BitPosition();
        const NetRpcItem item = ItemFor(entry, true);
        WriteRecordRpc(writer, item);
        if (entry.IsLive()) {
            WriteRpcBits(writer, entry.call->bits.View(), item.length);
        }

        visit(entry, start);
    }

    writer.WriteBool(false);
}

void NetRpcOutbox::WriteSealed(uint32 connection, uint32 index, uint8 number,
                               NetBitWriter& writer) const noexcept {
    VisitSealed(connection, index, number, writer, [](const Entry&, usize) noexcept {});
}

NetStateNote NetRpcOutbox::NoteOf(const Entry& entry, bool reliable) const noexcept {
    NetStateNote note;
    note.isReliable = reliable;
    note.isEmpty = !entry.IsLive();
    if (entry.IsLive()) {
        static_assert(NetSchemaTable::NotFound == NetStateNote::Unknown);
        note.number = entry.call->number;
        note.part = entry.call->part;
        note.schema = replication_->Table().Find(entry.call->type->Type().Id());
    }

    return note;
}

void NetRpcOutbox::NoteWritten(Span<const Written> written, usize contentStart,
                               NetStateNoteWriter& notes) const noexcept {
    for (const Written& each : written) {
        const Stream& stream = *each.stream;
        NetStateNote note =
            NoteOf(each.reliable ? stream.reliable[each.entry] : stream.unreliable[each.entry],
                   each.reliable);
        note.start = static_cast<uint32>(each.start - contentStart);
        note.bits = each.bits;
        notes.AddRpc(note);
    }
}

void NetRpcOutbox::NoteSealed(uint32 connection, uint32 index, uint8 number, usize end,
                              usize contentStart, NetStateNoteWriter& notes) const noexcept {
    // 자리는 여기서 다시 써서 얻는다. 묶음은 레코드의 맨 뒤이고 패킷 하나에 들어간다.
    struct Place {
        const Entry* entry = nullptr;
        usize start = 0;
        usize end = 0;
    };
    uint8 scratch[NetMaxBodyBytes];
    NetBitWriter writer{Span<uint8>(scratch)};
    Place places[NetRpcWindow];
    usize count = 0;
    VisitSealed(connection, index, number, writer, [&](const Entry& entry, usize start) noexcept {
        ROCKS_ASSERT(count < NetRpcWindow);
        places[count++] = {.entry = &entry, .start = start, .end = writer.BitPosition()};
    });
    ROCKS_ASSERT(!writer.HasOverflowed());
    const usize base = end - writer.BitPosition() - contentStart;
    for (const Place& place : Span<const Place>(places, count)) {
        NetStateNote note = NoteOf(*place.entry, true);
        note.start = static_cast<uint32>(base + place.start);
        note.bits = static_cast<uint32>(place.end - place.start);
        notes.AddRpc(note);
    }
}

bool NetRpcOutbox::CommitSealed(uint32 connection, uint32 index,
                                const SentCounts& counts) const noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr || !stream->sealed || stream->reliable.IsEmpty()) {
        return false;
    }

    for (Entry& entry : stream->reliable) {
        CountSent(entry, counts);
        entry.sent = true;
    }

    return true;
}

void NetRpcOutbox::ConfirmSealed(uint32 connection, uint32 index) noexcept {
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr || !stream->sealed) {
        return;
    }

    for (const Entry& entry : stream->reliable) {
        if (entry.IsLive()) {
            Count(StatRpcConfirmed, NetRpcTally::Confirmed, entry.call->Schema());
        }

        ReleaseBytes(*FindPeer(connection), *stream, entry);
    }

    stream->reliable.Clear();
}

bool NetRpcOutbox::HasCalls(uint32 connection, uint32 index) const noexcept {
    const Stream* stream = FindStream(connection, index);
    return stream != nullptr && !stream->IsEmpty();
}

bool NetRpcOutbox::HasReliable(uint32 connection, uint32 index) const noexcept {
    bool isFound = false;
    if (const Stream* stream = FindStream(connection, index); stream != nullptr) {
        stream->VisitReady([&](uint32) noexcept {
            isFound = true;
            return false;
        });
    }

    return isFound;
}

void NetRpcOutbox::BeginPass(uint64 nowNs) noexcept {
    replication_->RequireNotSending();
    nowNs_ = nowNs;
    clock_.Update(nowNs);
    if (quietCuts_ != 0 && nowNs >= nextCutWarningNs_) {
        // 뒤에 잃는 것이 없으면 위의 경고가 이 수를 말할 기회가 없다.
        Log::Warning(LogNetRepl,
                     "{Count} more reliable RPCs were lost because their objects were destroyed "
                     "with more waiting than the last record carries",
                     quietCuts_);
        nextCutWarningNs_ = nowNs + CutWarningNs;
        quietCuts_ = 0;
    }

    WarnQuiet();
    for (usize line = 0; line < hold_->Lines(); ++line) {
        const ObjectHandle root = hold_->At(line).root;
        WarnUnjudged(root, DeliverHeld(root, nowNs, Release::None));
    }

    hold_->Trim();
    ReportHeld();
    const uint64 lifeNs = uint64{settings_.unreliableLifeMs} * 1'000'000;
    NetRpcNameCounts partCalls;
    uint64 partCallCount = 0;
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
                    if (call.reliable) {
                        partCalls.Add(call.Name());
                        ++partCallCount;
                    }

                    return NetRpcDrop::PartGone;
                }

                return !call.reliable && waiting.waited && nowNs - call.called.ns >= lifeNs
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
                ReleaseHalfFull(peer, stream);
            }

            NoteStall(peer, stream);
            if (changed || waited) {
                MarkReady(peer, stream);
                // 다 비었으면 끝내는 객체를 이제 놓는다.
                replication_->Refresh(connection, stream.index);
            }
        }

        if (uint64 quiet = 0; peer.stalls.TryFlush(nowNs, quiet)) {
            WarnNetRpcStalls(replication_->LogNumberOf(peer.number), false, quiet);
        }
    }

    WarnPartCalls(partCalls, partCallCount);
}

void NetRpcOutbox::WarnPartCalls(const NetRpcNameCounts& names, uint64 count) noexcept {
    if (nowNs_ < nextPartWarningNs_) {
        quietPartCalls_ += count;
        return;
    }

    if (count != 0) {
        StringBuilder<> text(NetAllocator());
        (void)names.Write(text);
        Log::Warning(LogNetRepl,
                     "{Count} reliable RPCs were lost because the subobjects that they were called "
                     "on stopped replicating before they were sent: {Rpcs}. Call the last ones on "
                     "the root object. {Quiet} others were lost this way since the last warning",
                     count, text.View(), quietPartCalls_);
    } else if (quietPartCalls_ != 0) {
        Log::Warning(LogNetRepl,
                     "{Count} more reliable RPCs were lost because the subobjects that they were "
                     "called on stopped replicating before they were sent",
                     quietPartCalls_);
    } else {
        return;
    }

    nextPartWarningNs_ = nowNs_ + CutWarningNs;
    quietPartCalls_ = 0;
}

bool NetRpcOutbox::IsHeadDue(const Peer& peer, const Stream& stream) const noexcept {
    if (stream.reliable.IsEmpty()) {
        return false;
    }

    const Entry& head = stream.reliable[0];
    if (!head.IsLarge() || !head.cleared || head.inFlight) {
        return false;
    }

    // 메시지는 레코드와 순서가 없다. 받는 쪽이 회차와 그 부분을 이미 알아야 한다.
    const uint32 index = stream.index;
    const NetServerReplication::Record& record =
        *NetServerReplication::FindRecord(*replication_->ConnectionOf(peer.number), index);
    if (record.state != NetRecordState::Present || record.paused || record.blocked ||
        NetServerReplication::CarriesRole(record)) {
        return false;
    }

    if (head.call->part < NetObjectReference::AddedPart) {
        return true;
    }

    const NetServerReplication::Slot& slot = replication_->slots_[index];
    const NetObjectPart* part = replication_->PartOf(
        {.object = NetObjectId(index, slot.generation), .part = head.call->part});
    if (part == nullptr) {
        return slot.structure <= record.acked; // 끝내는 중이라 등록에서 빠졌다
    }

    const NetStateRef state = replication_->StateOf(*part);
    return state.IsValid() && replication_->store_.Creation(state) <= record.acked;
}

NetRpcMessagesSent NetRpcOutbox::SendMessages(uint32 connection,
                                              NetMessageSender& sender) noexcept {
    replication_->RequireNotSending();
    Peer* peer = FindPeer(connection);
    NetRpcMessagesSent result;
    if (peer == nullptr || peer->failure != NetRpcOutboxFailure::None ||
        replication_->HasFailed(connection)) {
        return result;
    }

    // sender가 이 안에서 연결을 빼면 peer가 사라진다.
    const NetServerReplication::Sending sending(*replication_);
    for (;;) {
        // 차례는 객체의 번호로 돈다. busy에서는 하나가 빠질 때 마지막 것이 그 자리로 옮겨 온다.
        // 그 자리로 차례를 정하면 거듭 지나친 자리로 옮겨져 굶는 객체가 생긴다.
        Stream* next = nullptr;
        for (Stream* stream : peer->busy) {
            if (IsHeadDue(*peer, *stream) &&
                (next == nullptr ||
                 stream->index - peer->nextMessage < next->index - peer->nextMessage)) {
                next = stream;
            }
        }

        if (next == nullptr) {
            return result;
        }

        if (!SendHead(*peer, *next, sender)) {
            peer->nextMessage = next->index;
            result.waiting = true;
            return result;
        }

        peer->nextMessage = next->index + 1;
        ++result.sent;
    }
}

bool NetRpcOutbox::SendHead(Peer& peer, Stream& stream, NetMessageSender& sender) noexcept {
    const NetMessageRoom room = sender.MessageRoom();
    Entry& head = stream.reliable[0];
    if (room.largest == 0 || // 닫는 중이다
        !message_.TryResize(NetRpcMessageOverheadBytes + head.call->bits.Size()) ||
        !peer.messages.TryEnsureCapacity(peer.messages.Size() + 1)) {
        return false;
    }

    NetServerReplication::Connection& connection = *replication_->ConnectionOf(peer.number);
    const uint8 epoch = connection.streams[stream.index];
    NetRpcItem item = ItemFor(head, true);
    item.object = NetObjectId(stream.index, replication_->slots_[stream.index].generation);
    item.stream = epoch;
    NetBitWriter writer(Span<uint8>(message_.Data(), message_.Size()));
    WriteRpcMessage(
        writer, {.worldEpoch = replication_->worldEpoch_, .indexBits = replication_->indexBits_},
        &replication_->serverTick_, item);
    WriteRpcBits(writer, head.call->bits.View(), item.length);
    writer.AlignToByte();
    const Span<const uint8> message = writer.View();
    if (message.Size() > room.largest) {
        // 기다려도 보낼 수 없다. 두면 뒤의 것이 영영 가지 않는다.
        Log::Error(LogNetRepl,
                   "The reliable RPC {Rpc} of object {Object} takes {Bytes} bytes and connection "
                   "{Connection} takes messages of at most {Largest}. It was not sent. Lower "
                   "net.rpc.max_large_bytes or raise net.reliable.max_message",
                   head.call->Name(), stream.index, message.Size(),
                   replication_->LogNumberOf(peer.number), room.largest);
        CountDrop(NetRpcDrop::TooLarge, peer, stream, head);
        ReleaseBytes(peer, stream, head);
        head.call = {};
        TrimTail(stream);
        MarkReady(peer, stream);
        replication_->Refresh(connection, stream.index);
        return true;
    }

    if (message.Size() > room.now) {
        return false;
    }

    Array<uint8> notes(NetAllocator());
    NetMessageOptions options;
    if (sender.WantsNotes()) {
        NetStateNote note = NoteOf(head, true);
        note.object = item.object;
        options = NoteRpcMessage(note, message.Size(), notes);
    }

    const auto sequence = sender.TrySendMessage(message, options);
    if (!sequence) {
        return false; // 메모리가 없거나 닫는 중이다
    }

    (void)peer.messages.TryPushBack(Peer::Message{
        .sequence = sequence.Value(), .item = NetRpcItemOf(item.object, head.sequence, epoch)});
    CountSent(head, {.rpcs = &replication_->largeWriter_->sentCalls, .stats = stats_.Get()});
    head.inFlight = true;
    head.sent = true;
    if (stats_) {
        stats_->Add(StatRpcLarge);
    }

    return true;
}

bool NetRpcOutbox::OnMessageDelivered(uint32 connection, uint32 sequence) noexcept {
    Peer* peer = FindPeer(connection);
    for (usize at = 0; peer != nullptr && at < peer->messages.Size(); ++at) {
        if (peer->messages[at].sequence == sequence) {
            const NetPacketItem item = peer->messages[at].item;
            (void)peer->messages.TryRemoveAt(at);
            OnItem(connection, item, true);
            // 다 비었으면 끝내는 객체를 이제 놓는다.
            replication_->Refresh(*replication_->ConnectionOf(connection), item.id);
            return true;
        }
    }

    return false;
}

NetRpcOutbox::Batch NetRpcOutbox::Write(uint32 connection, uint32 index, NetBitWriter& writer,
                                        usize maxItems, uint32 tailBits, usize maxBits,
                                        Array<Written>& written) const noexcept {
    Batch batch;
    const usize start = writer.BitPosition();
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr || stream->IsEmpty()) {
        return batch;
    }

    const auto take = [&](const Entry& entry, uint32 at, bool reliable) noexcept {
        if (written.Size() == NetMaxPacketItems || (reliable && batch.count == maxItems)) {
            batch.left = true;
            return false;
        }

        const NetBitMark mark = writer.Mark();
        const NetRpcItem item = ItemFor(entry, reliable);
        WriteRecordRpc(writer, item);
        if (entry.IsLive()) {
            WriteRpcBits(writer, entry.call->bits.View(), item.length);
        }

        const bool isFull = writer.HasOverflowed() || writer.RemainingBits() < tailBits;
        const bool isCut = !isFull && writer.BitPosition() - start > maxBits;
        if (isFull || isCut) {
            writer.RollBack(mark);
            batch.left = true;
            batch.isCut = batch.isCut || isCut;
            batch.headLeft = batch.headLeft || (reliable && batch.count == 0);
            batch.isUnreliableLeft = batch.isUnreliableLeft || (!reliable && at == 0);
            return false;
        }

        (void)written.TryPushBack(
            Written{.stream = stream,
                    .entry = at,
                    .reliable = reliable,
                    .start = static_cast<uint32>(mark.bitPosition),
                    .bits = static_cast<uint32>(writer.BitPosition() - mark.bitPosition)});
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

    batch.bits = writer.BitPosition() - start;
    return batch;
}

void NetRpcOutbox::Track(uint32 connection, NetPacketWriter& packet,
                         Span<const Written> written) const noexcept {
    NetServerReplication::Connection& target = *replication_->ConnectionOf(connection);
    for (const Written& entry : written) {
        if (entry.reliable) {
            const uint32 index = entry.stream->index;
            const NetObjectId id(index, replication_->slots_[index].generation);
            packet.Track(NetRpcItemOf(id, entry.stream->reliable[entry.entry].sequence,
                                      target.streams[index]));
        }
    }
}

Result<void> NetRpcOutbox::TryListWritten(uint32 connection, Span<const Written> written,
                                          Array<NetPacketItem>& out) const noexcept {
    NetServerReplication::Connection& target = *replication_->ConnectionOf(connection);
    for (const Written& entry : written) {
        if (!entry.reliable) {
            continue;
        }

        const uint32 index = entry.stream->index;
        const NetObjectId id(index, replication_->slots_[index].generation);
        if (auto added = out.TryPushBack(NetRpcItemOf(
                id, entry.stream->reliable[entry.entry].sequence, target.streams[index]));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool NetRpcOutbox::NoteCrowded(uint32 connection, uint32 index, bool alone) const noexcept {
    constexpr uint8 Limit = 8;
    Stream& stream = *FindStream(connection, index);
    const auto after = static_cast<uint32>(stream.crowded + (alone ? Limit / 2 : 1));
    stream.crowded = static_cast<uint8>(after < Limit ? after : Limit);
    return stream.crowded == Limit;
}

void NetRpcOutbox::CommitWritten(uint32 connection, Array<Written>& written,
                                 const SentCounts& counts) const noexcept {
    for (const Written& each : written) {
        Stream& stream = *each.stream;
        if (each.reliable) {
            Entry& entry = stream.reliable[each.entry];
            CountSent(entry, counts);
            entry.sent = true;
            entry.inFlight = true;
            stream.crowded = 0;
        } else {
            // 앞에서부터 실었다.
            const Entry& entry = stream.unreliable[0];
            CountSent(entry, counts);
            if (counts.stats != nullptr) {
                counts.stats->Add(StatRpcUnreliableSent);
            }

            replication_->RpcMeter().AddTo(*counts.rpcs, entry.call->Schema().function->id,
                                           NetRpcTally::UnreliableSent);
            (void)stream.unreliable.TryRemoveAt(0);
        }
    }

    // 한 흐름의 것은 이어져 있다.
    const Stream* marked = nullptr;
    for (const Written& each : written) {
        if (each.stream != marked) {
            marked = each.stream;
            MarkReady(*FindPeer(connection), *marked);
        }
    }

    written.Clear();
}

void NetRpcOutbox::OnItem(uint32 connection, const NetPacketItem& item, bool delivered) noexcept {
    const uint32 index = item.id;
    Stream* stream = FindStream(connection, index);
    if (stream == nullptr) {
        return;
    }

    const NetServerReplication::Connection& known = *replication_->ConnectionOf(connection);
    const NetServerReplication::Record& record = *NetServerReplication::FindRecord(known, index);
    const NetObjectId id(index, replication_->slots_[index].generation);
    Peer& peer = *FindPeer(connection);
    for (usize at = 0; at < stream->reliable.Size(); ++at) {
        Entry& entry = stream->reliable[at];
        const NetPacketItem mine = NetRpcItemOf(id, entry.sequence, known.streams[index]);
        if (!entry.inFlight || mine.first != item.first || mine.second != item.second) {
            continue;
        }

        entry.inFlight = false;
        if (delivered) {
            if (entry.IsLive()) {
                Count(StatRpcConfirmed, NetRpcTally::Confirmed, entry.call->Schema());
            }

            ReleaseBytes(peer, *stream, entry);
            (void)stream->reliable.TryRemoveAt(at);
        } else if (entry.IsLive() && (record.paused || record.blocked)) {
            // 멈춘 동안 잃었다. 돌아와도 옛일이다.
            CountDrop(record.paused ? NetRpcDrop::OutOfScope : NetRpcDrop::ObjectTooLarge, peer,
                      *stream, entry);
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

usize NetRpcOutbox::PendingBytes(uint32 connection) const noexcept {
    const Peer* peer = FindPeer(connection);
    return peer != nullptr ? peer->pendingBytes : 0;
}

} // namespace rocks::net
