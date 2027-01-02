#include "NetRpcInbox.h"

#include "NetClientReferences.h"
#include "NetCorruptRead.h"
#include "NetReplicationLog.h"
#include "NetRpcArguments.h"
#include "NetRpcNameCounts.h"
#include "NetRpcWait.h"
#include "NetStateTextParts.h"

#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <Object/FunctionCall.h>
#include <Object/RpcSend.h>
#include <Platform/Fatal.h>

namespace rocks::net {

struct NetRpcInbox::Call {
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
    Flow* flow = nullptr; // 대기열에 있는 동안 있다
    uint64 serverTick = 0;
    usize bytes = 0;     // 상한에 세는 크기
    uint16 sequence = 0; // 신뢰 RPC만
    uint8 number = 0;
    bool reliable = false;
    bool large = false;
    NetRpcHeadWatch watch{}; // 맨 앞이 된 때부터 본다
};

// 앞의 것보다 먼저 온 RPC 하나다.
struct NetRpcInbox::Held {
    uint16 sequence = 0;
    UniquePtr<Call> call;
};

struct NetRpcInbox::Flow {
    Flow() noexcept : held(NetAllocator()), parts(NetAllocator()) {
    }

    ObjectHandle FindPart(uint32 number) const noexcept {
        for (const NetRpcOwnPart& part : parts) {
            if (part.number == number) {
                return part.object;
            }
        }

        return ObjectHandle{};
    }

    bool HasCalls() const noexcept {
        return reliable + unreliable != 0;
    }

    usize FindHeld(uint16 sequence) const noexcept {
        usize at = 0;
        while (at < held.Size() && held[at].sequence != sequence) {
            ++at;
        }

        return at;
    }

    // 다음에 기다리는 순번에서 얼마나 뒤의 것인지다. 이미 받은 것이면 음수다.
    int32 Ahead(uint16 received) const noexcept {
        const int32 offset = NetRpcSequenceOffset(expected, received);
        const bool known =
            offset > 0 && ((empty >> (offset - 1) & 1) != 0 ||
                           FindHeld(static_cast<uint16>(expected + offset)) < held.Size());
        return known ? -1 : offset;
    }

    uint16 expected = 0;
    // 앞의 것보다 먼저 온 빈 순번이다. bit n이 expected + 1 + n이다.
    uint32 empty = 0;
    static_assert(NetRpcWindow - 1 <= 32);
    Array<Held> held;
    // 대기열에 있는 것의 수다.
    uint32 reliable = 0;
    uint32 unreliable = 0;
    // 붙잡은 것과 대기열의 신뢰 RPC의 크기다. 큰 인자는 따로 센다.
    usize bytes = 0;
    usize largeBytes = 0;
    // 이 번째 Run에서는 신뢰 RPC를 더 돌리지 않는다.
    uint64 blockedRun = 0;
    // 그 까닭이 메모리면 같은 수다.
    uint64 starvedRun = 0;
    // NoteStalls가 이 번째에 이 흐름의 맨 앞을 보았다.
    uint64 stallPass = 0;
    // 다 돌면 parts를 host가 놓게 한다.
    bool dropsParts = false;
    // 번호를 비운 객체의 그 번호다(Keep). 아니면 null이다.
    NetObjectId kept{};
    // 번호로 찾을 수 없는 객체의 부분이다. 그때까지 자리만 있다(NoteParts).
    Array<NetRpcOwnPart> parts;
};

enum class NetRpcInbox::Readiness : uint8 {
    Ready,
    Waiting, // 만들거나 시작하기를 기다린다
    Gone,    // 이쪽에 없거나 버렸거나 끝나는 중이다
};

NetRpcInbox::NetRpcInbox(NetClientReplication& owner) noexcept
    : owner_(&owner), references_(owner, *owner.references_, *owner.registry_, owner.access_,
                                  owner.placed_, owner.maxObjects_),
      flows_(NetAllocator()), kept_(NetAllocator()), queue_(NetAllocator()), read_(NetAllocator()) {
}

NetRpcInbox::~NetRpcInbox() = default;

void NetRpcInbox::Count(const NetStat& stat) noexcept {
    if (stats_ != nullptr) {
        stats_->Add(stat);
    }
}

void NetRpcInbox::CountDrop(NetRpcDrop why, const NetRpcSchema* rpc,
                            const NetRpcLogLine& line) noexcept {
    CountRpcDrop(stats_, NetRpcStage::Receive, why);
    if (rpc != nullptr) {
        owner_->RpcMeter().AddDrop(rpc->function->id, NetRpcStage::Receive, why);
    }

    owner_->RpcLog().WriteDrop("received and dropped", why, line);
}

NetRpcLogLine NetRpcInbox::LineOf(const Call& call) noexcept {
    return {.rpc = call.Schema().FullName(),
            .object = call.target,
            .hasSequence = call.reliable,
            .sequence = call.sequence,
            .arguments = &call.arguments,
            .references = &references_};
}

void NetRpcInbox::CountDrop(NetRpcDrop why, const Call& call) noexcept {
    NetRpcLogLine line;
    if (owner_->RpcLog().IsOn()) {
        references_.Begin(const_cast<Array<NetPlacedName>&>(call.placed));
        line = LineOf(call);
    }

    CountDrop(why, &call.Schema(), line);
}

void NetRpcInbox::CountReceived(const NetRpcSchema* rpc) noexcept {
    Count(StatRpcReceived);
    if (rpc != nullptr) {
        owner_->RpcMeter().Add(rpc->function->id, NetRpcTally::Received);
    }
}

void NetRpcInbox::PublishGauges() noexcept {
    if (stats_ != nullptr) {
        stats_->Set(StatRpcQueueDepth, static_cast<double>(queue_.Size()));
        stats_->Set(StatRpcWaiting, static_cast<double>(heldCount_));
    }
}

NetRpcInbox::Flow* NetRpcInbox::FindFlow(uint32 index) const noexcept {
    const UniquePtr<Flow>* found = flows_.Find(index);
    return found != nullptr ? found->Get() : nullptr;
}

template <class Test>
bool NetRpcInbox::AnyKept(ObjectHandle root, Test&& test) const noexcept {
    for (const UniquePtr<Flow>& flow : kept_) {
        if (!root.IsNull() && flow->FindPart(0) == root && test(*flow)) {
            return true;
        }
    }

    return false;
}

bool NetRpcInbox::HasCalls(uint32 index, const NetClientReplication::Slot& slot) const noexcept {
    if (queue_.IsEmpty()) {
        return false;
    }

    const Flow* flow = FindFlow(index);
    return (flow != nullptr && flow->HasCalls()) ||
           AnyKept(RootOf(slot), [](const Flow& kept) noexcept { return kept.HasCalls(); });
}

bool NetRpcInbox::IsStarved(uint32 index, const NetClientReplication::Slot& slot) const noexcept {
    const auto starved = [this](const Flow& flow) noexcept {
        return runs_ != 0 && flow.HasCalls() && flow.starvedRun == runs_;
    };
    const Flow* flow = FindFlow(index);
    return (flow != nullptr && starved(*flow)) || AnyKept(RootOf(slot), starved);
}

Result<void> NetRpcInbox::Read(NetBitReader& reader, uint32 index,
                               const NetClientReplication::Slot* slot, uint64 serverTick) noexcept {
    read_.Clear();
    lost_ = 0;
    known_ = slot != nullptr && !slot->stale;
    const Flow* flow = known_ ? FindFlow(index) : nullptr;
    uint32 reliable = 0;
    uint32 unreliable = 0;
    while (reader.ReadBool()) {
        const NetRpcItem item = ReadRecordRpc(reader);
        NetBitReader arguments = reader;
        reader.SkipBits(item.length);
        // 보내는 쪽은 창과 비신뢰의 상한보다 많이 싣지 않는다.
        const bool tooMany =
            item.reliable ? ++reliable > NetRpcWindow : ++unreliable > NetRpcOutbox::MaxUnreliable;
        if (reader.HasFailed() || tooMany) {
            return Corrupt(reader);
        }

        Arrived arrived{
            .target = {.object = NetObjectId(index, slot != nullptr ? slot->generation : uint8{0}),
                       .part = item.part},
            .sequence = item.sequence,
            .reliable = item.reliable,
            .live = item.live};
        arrived.received = item.reliable && known_ &&
                           (flow != nullptr ? flow->Ahead(item.sequence)
                                            : NetRpcSequenceOffset(0, item.sequence)) < 0;
        if (!known_ && item.live) {
            arrived.drop = NetRpcDrop::NoObject;
        } else if (item.live && !arrived.received) {
            if (auto read = ReadCall(arguments, item, index, *slot, serverTick, arrived); !read) {
                if (read.Error() == ErrorCode::OutOfMemory) {
                    Count(StatRpcRetried);
                } else {
                    reader.MarkFailed();
                }

                return read;
            }
        }

        if (!read_.TryPushBack(Move(arrived))) {
            if (item.reliable) {
                Count(StatRpcRetried);
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            ++lost_;
        }
    }

    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    return read_.IsEmpty() || !known_ ? Result<void>::Success() : TryReserve(index, *slot);
}

Result<void> NetRpcInbox::ReadLarge(NetBitReader& reader, const NetRpcItem& item,
                                    const NetClientReplication::Slot* slot,
                                    uint64 serverTick) noexcept {
    const NetRpcDrop refused = stopped_ != NetRpcDrop::None ? stopped_
                               : slot == nullptr            ? NetRpcDrop::NoObject
                               : !slot->hasStream || slot->stream != item.stream
                                   ? NetRpcDrop::StaleEpoch
                                   : NetRpcDrop::None;
    if (refused != NetRpcDrop::None) {
        // 자리를 이어받은 다른 객체의 RPC로 세지 않는다.
        const auto* part = slot != nullptr && slot->generation == item.object.Generation()
                               ? NetClientReplication::FindPart(*slot, item.part)
                               : nullptr;
        const NetTypeSchema* type =
            part != nullptr && part->ref.IsValid() ? owner_->store_.Type(part->ref).Get() : nullptr;
        const NetRpcSchema* rpc = type != nullptr && item.number < type->Rpcs().Size()
                                      ? &type->Rpcs()[item.number]
                                      : nullptr;
        CountReceived(rpc);
        CountDrop(refused, rpc,
                  {.rpc = rpc != nullptr ? rpc->FullName() : StringView(),
                   .object = {.object = item.object, .part = item.part},
                   .hasSequence = true,
                   .sequence = item.sequence});
        return Result<void>::Success();
    }

    const uint32 index = item.object.Index();
    const Flow* flow = FindFlow(index);
    const uint16 expected = flow != nullptr ? flow->expected : uint16{0};
    if (const auto ahead = static_cast<int16>(static_cast<uint16>(item.sequence - expected));
        ahead < 0) {
        Count(StatRpcDuplicate); // 파괴와 함께 온 빈 순번이 먼저 닿았다
        return Result<void>::Success();
    } else if (ahead > 0) {
        Log::Error(LogNetRepl,
                   "A large RPC of object {Index} arrived as number {Sequence}, but {Expected} is "
                   "next",
                   index, uint32{item.sequence}, uint32{expected});
        return Corrupt(reader);
    }

    read_.Clear();
    lost_ = 0;
    known_ = true;
    Arrived arrived{.target = {.object = item.object, .part = item.part},
                    .sequence = item.sequence,
                    .reliable = true,
                    .live = true};
    if (auto read = ReadCall(reader, item, index, *slot, serverTick, arrived); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            Count(StatRpcRetried);
        } else {
            reader.MarkFailed();
        }

        return read;
    }

    if (!read_.TryPushBack(Move(arrived))) {
        Count(StatRpcRetried);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto reserved = TryReserve(index, *slot); !reserved) {
        return reserved;
    }

    Accept(index);
    return Result<void>::Success();
}

// reader는 인자의 처음이다.
Result<void> NetRpcInbox::ReadCall(NetBitReader& reader, const NetRpcItem& item, uint32 index,
                                   const NetClientReplication::Slot& slot, uint64 serverTick,
                                   Arrived& arrived) noexcept {
    const auto* part = NetClientReplication::FindPart(slot, item.part);
    if (part == nullptr || !part->ref.IsValid()) {
        arrived.drop = NetRpcDrop::NoObject; // 구성이 엇갈렸다
        return Result<void>::Success();
    }

    const SharedPtr<const NetTypeSchema>& type = owner_->store_.Type(part->ref);
    if (item.number >= type->Rpcs().Size()) {
        Log::Error(LogNetRepl, "The server called RPC {Number} of {Type}, which has only {Count}",
                   uint32{item.number}, type->Schema().Name(), type->Rpcs().Size());
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const NetRpcSchema& schema = type->Rpcs()[item.number];
    if (schema.Net().target == RpcTarget::Server || schema.Net().reliable != item.reliable) {
        Log::Error(LogNetRepl, "The server called {Rpc} in a way that it does not allow",
                   schema.FullName());
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    arrived.rpc = &schema;
    const auto refuse = [&]() noexcept {
        arrived.call.Reset();
        if (item.reliable) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        arrived.drop = NetRpcDrop::NoMemory; // 비신뢰는 다시 오지 않는다
        return Result<void>::Success();
    };

    auto made = UniquePtr<Call>::TryMake(NetAllocator());
    if (!made) {
        return refuse();
    }

    arrived.call = Move(made.Value());
    Call& call = *arrived.call;
    call.type = type;
    call.target = {.object = NetObjectId(index, slot.generation), .part = item.part};
    call.serverTick = serverTick;
    call.sequence = item.sequence;
    call.number = item.number;
    call.reliable = item.reliable;
    call.large = item.large;
    references_.Begin(call.placed);
    usize blockBytes = 0;
    const usize from = reader.BitPosition();
    const auto read = call.arguments.TryRead(
        schema, reader, {.references = &references_, .blockBytes = &blockBytes});
    if (!read && IsTransient(read.Error())) {
        return refuse();
    }

    if (!read || reader.HasFailed() || reader.BitPosition() - from != item.length) {
        const ErrorCode error = read ? ErrorCode::CorruptData : read.Error();
        Log::Error(LogNetRepl, "The arguments of {Rpc} from the server cannot be read: {Error}",
                   schema.FullName(), ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    call.bytes = sizeof(Call) + schema.arguments->StateSize() + blockBytes +
                 call.placed.Size() * sizeof(NetPlacedName);
    return Result<void>::Success();
}

Result<void> NetRpcInbox::TryReserve(uint32 index,
                                     const NetClientReplication::Slot& slot) noexcept {
    const auto reserve = [&]() noexcept -> Result<void> {
        Flow* flow = FindFlow(index);
        if (flow == nullptr) {
            auto made = UniquePtr<Flow>::TryMake(NetAllocator());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            // 흐름마다 하나다. 옮겨도 합은 그대로다(Keep).
            if (auto reserved = kept_.TryEnsureCapacity(kept_.Size() + flows_.Count() + 1);
                !reserved) {
                return reserved;
            }

            flow = made.Value().Get();
            if (auto added = flows_.Insert(index, Move(made.Value())); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (auto reserved = flow->parts.TryEnsureCapacity(slot.parts.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = flow->held.TryEnsureCapacity(flow->held.Size() + read_.Size());
            !reserved) {
            return reserved;
        }

        return queue_.TryEnsureCapacity(queue_.Size() + flow->held.Size() + read_.Size());
    };
    if (reserve()) {
        return Result<void>::Success();
    }

    for (const Arrived& arrived : read_) {
        if (arrived.reliable) {
            Count(StatRpcRetried);
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (Arrived& arrived : read_) {
        if (arrived.call) {
            arrived.call.Reset();
            arrived.drop = NetRpcDrop::NoMemory;
        }
    }

    return Result<void>::Success();
}

void NetRpcInbox::Accept(uint32 index) noexcept {
    if (read_.IsEmpty() && lost_ == 0) {
        return;
    }

    Flow* flow = known_ ? FindFlow(index) : nullptr;
    for (Arrived& arrived : read_) {
        AcceptOne(flow, arrived);
    }

    read_.Clear();
    for (; lost_ != 0; --lost_) {
        CountReceived(nullptr);
        CountDrop(NetRpcDrop::NoMemory, nullptr, {});
    }

    if (overflowed_) {
        // 앞의 것을 잃었으므로 뒤의 것을 돌리지 않는다. 접속은 곧 닫힌다.
        Stop(NetRpcDrop::Disconnected);
    }

    PublishGauges();
}

void NetRpcInbox::AcceptOne(Flow* flow, Arrived& arrived) noexcept {
    // 흐름이 없으면 받을 객체가 없는 것이다. 순번도 적지 않는다.
    const int32 ahead = arrived.reliable && flow != nullptr ? flow->Ahead(arrived.sequence) : 0;
    // 앞 항목이 기다리는 순번을 옮겼어도 읽을 때의 판정을 따른다. 인자를 읽지 않았다.
    if (ahead < 0 || arrived.received) {
        Count(StatRpcDuplicate);
        return;
    }

    CountReceived(arrived.rpc);
    if (!arrived.live) {
        Count(StatRpcEmpty);
    }

    if (arrived.call && stopped_ != NetRpcDrop::None) {
        arrived.call.Reset();
        arrived.drop = stopped_;
    } else if (arrived.call && !arrived.reliable && flow->unreliable >= MaxUnreliable) {
        arrived.call.Reset();
        arrived.drop = NetRpcDrop::NotStarted;
    } else if (arrived.call && arrived.reliable && !HasRoom(*flow, *arrived.call)) {
        arrived.call.Reset();
        arrived.drop = NetRpcDrop::Disconnected;
    }

    if (arrived.drop != NetRpcDrop::None) {
        CountDrop(arrived.drop, arrived.rpc,
                  {.rpc = arrived.rpc != nullptr ? arrived.rpc->FullName() : StringView(),
                   .object = arrived.target,
                   .hasSequence = arrived.reliable,
                   .sequence = arrived.sequence});
    }

    if (flow == nullptr) {
        return;
    }

    if (!arrived.reliable) {
        if (arrived.call) {
            Enqueue(*flow, Move(arrived.call));
        }

        return;
    }

    if (arrived.call) {
        (arrived.call->large ? flow->largeBytes : flow->bytes) += arrived.call->bytes;
    }

    if (ahead != 0) {
        if (!arrived.call) {
            flow->empty |= uint32{1} << (ahead - 1);
            return;
        }

        ++heldCount_;
        if (!flow->held.TryPushBack(Held{.sequence = static_cast<uint16>(flow->expected + ahead),
                                         .call = Move(arrived.call)})) {
            platform::Fatal("a received RPC had no reserved place in its stream");
        }

        return;
    }

    if (arrived.call) {
        Enqueue(*flow, Move(arrived.call));
    }

    for (bool known = true; known;) {
        ++flow->expected;
        known = (flow->empty & 1) != 0;
        flow->empty >>= 1;
        if (const usize at = flow->FindHeld(flow->expected); at < flow->held.Size()) {
            UniquePtr<Call> ready = Move(flow->held[at].call);
            (void)flow->held.TryRemoveAtSwap(at);
            --heldCount_;
            Enqueue(*flow, Move(ready));
            known = true;
        }
    }
}

bool NetRpcInbox::HasRoom(const Flow& flow, const Call& call) noexcept {
    const usize count = flow.reliable + flow.held.Size();
    const usize bytes = (call.large ? flow.largeBytes : flow.bytes) + call.bytes;
    // 비어 있으면 크기와 무관하게 하나는 받는다.
    if (count == 0 ||
        (count < MaxQueuedCalls && bytes <= (call.large ? MaxQueuedLargeBytes : MaxQueuedBytes))) {
        return true;
    }

    overflowed_ = true;
    stopped_ = NetRpcDrop::Disconnected;
    NetRpcNameCounts names;
    for (const UniquePtr<Call>& waiting : queue_) {
        if (waiting->reliable && waiting->flow == &flow) {
            names.Add(waiting->Schema().FullName());
        }
    }

    for (const Held& held : flow.held) {
        names.Add(held.call->Schema().FullName());
    }

    StringBuilder<256> text(NetAllocator());
    (void)names.Write(text);
    Log::Error(LogNetRepl,
               "Object {Index} has not started for so long that {Count} reliable RPCs ({Bytes} "
               "bytes) wait for it and {Rpc} does not fit. The connection cannot go on: {Waiting}",
               call.target.object.Index(), count, flow.bytes + flow.largeBytes,
               call.Schema().FullName(), text.View());
    return false;
}

void NetRpcInbox::Enqueue(Flow& flow, UniquePtr<Call> call) noexcept {
    ++(call->reliable ? flow.reliable : flow.unreliable);
    call->flow = &flow;
    if (!queue_.TryPushBack(Move(call))) {
        platform::Fatal("a received RPC had no reserved place in the queue");
    }
}

void NetRpcInbox::DropHeld(Flow& flow, NetRpcDrop why) noexcept {
    for (const Held& held : flow.held) {
        flow.bytes -= held.call->bytes;
        --heldCount_;
        CountDrop(why, *held.call);
    }

    flow.held.Clear();
}

void NetRpcInbox::Restart(uint32 index) noexcept {
    if (Flow* flow = FindFlow(index); flow != nullptr) {
        DropHeld(*flow, NetRpcDrop::StaleEpoch);
        flow->expected = 0;
        flow->empty = 0;
        PublishGauges();
    }
}

void NetRpcInbox::Remove(uint32 index, NetRpcDrop why) noexcept {
    Flow* flow = FindFlow(index);
    if (flow == nullptr) {
        return;
    }

    if (running_) {
        platform::Fatal("an object was removed while an RPC from the server was running");
    }

    DropHeld(*flow, why);
    if (flow->HasCalls()) {
        usize kept = 0;
        for (usize at = 0; at < queue_.Size(); ++at) {
            if (queue_[at]->flow == flow) {
                CountDrop(why, *queue_[at]);
                continue;
            }

            if (kept != at) {
                queue_[kept] = Move(queue_[at]);
            }

            ++kept;
        }

        (void)queue_.TryRemoveAt(kept, queue_.Size() - kept);
    }

    (void)flows_.Erase(index);
    PublishGauges();
}

bool NetRpcInbox::Keep(uint32 index, const NetClientReplication::Slot& slot,
                       bool dropsParts) noexcept {
    const ObjectHandle root = RootOf(slot);
    Flow* flow = FindFlow(index);
    if (flow == nullptr || !flow->HasCalls()) {
        Remove(index, NetRpcDrop::NoObject);
        // 앞의 번호로 받은 것이 이 부분들을 아직 부를 수 있다. 다 돌면 함께 놓는다.
        bool kept = false;
        for (const UniquePtr<Flow>& earlier : kept_) {
            if (!root.IsNull() && earlier->FindPart(0) == root) {
                earlier->dropsParts = earlier->dropsParts || dropsParts;
                kept = true;
            }
        }

        return kept;
    }

    if (running_) {
        platform::Fatal("the number of an object was freed while an RPC from the server ran");
    }

    DropHeld(*flow, NetRpcDrop::NoObject); // 앞의 것이 오지 않는다
    flow->kept = NetObjectId(index, slot.generation);
    flow->dropsParts = dropsParts;
    NoteParts(*flow, slot);

    if (!kept_.TryPushBack(Move(*flows_.Find(index)))) {
        platform::Fatal("a stream of RPCs had no reserved place after its object was released");
    }

    (void)flows_.Erase(index);
    PublishGauges();
    return true;
}

void NetRpcInbox::EndKept(usize at) noexcept {
    const ObjectHandle root = kept_[at]->FindPart(0);
    const bool drops = kept_[at]->dropsParts;
    (void)kept_.TryRemoveAtSwap(at);
    if (!drops) {
        return;
    }

    for (const UniquePtr<Flow>& other : kept_) {
        if (other->FindPart(0) == root) {
            other->dropsParts = true;
            return;
        }
    }

    owner_->host_->DropKeptParts(root);
}

void NetRpcInbox::NoteParts(Flow& flow, const NetClientReplication::Slot& slot) const noexcept {
    flow.parts.Clear();
    for (usize number = 0; number < slot.parts.Size(); ++number) {
        // 자리는 RPC를 받을 때 잡았다. 그 뒤에 더한 부분은 모를 수 있다.
        const auto& part = slot.parts[number];
        if (part.made && flow.parts.Size() < flow.parts.Capacity()) {
            (void)flow.parts.TryPushBack(
                NetRpcOwnPart{.number = NetClientReplication::PartNumber(slot, number),
                              .object = owner_->store_.Object(part.ref)});
        }
    }
}

void NetRpcInbox::Clear(NetRpcDrop why) noexcept {
    if (running_) {
        platform::Fatal("the RPCs from the server were cleared while one was running");
    }

    for (const UniquePtr<Call>& call : queue_) {
        CountDrop(why, *call);
    }

    flows_.ForEach([&](const uint32&, const UniquePtr<Flow>& flow) noexcept {
        for (const Held& held : flow->held) {
            CountDrop(why, *held.call);
        }
    });
    queue_.Clear();
    flows_.Clear();
    while (!kept_.IsEmpty()) {
        EndKept(kept_.Size() - 1);
    }

    read_.Clear();
    lost_ = 0;
    heldCount_ = 0;
    overflowed_ = false;
    stopped_ = NetRpcDrop::None;
    PublishGauges();
}

void NetRpcInbox::Stop(NetRpcDrop why) noexcept {
    if (running_) {
        stopped_ = why; // Run이 나머지를 버린다
        return;
    }

    const bool overflowed = overflowed_;
    Clear(why);
    overflowed_ = overflowed;
    stopped_ = why;
}

void NetRpcInbox::Run(bool last) noexcept {
    if (queue_.IsEmpty()) {
        return;
    }

    running_ = true;
    ++runs_;
    usize kept = 0;
    // 도는 동안에는 받지 않으므로 늘지 않고, 흐름도 그대로다.
    for (usize at = 0; at < queue_.Size(); ++at) {
        UniquePtr<Call> call = Move(queue_[at]);
        Flow& flow = *call->flow;
        if (stopped_ != NetRpcDrop::None) {
            CountDrop(stopped_, *call); // 앞의 본문이 접속을 끝냈다
        } else if (!TryRun(*call, flow, last)) {
            if (call->reliable) {
                flow.blockedRun = runs_;
            }

            queue_[kept++] = Move(call);
            continue;
        }

        --(call->reliable ? flow.reliable : flow.unreliable);
        (call->large ? flow.largeBytes : flow.bytes) -= call->reliable ? call->bytes : 0;
    }

    (void)queue_.TryRemoveAt(kept, queue_.Size() - kept);
    running_ = false;
    for (usize at = kept_.Size(); at-- != 0;) {
        if (!kept_[at]->HasCalls()) {
            EndKept(at);
        }
    }

    if (stopped_ != NetRpcDrop::None) {
        Stop(stopped_);
    }

    PublishGauges();
}

NetRpcWait NetRpcInbox::WaitOf(const Call& call, bool isFirst) const noexcept {
    return !isFirst || IsBehindKept(call)                 ? NetRpcWait::Behind
           : runs_ != 0 && call.flow->starvedRun == runs_ ? NetRpcWait::Memory
                                                          : NetRpcWait::Start;
}

void NetRpcInbox::NoteStalls(uint64 nowNs) noexcept {
    if (!owner_->host_->HasStarted()) {
        return; // World를 시작할 때까지는 아무것도 돌지 않는다. 시작의 시간 초과가 알린다
    }

    ++stallPasses_;
    for (const UniquePtr<Call>& call : queue_) {
        Flow& flow = *call->flow;
        if (!call->reliable || flow.stallPass == stallPasses_) {
            continue; // 앞의 것이 막혀 있으면 그것이 알린다
        }

        flow.stallPass = stallPasses_;
        uint64 quiet = 0;
        const NetRpcWait wait = WaitOf(*call, true);
        if (wait != NetRpcWait::Behind && call->watch.Note(call->sequence, nowNs) &&
            stalls_.TryTake(nowNs, quiet)) {
            WarnNetRpcStall({.object = call->target.object,
                             .rpc = call->Schema().FullName(),
                             .wait = wait,
                             .waitedNs = call->watch.WaitedNs(call->sequence, nowNs),
                             .count = flow.reliable},
                            0, true, quiet);
        }
    }

    if (uint64 quiet = 0; stalls_.TryFlush(nowNs, quiet)) {
        WarnNetRpcStalls(0, true, quiet);
    }
}

void NetRpcInbox::DescribeStream(NetObjectId object, uint64 nowNs,
                                 StringBuilderBase& out) const noexcept {
    const Flow* current = FindFlow(object.Index());
    const auto describe = [&](const Flow& flow) noexcept {
        out.AppendFormat("  RPCs from the server: expects {}, ", flow.expected);
        NetRpcWaitList list(out);
        uint64 waited = 0;
        bool first = true;
        for (const UniquePtr<Call>& call : queue_) {
            if (!call || call->flow != &flow) {
                continue; // 도는 중이거나 이번 Run에서 끝났다
            }

            if (!call->reliable) {
                list.AddUnreliable(call->Schema().FullName());
                continue;
            }

            list.Add(call->sequence, call->Schema().FullName(), WaitOf(*call, first));
            waited = first ? call->watch.WaitedNs(call->sequence, nowNs) : waited;
            first = false;
        }

        for (const Held& held : flow.held) {
            list.Add(held.sequence, held.call->Schema().FullName(), NetRpcWait::Earlier);
        }

        list.Finish();
        if (waited != 0) {
            out.AppendFormat("; the first for {:.1f} s", static_cast<double>(waited) / 1e9);
        }

        out.Append("\n");
    };
    for (const UniquePtr<Flow>& flow : kept_) {
        if (flow->kept == object) {
            describe(*flow);
        }
    }

    if (const auto* slot = owner_->FindSlot(object.Index());
        current != nullptr && slot != nullptr && slot->generation == object.Generation() &&
        (current->expected != 0 || current->HasCalls() || !current->held.IsEmpty())) {
        describe(*current);
    }
}

void NetRpcInbox::DescribeWaiting(const Guid& rpc, StringBuilderBase& out) const noexcept {
    NetRpcWaitingStreams streams(out);
    const auto describe = [&](const Flow& flow, NetObjectId object) noexcept {
        usize count = 0;
        NetRpcWait wait = NetRpcWait::Earlier;
        bool first = true;
        for (const UniquePtr<Call>& call : queue_) {
            if (call && call->flow == &flow && call->reliable) {
                if (call->Schema().function->id == rpc) {
                    wait = count++ == 0 ? WaitOf(*call, first) : wait;
                }

                first = false;
            }
        }

        for (const Held& held : flow.held) {
            count += held.call->Schema().function->id == rpc ? 1 : 0;
        }

        streams.Add(0, object, count, wait);
    };
    flows_.ForEach([&](const uint32& index, const UniquePtr<Flow>& flow) noexcept {
        const auto* slot = owner_->FindSlot(index);
        describe(*flow, NetObjectId(index, slot != nullptr ? slot->generation : uint8{0}));
    });
    for (const UniquePtr<Flow>& flow : kept_) {
        describe(*flow, flow->kept);
    }

    streams.Finish();
}

ObjectHandle NetRpcInbox::RootOf(const Call& call) const noexcept {
    if (!call.flow->kept.IsNull()) {
        return call.flow->FindPart(0);
    }

    const auto* slot = owner_->FindSlot(call.target.object.Index());
    return slot != nullptr && slot->generation == call.target.object.Generation() ? RootOf(*slot)
                                                                                  : ObjectHandle{};
}

ObjectHandle NetRpcInbox::RootOf(const NetClientReplication::Slot& slot) const noexcept {
    return slot.spawned ? owner_->store_.Object(slot.parts[0].ref) : ObjectHandle{};
}

bool NetRpcInbox::IsBehindKept(const Call& call) const noexcept {
    return !kept_.IsEmpty() && AnyKept(RootOf(call), [this](const Flow& flow) noexcept {
        return flow.blockedRun == runs_;
    });
}

bool NetRpcInbox::TryRun(const Call& call, Flow& flow, bool last) noexcept {
    if (call.reliable && (flow.blockedRun == runs_ || IsBehindKept(call))) {
        return false; // 같은 객체의 앞의 것이 남았다
    }

    ObjectHandle object;
    switch (Ask(call, object)) {
    case Readiness::Gone:
        CountDrop(NetRpcDrop::NoObject, call);
        return true;
    case Readiness::Waiting:
        if (call.reliable || !last) {
            return false;
        }

        CountDrop(NetRpcDrop::NotStarted, call);
        return true;
    case Readiness::Ready:
        break;
    }

    bool later = false;
    const NetRpcDrop why = Invoke(call, object, later);
    if (later && call.reliable) {
        flow.starvedRun = runs_;
        return false;
    }

    if (why != NetRpcDrop::None) {
        CountDrop(why, call);
    } else {
        Count(StatRpcExecuted);
        owner_->RpcMeter().Add(call.Schema().function->id, NetRpcTally::Executed);
    }

    return true;
}

NetRpcInbox::Readiness NetRpcInbox::Ask(const Call& call, ObjectHandle& object) const noexcept {
    if (!call.flow->kept.IsNull()) {
        object = call.flow->FindPart(call.target.part);
        const ObjectHandle root = call.flow->FindPart(0);
        return object.IsNull() || root.IsNull() ? Readiness::Gone : AskHost(root, object);
    }

    const auto* slot = owner_->FindSlot(call.target.object.Index());
    if (slot == nullptr || slot->generation != call.target.object.Generation() || slot->discarded) {
        return Readiness::Gone;
    }

    const auto* part = NetClientReplication::FindPart(*slot, call.target.part);
    if (part == nullptr || !part->ref.IsValid() || part->discarded) {
        return Readiness::Gone;
    }

    if (!slot->spawned || !slot->finished || !part->made || !part->finished) {
        return Readiness::Waiting;
    }

    object = owner_->store_.Object(part->ref);
    return AskHost(owner_->store_.Object(slot->parts[0].ref), object);
}

NetRpcInbox::Readiness NetRpcInbox::AskHost(ObjectHandle root, ObjectHandle object) const noexcept {
    if (owner_->host_->PhaseOf(root, root) == NetObjectPhase::Ending) {
        return Readiness::Gone;
    }

    switch (owner_->host_->PhaseOf(root, object)) {
    case NetObjectPhase::Playing: // 시작 함수가 아직 끝나지 않았을 수 있다
    case NetObjectPhase::BeforePlay:
        return owner_->host_->WaitsToStart(root, object) ? Readiness::Waiting : Readiness::Ready;
    case NetObjectPhase::Ending:
        break;
    }

    return Readiness::Gone;
}

NetRpcDrop NetRpcInbox::Invoke(const Call& call, ObjectHandle object, bool& later) noexcept {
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

    references_.Begin(const_cast<Array<NetPlacedName>&>(call.placed));
    if (!call.flow->kept.IsNull()) {
        references_.SetOwn(call.flow->kept, call.flow->parts.View());
    }

    if (const auto stored = call.arguments.Store(frame, {.references = &references_}); !stored) {
        return postpone(stored.Error(), NetRpcDrop::NoObject);
    }

    // 본문이 부르는 것이 references_를 다시 쓰지는 않지만, 부르기 전의 답을 센다.
    if (references_.HasUnresolved()) {
        Count(StatRpcUnresolvedArg);
    }

    // 본문이 부르는 것의 줄보다 앞에 온다.
    if (owner_->RpcLog().IsOn()) {
        owner_->RpcLog().Write("runs:", LineOf(call));
    }

    owner_->NoteStep("ran", call.target.object, NetClientReplication::WholeObject,
                     call.Schema().FullName());
    const rocks::detail::RpcScope scope({.registry = owner_->registry_,
                                         .object = object,
                                         .target = call.Schema().Net().target,
                                         .serverTick = call.serverTick,
                                         .time = RpcTime::At(call.serverTick),
                                         .fromNetwork = true,
                                         .connection = 0,
                                         .caller = {}});
    return frame.Invoke(*owner_->registry_, owner_->access_, object) ? NetRpcDrop::None
                                                                     : NetRpcDrop::NoObject;
}

} // namespace rocks::net
