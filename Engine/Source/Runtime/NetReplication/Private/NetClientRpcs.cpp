#include "NetReplicationLog.h"
#include "NetRpcArguments.h"
#include "NetRpcNameCounts.h"
#include "NetRpcNotes.h"
#include "NetRpcRates.h"
#include "NetRpcReferences.h"
#include "NetRpcWait.h"
#include "NetRpcWire.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetClientRpcs.h>
#include <NetReplication/NetMessageSender.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetStateNotes.h>
#include <NetReplication/NetStateText.h>

namespace rocks::net {
namespace {

static_assert(NetRpcMaxArgumentBits / NetBitsPerByte < NetGuaranteedContentBytes);
// 흐름 안의 두 RPC가 같은 순번을 갖지 않는다.
static_assert(NetClientRpcs::MaxStreamCalls < (uint32{1} << 16));

} // namespace

struct NetClientRpcs::Call {
    explicit Call(Allocator& allocator) noexcept : bits(allocator) {
    }

    // frame에 들어가지 않아 메시지로 간다.
    bool IsLarge() const noexcept {
        return length > NetRpcMaxArgumentBits;
    }

    const NetRpcSchema& Schema() const noexcept {
        return type->Rpcs()[number];
    }

    SharedPtr<const NetTypeSchema> type; // 빈 순번이면 null이다
    // 인자의 bit다. 빈 순번이면 비어 있다.
    Array<uint8> bits;
    uint32 length = 0;
    uint32 part = 0; // NetObjectReference::part
    uint16 sequence = 0;
    uint8 number = 0;
    uint64 calledNs = 0;
    RpcTime time{};      // QuantizeRpcTime의 것이다
    bool waited = false; // 비신뢰 RPC가 송신 단계 하나를 지났다
    bool live = true;    // 거짓이면 빈 순번이다
    bool inFlight = false;
    bool sent = false; // 한 번이라도 실었다
};

struct NetClientRpcs::Stream {
    Stream(NetObjectId id, uint8 stream) noexcept
        : object(id), epoch(stream), reliable(NetAllocator()), unreliable(NetAllocator()) {
    }

    bool IsEmpty() const noexcept {
        return reliable.IsEmpty() && unreliable.IsEmpty();
    }

    NetObjectId object;
    uint8 epoch;
    uint16 next = 0;
    // 확정되지 않은 것이다. 순번 순서다.
    Array<Call> reliable;
    Array<Call> unreliable;  // 부른 순서다
    usize bytes = 0;         // reliable의 인자의 byte 수. 큰 것은 빼고 센다
    bool warned = false;     // 상한의 절반을 넘은 것을 알렸다
    NetRpcHeadWatch watch{}; // 신뢰 RPC의 맨 앞이 막혔는지 본다
};

struct NetClientRpcs::Target {
    NetRpcDrop drop = NetRpcDrop::None;
    NetObjectReference reference{};
    uint8 epoch = 0;
    SharedPtr<const NetTypeSchema> type;
};

NetClientRpcs::NetClientRpcs(const NetClientReplication& replication, ObjectRegistry& registry,
                             const ObjectAccessContext& access,
                             const NetClientRpcsDesc& desc) noexcept
    : replication_(&replication), registry_(&registry), access_(access), placed_(desc.placed),
      settings_(desc.settings), streams_(NetAllocator()), positions_(NetAllocator()),
      written_(NetAllocator()), messages_(NetAllocator()), scratch_(NetAllocator()),
      firstPacket_(desc.firstPacket), worldEpoch_(desc.worldEpoch & NetWorldEpochMask) {
}

NetClientRpcs::~NetClientRpcs() = default;

void NetClientRpcs::CountDrop(NetRpcDrop why, const Stream& stream, const Call& call,
                              NetStatBlock* stats) const noexcept {
    CountRpcDrop(stats, NetRpcStage::Send, why);
    const NetRpcSchema& rpc = call.Schema();
    replication_->RpcMeter().AddDrop(rpc.function->id, NetRpcStage::Send, why);
    replication_->RpcLog().WriteDrop("not sent", why,
                                     {.rpc = rpc.FullName(),
                                      .object = {.object = stream.object, .part = call.part},
                                      .hasSequence = rpc.Net().reliable,
                                      .sequence = call.sequence});
}

void NetClientRpcs::Count(const NetStat& stat, NetRpcTally what, const NetRpcSchema& rpc,
                          NetStatBlock* stats) const noexcept {
    if (stats != nullptr) {
        stats->Add(stat);
    }

    replication_->RpcMeter().Add(rpc.function->id, what);
}

void NetClientRpcs::CountSent(const Call& call, NetStatBlock* stats) const noexcept {
    if (!call.live) {
        if (call.sent && stats != nullptr) {
            stats->Add(StatRpcResent); // 빈 순번도 다시 실은 것이다
        }

        return;
    }

    const NetRpcSchema& rpc = call.Schema();
    replication_->RpcMeter().Add(rpc.function->id, NetRpcTally::SentBytes, call.bits.Size());
    if (call.sent) {
        Count(StatRpcResent, NetRpcTally::Resent, rpc, stats);
    }
}

void NetClientRpcs::SetSettings(const NetRpcSettings& settings) noexcept {
    settings_ = settings;
    if (rates_) {
        rates_->SetSettings(settings);
    }
}

Result<void> NetClientRpcs::TryPrepare() noexcept {
    if (!references_) {
        auto made = UniquePtr<NetRpcSendReferences>::TryMake(NetAllocator(), *replication_,
                                                             *registry_, access_, placed_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        references_ = Move(made.Value());
    }

    if (!rates_) {
        auto made = UniquePtr<NetRpcRates>::TryMake(NetAllocator(), settings_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        rates_ = Move(made.Value());
    }

    return Result<void>::Success();
}

NetClientRpcs::Target NetClientRpcs::FindTarget(ObjectHandle object, uint32 rpc) const noexcept {
    Target target;
    if (closed_ || overflowed_) {
        target.drop = NetRpcDrop::Disconnected;
        return target;
    }

    target.reference = replication_->FindLive(object);
    const Optional<uint8> epoch = target.reference.IsNull()
                                      ? Optional<uint8>()
                                      : replication_->StreamOf(target.reference.object);
    if (!epoch.HasValue()) {
        target.drop = NetRpcDrop::NoObject;
        return target;
    }

    target.epoch = epoch.Value();
    target.type = replication_->TypeOf(target.reference);
    // 서버가 아는 타입의 번호여야 한다.
    if (!target.type || rpc >= target.type->Rpcs().Size()) {
        target.drop = NetRpcDrop::NoObject;
        return target;
    }

    const FunctionNetMeta& net = target.type->Rpcs()[rpc].Net();
    if (net.target != RpcTarget::Server) {
        // 소유와 무관하게 부를 수 없다.
        target.drop = NetRpcDrop::WrongSide;
    } else if (!replication_->IsOwned(target.reference.object)) {
        target.drop = NetRpcDrop::NotOwner;
    } else if (!started_ && !net.reliable) {
        target.drop = NetRpcDrop::NotStarted;
    }

    return target;
}

NetRpcDrop NetClientRpcs::Check(ObjectHandle object, uint32 rpc) const noexcept {
    return FindTarget(object, rpc).drop;
}

void NetClientRpcs::SetTime(const RpcTime& time) noexcept {
    time_ = QuantizeRpcTime(time);
}

NetRpcSubmit NetClientRpcs::Submit(ObjectHandle object, uint32 rpc,
                                   Span<const void* const> arguments, uint64 nowNs,
                                   NetStatBlock* stats) noexcept {
    Target target = FindTarget(object, rpc);
    if (target.drop != NetRpcDrop::None) {
        return {.drop = target.drop};
    }

    if (!TryPrepare()) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    const NetRpcSchema& schema = target.type->Rpcs()[rpc];
    const auto rate = rates_->Find(schema);
    if (!rate) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    NetRpcLiterals literals;
    references_->Begin(stats, literals);
    const NetValueContext context{.references = references_.Get()};
    NetRpcArguments values;
    StringView failed;
    if (auto taken = values.TryCapture(schema, arguments, context, failed); !taken) {
        return taken.Error() == ErrorCode::OutOfMemory
                   ? NetRpcSubmit{.drop = NetRpcDrop::NoMemory}
                   : NetRpcSubmit{.drop = NetRpcDrop::BadArgument,
                                  .parameter = failed,
                                  .error = taken.Error()};
    }

    const auto buffer = TryTakeRpcBuffer(scratch_, settings_, schema.Net().reliable);
    if (!buffer) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    NetBitWriter writer{buffer.Value()};
    values.Write(writer, context);
    if (writer.HasOverflowed() ||
        !CanSendRpc(static_cast<uint32>(writer.BitPosition()), NetRpcMaxArgumentBits, settings_,
                    schema.Net().reliable)) {
        return {.drop = NetRpcDrop::TooLarge};
    }

    Call call(NetAllocator());
    call.length = static_cast<uint32>(writer.BitPosition());
    call.part = target.reference.part;
    call.number = static_cast<uint8>(rpc);
    call.calledNs = nowNs;
    call.time = time_;
    if (!call.bits.TryAppend(writer.View())) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    Stream* stream = OpenStream(target.reference.object, target.epoch, stats);
    if (stream == nullptr) {
        return {.drop = NetRpcDrop::NoMemory};
    }

    const uint32 cost = NetRpcCost(call.length);
    const bool taken = rates_->TryTake(rate.Value(), cost, nowNs);
    replication_->RpcMeter().NoteRate(schema.function->id, rates_->UsedOf(rate.Value()));
    if (!taken) {
        return {.drop = NetRpcDrop::Rate};
    }

    call.type = Move(target.type);
    const NetRpcDrop drop = schema.Net().reliable
                                ? AddReliable(*stream, Move(call), schema.FullName())
                                : AddUnreliable(*stream, Move(call), stats);
    if (drop != NetRpcDrop::None) {
        rates_->Return(rate.Value(), cost);
        return {.drop = drop};
    }

    Count(StatRpcEnqueued, NetRpcTally::Enqueued, schema, stats);
    const bool reliable = schema.Net().reliable;
    replication_->RpcLog().Write(
        "called:", {.rpc = schema.FullName(),
                    .object = target.reference,
                    .hasSequence = reliable,
                    .sequence = reliable ? stream->reliable.Last().sequence : uint16{0},
                    .arguments = &values,
                    .references = references_.Get()});
    return {};
}

NetClientRpcs::Stream* NetClientRpcs::OpenStream(NetObjectId id, uint8 epoch,
                                                 NetStatBlock* stats) noexcept {
    if (const uint32* known = positions_.Find(id.Index())) {
        Stream& stream = *streams_[*known];
        if (stream.object != id || stream.epoch != epoch) {
            DropCalls(stream, stream.object != id ? NetRpcDrop::ObjectGone : NetRpcDrop::StaleEpoch,
                      stats);
            stream.object = id;
            stream.epoch = epoch;
            stream.next = 0;
        }

        return &stream;
    }

    auto made = UniquePtr<Stream>::TryMake(NetAllocator(), id, epoch);
    if (!made || !streams_.TryPushBack(Move(made.Value()))) {
        return nullptr;
    }

    if (!positions_.Insert(id.Index(), static_cast<uint32>(streams_.Size() - 1))) {
        (void)streams_.TryPopBack();
        return nullptr;
    }

    return streams_.Last().Get();
}

NetRpcDrop NetClientRpcs::AddReliable(Stream& stream, Call&& call, StringView name) noexcept {
    const usize bytes = call.bits.Size();
    const usize small = call.IsLarge() ? 0 : bytes;
    if (stream.reliable.Size() >= MaxStreamCalls || stream.bytes + small > MaxStreamBytes ||
        pendingBytes_ + bytes > settings_.maxPendingBytes) {
        ReportOverflow(stream.object, name);
        return NetRpcDrop::Disconnected;
    }

    call.sequence = stream.next;
    if (!stream.reliable.TryPushBack(Move(call))) {
        return NetRpcDrop::NoMemory;
    }

    ++stream.next;
    stream.bytes += small;
    pendingBytes_ += bytes;
    WarnHalfFull(stream, name);
    return NetRpcDrop::None;
}

void NetClientRpcs::WarnHalfFull(Stream& stream, StringView name) noexcept {
    const bool streamHalf = !stream.warned && (stream.reliable.Size() > MaxStreamCalls / 2 ||
                                               stream.bytes > MaxStreamBytes / 2);
    const bool wholeHalf = !warned_ && pendingBytes_ > settings_.maxPendingBytes / 2;
    if (!streamHalf && !wholeHalf) {
        return;
    }

    stream.warned = stream.warned || streamHalf;
    warned_ = warned_ || wholeHalf;
    StringBuilder<> pending(NetAllocator());
    (void)DescribePending(pending);
    Log::Warning(LogNetRepl,
                 "Reliable RPCs of {Scope} wait for the server and fill more than half of the "
                 "limit; the connection closes when it is full. The last one is {Rpc} of object "
                 "{Object}. Waiting: {Rpcs}",
                 streamHalf ? "one object" : "this connection", name, stream.object.Index(),
                 pending.View());
}

NetRpcDrop NetClientRpcs::AddUnreliable(Stream& stream, Call&& call, NetStatBlock* stats) noexcept {
    if (!stream.unreliable.TryPushBack(Move(call))) {
        return NetRpcDrop::NoMemory;
    }

    if (stream.unreliable.Size() > MaxUnreliable) {
        CountDrop(NetRpcDrop::UnreliableExpired, stream, stream.unreliable[0], stats);
        (void)stream.unreliable.TryRemoveAt(0);
    }

    return NetRpcDrop::None;
}

void NetClientRpcs::ReportOverflow(NetObjectId object, StringView name) noexcept {
    overflowed_ = true;
    StringBuilder<> pending(NetAllocator());
    (void)DescribePending(pending);
    Log::Error(LogNetRepl,
               "Too many reliable RPCs wait for the server. {Rpc} of object {Object} does not fit "
               "and the connection must close. Waiting: {Rpcs}",
               name, object.Index(), pending.View());
}

void NetClientRpcs::DropCalls(Stream& stream, NetRpcDrop why, NetStatBlock* stats) noexcept {
    for (const Call& call : stream.reliable) {
        if (call.live) {
            CountDrop(why, stream, call, stats);
        }

        ReleaseBytes(stream, call);
    }

    for (const Call& call : stream.unreliable) {
        CountDrop(why, stream, call, stats);
    }

    stream.reliable.Clear();
    stream.unreliable.Clear();
    stream.watch.Reset(); // 다음 RPC가 같은 순번을 다시 쓸 수 있다
}

void NetClientRpcs::ReleaseBytes(Stream& stream, const Call& call) noexcept {
    stream.bytes -= call.IsLarge() ? 0 : call.bits.Size();
    pendingBytes_ -= call.bits.Size();
}

void NetClientRpcs::Empty(Stream& stream, Call& call) noexcept {
    ReleaseBytes(stream, call);
    call.live = false;
    call.length = 0;
    call.bits = Array<uint8>(NetAllocator());
    call.type = {};
}

void NetClientRpcs::RemoveStream(usize position) noexcept {
    (void)positions_.Erase(streams_[position]->object.Index());
    (void)streams_.TryRemoveAtSwap(position);
    if (position < streams_.Size()) {
        *positions_.Find(streams_[position]->object.Index()) = static_cast<uint32>(position);
    }
}

void NetClientRpcs::BeginPass(uint64 nowNs, NetStatBlock* stats) noexcept {
    for (usize position = streams_.Size(); position-- > 0;) {
        Stream& stream = *streams_[position];
        const Optional<uint8> epoch = replication_->StreamOf(stream.object);
        if (!epoch.HasValue()) {
            // 서버에도 대상이 없으므로 빈 순번을 보낼 필요가 없다.
            DropCalls(stream, NetRpcDrop::ObjectGone, stats);
            RemoveStream(position);
            continue;
        }

        if (epoch.Value() != stream.epoch) {
            DropCalls(stream, NetRpcDrop::StaleEpoch, stats);
            stream.epoch = epoch.Value();
            stream.next = 0;
        }

        if (!stream.IsEmpty()) {
            RefreshCalls(stream, nowNs, stats);
        }

        NoteStall(stream, nowNs);
    }

    if (uint64 quiet = 0; stalls_.TryFlush(nowNs, quiet)) {
        WarnNetRpcStalls(0, false, quiet);
    }
}

NetRpcWait NetClientRpcs::WaitOf(const Stream& stream, usize at) const noexcept {
    const Call& call = stream.reliable[at];
    if (call.inFlight) {
        return NetRpcWait::Confirm;
    }

    if (!started_) {
        return NetRpcWait::PlayerStart;
    }

    const bool behind =
        static_cast<uint16>(call.sequence - stream.reliable[0].sequence) >= NetRpcWindow ||
        (at != 0 && call.IsLarge());
    return behind ? NetRpcWait::Behind : call.IsLarge() ? NetRpcWait::LargeTurn : NetRpcWait::Send;
}

void NetClientRpcs::NoteStall(Stream& stream, uint64 nowNs) noexcept {
    // 로딩 중에는 서버가 시작시킬 때까지 언제나 막혀 있다. 아무것도 오지 않는 연결도 그렇다. 그것은
    // 접속의 상태가 알린다.
    if (stream.reliable.IsEmpty() || silent_ || !started_ || closed_) {
        stream.watch.Reset();
        return;
    }

    const Call& head = stream.reliable[0];
    uint64 quiet = 0;
    if (stream.watch.Note(head.sequence, nowNs) && stalls_.TryTake(nowNs, quiet)) {
        WarnNetRpcStall({.object = stream.object,
                         .rpc = head.live ? head.Schema().FullName() : StringView(),
                         .wait = WaitOf(stream, 0),
                         .waitedNs = stream.watch.WaitedNs(head.sequence, nowNs),
                         .count = stream.reliable.Size()},
                        0, false, quiet);
    }
}

void NetClientRpcs::RefreshCalls(Stream& stream, uint64 nowNs, NetStatBlock* stats) noexcept {
    const uint64 lifeNs = uint64{settings_.unreliableLifeMs} * 1'000'000;
    const bool owned = replication_->IsOwned(stream.object);
    const auto whyNot = [&](const Call& call) noexcept {
        return !owned ? NetRpcDrop::NotOwner
               : replication_->TypeOf({.object = stream.object, .part = call.part})
                   ? NetRpcDrop::None
                   : NetRpcDrop::PartGone;
    };
    for (Call& call : stream.reliable) {
        // 가는 중인 것은 결말을 기다린다. 같은 순번이 두 내용으로 다니지 않는다.
        const NetRpcDrop why = call.inFlight || !call.live ? NetRpcDrop::None : whyNot(call);
        if (why == NetRpcDrop::None) {
            continue;
        }

        CountDrop(why, stream, call, stats);
        Empty(stream, call);
    }

    for (usize at = 0; at < stream.unreliable.Size();) {
        Call& call = stream.unreliable[at];
        NetRpcDrop why = whyNot(call);
        if (why == NetRpcDrop::None && call.waited && nowNs - call.calledNs >= lifeNs) {
            why = NetRpcDrop::UnreliableExpired;
        }

        if (why == NetRpcDrop::None) {
            call.waited = true;
            ++at;
            continue;
        }

        CountDrop(why, stream, call, stats);
        (void)stream.unreliable.TryRemoveAt(at);
    }
}

void NetClientRpcs::SendMessages(NetMessageSender& sender, NetStatBlock* stats) noexcept {
    if (!started_ || closed_ || overflowed_ || replication_->IndexBits() == 0) {
        return;
    }

    // 앞의 것이 모두 확정된 뒤에만 보낸다. 그래서 닿으면 언제나 차례다.
    const auto isDue = [](const Stream& stream) noexcept {
        return !stream.reliable.IsEmpty() && stream.reliable[0].IsLarge() &&
               !stream.reliable[0].inFlight;
    };
    for (;;) {
        // 차례는 객체의 번호로 돈다. streams_의 자리는 하나가 빠질 때 바뀐다.
        Stream* next = nullptr;
        for (const UniquePtr<Stream>& stream : streams_) {
            if (isDue(*stream) && (next == nullptr || stream->object.Index() - nextMessage_ <
                                                          next->object.Index() - nextMessage_)) {
                next = stream.Get();
            }
        }

        if (next == nullptr) {
            return;
        }

        if (!SendHead(*next, sender, stats)) {
            nextMessage_ = next->object.Index();
            return;
        }

        nextMessage_ = next->object.Index() + 1;
    }
}

bool NetClientRpcs::SendHead(Stream& stream, NetMessageSender& sender,
                             NetStatBlock* stats) noexcept {
    const NetMessageRoom room = sender.MessageRoom();
    Call& head = stream.reliable[0];
    const usize most = NetRpcMessageOverheadBytes + head.bits.Size();
    if (room.largest == 0 || // 닫는 중이다
        (scratch_.Size() < most && !scratch_.TryResize(most)) ||
        !messages_.TryEnsureCapacity(messages_.Size() + 1)) {
        return false;
    }

    NetBitWriter writer(Span<uint8>(scratch_.Data(), most));
    WriteRpcMessage(writer, {.worldEpoch = worldEpoch_, .indexBits = replication_->IndexBits()},
                    nullptr,
                    NetRpcItem{.object = stream.object,
                               .stream = stream.epoch,
                               .reliable = true,
                               .live = true,
                               .large = true,
                               .sequence = head.sequence,
                               .part = head.part,
                               .number = head.number,
                               .length = head.length,
                               .time = head.time});
    WriteRpcBits(writer, head.bits.View(), head.length);
    writer.AlignToByte();
    const Span<const uint8> message = writer.View();
    if (message.Size() > room.largest) {
        // 기다려도 보낼 수 없다. 두면 뒤의 것이 영영 가지 않는다.
        Log::Error(LogNetRepl,
                   "The reliable RPC {Rpc} of object {Object} takes {Bytes} bytes and the server "
                   "takes messages of at most {Largest}. It was not sent. Lower "
                   "net.rpc.max_large_bytes or raise net.reliable.max_message",
                   head.type->Rpcs()[head.number].FullName(), stream.object.Index(), message.Size(),
                   room.largest);
        CountDrop(NetRpcDrop::TooLarge, stream, head, stats);
        Empty(stream, head);
        return true;
    }

    if (message.Size() > room.now) {
        return false;
    }

    Array<uint8> notes(NetAllocator());
    const NetMessageOptions options =
        sender.WantsNotes() ? NoteRpcMessage(NoteOf(stream, head, true), message.Size(), notes)
                            : NetMessageOptions{};
    const auto sequence = sender.TrySendMessage(message, options);
    if (!sequence) {
        return false; // 메모리가 없거나 닫는 중이다
    }

    (void)messages_.TryPushBack(
        Message{.sequence = sequence.Value(),
                .item = NetRpcItemOf(stream.object, head.sequence, stream.epoch)});
    CountSent(head, stats);
    head.inFlight = true;
    head.sent = true;
    if (stats != nullptr) {
        stats->Add(StatRpcLarge);
    }

    return true;
}

NetStateNote NetClientRpcs::NoteOf(const Stream& stream, const Call& call,
                                   bool reliable) const noexcept {
    NetStateNote note;
    note.object = stream.object;
    note.isLoose = true;
    note.isReliable = reliable;
    note.isEmpty = !call.live;
    if (call.live) {
        note.number = call.number;
        note.part = call.part;
        note.schema = replication_->Table().Find(call.type->Type().Id());
    }

    return note;
}

void NetClientRpcs::NoteFrame(NetPacketWriter& packet, usize contentStart) noexcept {
    Array<uint8> bytes(NetAllocator());
    NetStateNoteWriter notes(bytes);
    for (const Written& each : written_) {
        const Stream& stream = *each.stream;
        NetStateNote note = NoteOf(
            stream, each.reliable ? stream.reliable[each.call] : stream.unreliable[each.call],
            each.reliable);
        note.start = static_cast<uint32>(each.start - contentStart);
        note.bits = each.bits;
        notes.AddRpc(note);
    }

    if (notes.HasFailed()) {
        packet.CutNotes();
    } else {
        packet.AddNote(bytes.View());
    }
}

bool NetClientRpcs::TryWrite(NetPacketWriter& packet, const Stream& stream, const Call& call,
                             bool reliable, const RpcTime* previous) const noexcept {
    NetBitWriter& writer = packet.Bits();
    const NetBitMark mark = writer.Mark();
    WriteRpcItem(writer,
                 NetRpcItem{.object = stream.object,
                            .stream = stream.epoch,
                            .reliable = reliable,
                            .live = call.live,
                            .sequence = call.sequence,
                            .part = call.part,
                            .number = call.number,
                            .length = call.length,
                            .time = call.time},
                 replication_->IndexBits(), previous);
    WriteRpcBits(writer, call.bits.View(), call.length);

    // 끝을 알리는 1 bit가 남아야 한다.
    if (writer.HasOverflowed() || writer.RemainingBits() == 0) {
        writer.RollBack(mark);
        return false;
    }

    if (reliable) {
        packet.Track(NetRpcItemOf(stream.object, call.sequence, stream.epoch));
    }

    return true;
}

bool NetClientRpcs::WriteFrames(NetPacketWriter& packet, NetStatBlock* stats) noexcept {
    if (!started_ || closed_ || overflowed_ || streams_.IsEmpty() ||
        replication_->IndexBits() == 0) {
        return false;
    }

    const auto count = static_cast<uint32>(streams_.Size());
    const uint32 first = cursor_ < count ? cursor_ : 0;
    const auto at = [&](uint32 step) noexcept -> Stream& {
        return *streams_[first + step < count ? first + step : first + step - count];
    };
    bool any = false;
    for (uint32 step = 0; step < count && !any; ++step) {
        const Stream& stream = at(step);
        any = !stream.unreliable.IsEmpty();
        for (usize call = 0; call < stream.reliable.Size() && !any; ++call) {
            any = !stream.reliable[call].inFlight && !stream.reliable[call].IsLarge();
        }
    }

    // 넣은 것을 적을 자리가 없으면 다음 단계에 다시 한다.
    if (!any || !written_.TryReserve(NetMaxPacketItems)) {
        return false;
    }

    NetBitWriter& writer = packet.BeginFrame(NetFrameKind::Rpc);
    const usize contentStart = writer.BitPosition();
    WriteRpcHeader(writer, worldEpoch_, replication_->IndexBits());
    written_.Clear();
    bool more = writer.HasOverflowed();
    Optional<RpcTime> lastTime;
    const auto take = [&](Stream& stream, uint32 call, bool reliable) noexcept {
        const Call& source = reliable ? stream.reliable[call] : stream.unreliable[call];
        const usize start = writer.BitPosition();
        if (written_.Size() == NetMaxPacketItems || (reliable && packet.RemainingItems() == 0) ||
            !TryWrite(packet, stream, source, reliable, lastTime ? &*lastTime : nullptr)) {
            return false;
        }

        if (source.live) {
            lastTime = source.time;
        }

        return written_
            .TryPushBack(Written{.stream = &stream,
                                 .call = call,
                                 .reliable = reliable,
                                 .start = static_cast<uint32>(start),
                                 .bits = static_cast<uint32>(writer.BitPosition() - start)})
            .IsOk();
    };

    // 신뢰 RPC가 먼저다. 못 넣은 객체는 다음 frame에서 맨 앞이다. 이번에 하나라도 넣었으면 그
    // 다음 객체가 맨 앞이다. 그러지 않으면 계속 부르는 객체 하나가 나머지를 굶긴다.
    for (uint32 step = 0; step < count && !more; ++step) {
        Stream& stream = at(step);
        const usize before = written_.Size();
        for (uint32 call = 0; call < stream.reliable.Size() && !more; ++call) {
            const auto ahead =
                static_cast<uint16>(stream.reliable[call].sequence - stream.reliable[0].sequence);
            if (ahead >= NetRpcWindow) {
                break; // 앞의 것이 확정돼야 간다
            }

            // 큰 것은 메시지로 간다. 뒤의 것은 먼저 가도 받는 쪽이 붙잡는다.
            if (!stream.reliable[call].inFlight && !stream.reliable[call].IsLarge() &&
                !take(stream, call, true)) {
                more = true;
                cursor_ = (first + step + (written_.Size() != before ? 1 : 0)) % count;
            }
        }
    }

    // 자리가 조금 남았으면 작은 비신뢰 RPC는 들어갈 수 있다.
    bool full = writer.HasOverflowed();
    for (uint32 step = 0; step < count && !full; ++step) {
        Stream& stream = at(step);
        for (uint32 call = 0; call < stream.unreliable.Size() && !full; ++call) {
            full = !take(stream, call, false);
            if (full && !more) {
                cursor_ = (first + step + (call != 0 ? 1 : 0)) % count;
            }
        }
    }

    more = more || full;
    if (written_.IsEmpty()) {
        packet.CancelFrame();
    } else {
        writer.WriteBool(false);
        if (packet.EndFrame()) {
            if (packet.WantsNote()) {
                NoteFrame(packet, contentStart);
            }

            Commit(stats);
        }
    }

    written_.Clear();
    if (!more) {
        cursor_ = first + 1 < count ? first + 1 : 0;
    }

    return more && packet.HasLedgerSpace();
}

void NetClientRpcs::Commit(NetStatBlock* stats) noexcept {
    for (const Written& entry : written_) {
        if (entry.reliable) {
            Call& call = entry.stream->reliable[entry.call];
            CountSent(call, stats);
            call.sent = true;
            call.inFlight = true;
        } else {
            const Call& call = entry.stream->unreliable[0];
            CountSent(call, stats);
            Count(StatRpcUnreliableSent, NetRpcTally::UnreliableSent, call.Schema(), stats);
            (void)entry.stream->unreliable.TryRemoveAt(0);
        }
    }
}

void NetClientRpcs::OnPacketFate(const NetPacketFate& fate, NetStatBlock* stats) noexcept {
    if (fate.number < firstPacket_) {
        return;
    }

    for (const NetPacketItem& item : fate.items) {
        if (item.kind == NetRpcItemKind) {
            Settle(item, fate.delivered, stats);
        }
    }
}

void NetClientRpcs::OnMessageDelivered(uint32 sequence, NetStatBlock* stats) noexcept {
    for (usize at = 0; at < messages_.Size(); ++at) {
        if (messages_[at].sequence == sequence) {
            const NetPacketItem item = messages_[at].item;
            (void)messages_.TryRemoveAt(at);
            Settle(item, true, stats);
            return;
        }
    }
}

void NetClientRpcs::Settle(const NetPacketItem& item, bool delivered,
                           NetStatBlock* stats) noexcept {
    const uint32* position = positions_.Find(uint32{item.id});
    if (position == nullptr) {
        return;
    }

    Stream& stream = *streams_[*position];
    for (usize at = 0; at < stream.reliable.Size(); ++at) {
        Call& call = stream.reliable[at];
        const NetPacketItem mine = NetRpcItemOf(stream.object, call.sequence, stream.epoch);
        if (mine.first != item.first || mine.second != item.second) {
            continue;
        }

        call.inFlight = false;
        if (delivered) {
            if (call.live) {
                Count(StatRpcConfirmed, NetRpcTally::Confirmed, call.Schema(), stats);
            }

            ReleaseBytes(stream, call);
            (void)stream.reliable.TryRemoveAt(at);
        }

        return;
    }
}

void NetClientRpcs::Close(NetRpcDrop why, NetStatBlock* stats) noexcept {
    closed_ = true;
    for (const UniquePtr<Stream>& stream : streams_) {
        DropCalls(*stream, why, stats);
    }

    streams_.Clear();
    positions_.Clear();
    messages_.Clear();
}

usize NetClientRpcs::PendingCalls() const noexcept {
    usize count = 0;
    for (const UniquePtr<Stream>& stream : streams_) {
        count += stream->unreliable.Size();
        for (const Call& call : stream->reliable) {
            count += call.live ? 1 : 0;
        }
    }

    return count;
}

Result<void> NetClientRpcs::DescribePending(StringBuilderBase& out) const noexcept {
    NetRpcNameCounts names;
    for (const UniquePtr<Stream>& stream : streams_) {
        for (const Call& call : stream->reliable) {
            if (call.live) {
                names.Add(call.type->Rpcs()[call.number].FullName());
            }
        }
    }

    return names.Write(out);
}

Result<void> NetClientRpcs::DescribeStream(NetObjectId object, uint64 nowNs,
                                           StringBuilderBase& out) const noexcept {
    for (const UniquePtr<Stream>& stream : streams_) {
        if (!(stream->object == object)) {
            continue;
        }

        out.AppendFormat("  RPCs to the server: epoch {}, next {}, ", stream->epoch, stream->next);
        NetRpcWaitList list(out);
        for (usize at = 0; at < stream->reliable.Size(); ++at) {
            const Call& call = stream->reliable[at];
            list.Add(call.sequence, call.live ? call.Schema().FullName() : StringView(),
                     WaitOf(*stream, at));
        }

        for (const Call& call : stream->unreliable) {
            list.AddUnreliable(call.Schema().FullName());
        }

        list.Finish();
        const uint64 waited = stream->reliable.IsEmpty()
                                  ? 0
                                  : stream->watch.WaitedNs(stream->reliable[0].sequence, nowNs);
        if (waited != 0) {
            out.AppendFormat("; the first for {:.1f} s", static_cast<double>(waited) / 1e9);
        }

        out.Append("\n");
    }

    return out.Status();
}

Result<void> NetClientRpcs::DescribeWaiting(const Guid& rpc,
                                            StringBuilderBase& out) const noexcept {
    NetRpcWaitingStreams streams(out);
    for (const UniquePtr<Stream>& stream : streams_) {
        usize count = 0;
        usize first = 0;
        for (usize at = 0; at < stream->reliable.Size(); ++at) {
            const Call& call = stream->reliable[at];
            if (call.live && call.Schema().function->id == rpc) {
                first = count++ == 0 ? at : first;
            }
        }

        streams.Add(0, stream->object, count,
                    count != 0 ? WaitOf(*stream, first) : NetRpcWait::Send);
    }

    streams.Finish();
    return out.Status();
}

} // namespace rocks::net
