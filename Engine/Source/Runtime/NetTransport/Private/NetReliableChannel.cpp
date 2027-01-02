#include <NetTransport/NetReliableChannel.h>

#include <Core/Assert.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetMessageHead.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Memory.h>

namespace rocks::net {
namespace {

constexpr uint32 MessageSequenceMask = (1U << NetMessageHead::SequenceBits) - 1;
constexpr uint32 MessageMaxFragments = NetMessageHead::MaxFragments;
constexpr uint32 FragmentWordBits = 64;
constexpr uint32 FragmentWordCount = MessageMaxFragments / FragmentWordBits;

static_assert(NetMaxReliableMessageBytes == MessageMaxFragments * NetReliableFragmentBytes);
// 순번의 하위 bit만으로 창 안의 값이 하나로 정해진다.
static_assert(NetReliableWindow * 2 <= MessageSequenceMask + 1);
static_assert(NetMaxReliableMessageBytes <= NetReliableWindowBytes);

struct FragmentSet {
    uint64 words[FragmentWordCount] = {};

    bool Contains(uint32 index) const noexcept {
        return (words[index / FragmentWordBits] >> (index % FragmentWordBits) & 1) != 0;
    }

    void Add(uint32 index) noexcept {
        words[index / FragmentWordBits] |= uint64{1} << (index % FragmentWordBits);
    }

    void Remove(uint32 index) noexcept {
        words[index / FragmentWordBits] &= ~(uint64{1} << (index % FragmentWordBits));
    }
};

uint32 FragmentCountOf(usize byteCount) noexcept {
    return static_cast<uint32>((byteCount + NetReliableFragmentBytes - 1) /
                               NetReliableFragmentBytes);
}

// 창의 크기 합에 세는 값이다. 받는 쪽은 첫 조각에서 총수만 알므로 조각 단위로 올린다.
usize WindowCost(uint32 fragmentCount, usize byteCount) noexcept {
    return fragmentCount == 1 ? byteCount : fragmentCount * NetReliableFragmentBytes;
}

} // namespace

struct NetReliableChannel::Outgoing {
    explicit Outgoing(Allocator& allocator) noexcept : bytes(allocator), notes(allocator) {
    }

    Array<uint8> bytes;
    Array<uint8> notes;      // 조각마다의 쪽지와 첫 조각의 쪽지다
    usize noteBytes = 0;     // 그 가운데 조각마다의 것
    uint32 noteSet = 0;      // 쪽지의 번호를 푸는 표의 차례
    bool lacksNotes = false; // 만들거나 담을 메모리가 없었다
    FragmentSet pending;     // 실어야 할 조각
    FragmentSet delivered;   // 도착한 조각
    FragmentSet sent;        // 한 번이라도 실은 조각
    uint32 fragmentCount = 0;
    uint32 pendingCount = 0;
    uint32 deliveredCount = 0;
    uint32 lowestPending = 0; // 이보다 앞에는 실을 조각이 없다
    usize cost = 0;           // 창의 크기 합에 센 값
    bool isSecret = false;
};

struct NetReliableChannel::Incoming {
    explicit Incoming(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    FragmentSet received;
    uint32 fragmentCount = 0;
    uint32 receivedCount = 0;
    usize lastBytes = 0; // 마지막 조각의 크기
    usize cost = 0;
    bool isSecret = false;

    bool IsComplete() const noexcept {
        return receivedCount == fragmentCount;
    }
};

NetReliableChannel::NetReliableChannel() noexcept
    : sending_(NetAllocator()), waiting_(NetAllocator()), receiving_(NetAllocator()) {
}

NetReliableChannel::~NetReliableChannel() noexcept = default;

Result<void> NetReliableChannel::TryInitialize(const NetReliableDesc& desc) noexcept {
    if (desc.window == 0 || desc.window > NetReliableWindow ||
        (desc.window & (desc.window - 1)) != 0 || desc.maxMessageBytes == 0 ||
        desc.maxMessageBytes > NetMaxReliableMessageBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = sending_.TryResize(desc.window); !ready) {
        return ready;
    }

    // 상대의 창은 모르므로 받는 쪽은 늘 가장 큰 창이다.
    if (auto ready = receiving_.TryResize(NetReliableWindow); !ready) {
        return ready;
    }

    desc_ = desc;
    return Result<void>::Success();
}

NetMessageRoom NetReliableChannel::Room() const noexcept {
    const usize half = desc_.maxQueuedBytes / 2;
    const auto roomAfter = [&](usize queued) noexcept {
        const usize used = queued + NetReliableMessageCost;
        const usize free = half > used ? half - used : 0;
        return free < desc_.maxMessageBytes ? free : desc_.maxMessageBytes;
    };
    return NetMessageRoom{.now = roomAfter(queuedBytes_), .largest = roomAfter(0)};
}

Result<uint32> NetReliableChannel::TryQueue(Span<const uint8> message,
                                            const NetMessageOptions& options) noexcept {
    if (message.IsEmpty() || message.Size() > desc_.maxMessageBytes) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const usize cost = message.Size() + NetReliableMessageCost;
    if (cost > desc_.maxQueuedBytes || queuedBytes_ > desc_.maxQueuedBytes - cost) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    auto created = UniquePtr<Outgoing>::TryMake(NetAllocator(), NetAllocator());
    if (!created) {
        return Result<uint32>::Failure(created.Error());
    }

    Outgoing& entry = *created.Value();
    if (auto copied = entry.bytes.TryAppend(message); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    entry.isSecret = options.isSecret;
    // 쪽지는 대기 상한에 세지 않는다. 캡처를 켜도 보내는 것이 달라지지 않는다.
    entry.noteBytes = options.note.Size();
    entry.noteSet = noteSet_;
    entry.lacksNotes = options.isNoteCut;
    if (!entry.notes.TryAppend(options.note) || !entry.notes.TryAppend(options.firstNote)) {
        entry.notes.Reset();
        entry.noteBytes = 0;
        entry.lacksNotes = true;
    }

    entry.fragmentCount = FragmentCountOf(message.Size());
    entry.pendingCount = entry.fragmentCount;
    for (uint32 index = 0; index < entry.fragmentCount; ++index) {
        entry.pending.Add(index);
    }

    if (auto queued = waiting_.TryPushBack(Move(created.Value())); !queued) {
        return Result<uint32>::Failure(queued.Error());
    }

    queuedBytes_ += cost;
    waitingBytes_ += message.Size();
    const uint32 sequence = nextQueued_++;
    AdmitWaiting();
    return Result<uint32>::Success(sequence);
}

void NetReliableChannel::AdmitWaiting() noexcept {
    while (waitingBegin_ != waiting_.Size() && nextSending_ - oldest_ < desc_.window) {
        UniquePtr<Outgoing>& entry = waiting_[waitingBegin_];
        const usize cost = WindowCost(entry->fragmentCount, entry->bytes.Size());
        if (sendingBytes_ + cost > NetReliableWindowBytes) {
            break;
        }

        entry->cost = cost;
        sendingBytes_ += cost;
        waitingBytes_ -= entry->bytes.Size();
        pendingFragments_ += entry->pendingCount;
        sending_[nextSending_ % desc_.window] = Move(entry);
        ++nextSending_;
        ++waitingBegin_;
    }

    // 앞의 빈 칸이 절반을 넘으면 한꺼번에 당긴다. 메시지마다 드는 비용은 상수다.
    if (waitingBegin_ != 0 && waitingBegin_ * 2 >= waiting_.Size()) {
        (void)waiting_.TryRemoveAt(0, waitingBegin_);
        waitingBegin_ = 0;
    }
}

bool NetReliableChannel::WriteNext(NetPacketWriter& packet, NetStatBlock& stats) noexcept {
    if (pendingFragments_ == 0) {
        return false;
    }

    while (sending_[firstPending_ % desc_.window]->pendingCount == 0) {
        ++firstPending_;
        ROCKS_ASSERT(firstPending_ != nextSending_);
    }

    const uint32 sequence = firstPending_;
    Outgoing& entry = *sending_[sequence % desc_.window];
    while (!entry.pending.Contains(entry.lowestPending)) {
        ++entry.lowestPending;
    }

    const uint32 fragment = entry.lowestPending;
    const usize offset = fragment * NetReliableFragmentBytes;
    const usize rest = entry.bytes.Size() - offset;
    const usize byteCount = rest < NetReliableFragmentBytes ? rest : NetReliableFragmentBytes;
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Message);
    const NetMessageHead head{.sequence = sequence,
                              .fragment = fragment,
                              .fragmentCount = entry.fragmentCount,
                              .isSecret = entry.isSecret};
    head.Write(bits);
    bits.WriteBytes(Span<const uint8>(entry.bytes.Data() + offset, byteCount));
    packet.Track({.kind = NetPacketItemMessage, .id = fragment, .first = sequence});
    if (!packet.EndFrame()) {
        return false;
    }

    if (packet.WantsNote()) {
        uint8 noteHead[NetMessageNoteHead::ByteCount];
        NetMessageNoteHead{.sequence = sequence,
                           .byteCount = static_cast<uint32>(entry.bytes.Size())}
            .Write(noteHead);
        const Span<const uint8> notes = entry.notes.View();
        const bool isRetired = entry.noteSet != noteSet_;
        packet.AddNote(Span<const uint8>(noteHead),
                       isRetired ? Span<const uint8>()
                                 : notes.Slice(0, fragment == 0 ? notes.Size() : entry.noteBytes));
        if (entry.lacksNotes && !isRetired) {
            packet.CutNotes();
        }
    }

    stats.Add(entry.sent.Contains(fragment) ? StatReliableResent : StatReliableSent);
    entry.sent.Add(fragment);
    entry.pending.Remove(fragment);
    --entry.pendingCount;
    --pendingFragments_;
    return true;
}

uint32 NetReliableChannel::OnFragmentFate(const NetPacketItem& item, bool delivered) noexcept {
    const uint32 sequence = item.first;
    const uint32 fragment = item.id;
    UniquePtr<Outgoing>& slot = sending_[sequence % desc_.window];
    ROCKS_ASSERT(sequence - oldest_ < desc_.window && slot && fragment < slot->fragmentCount);
    Outgoing& entry = *slot;
    if (!delivered) {
        entry.pending.Add(fragment);
        ++entry.pendingCount;
        ++pendingFragments_;
        entry.lowestPending = fragment < entry.lowestPending ? fragment : entry.lowestPending;
        // 순번이 한 바퀴 돌아도 맞도록 가장 오래된 것에서의 거리로 견준다.
        firstPending_ = sequence - oldest_ < firstPending_ - oldest_ ? sequence : firstPending_;
        return 0;
    }

    entry.delivered.Add(fragment);
    if (++entry.deliveredCount != entry.fragmentCount) {
        return 0;
    }

    queuedBytes_ -= entry.bytes.Size() + NetReliableMessageCost;
    // 자리는 앞의 것이 모두 도착할 때까지 남는다. 받는 쪽도 그때까지 붙잡고 있다.
    entry.bytes = Array<uint8>(NetAllocator());
    entry.notes = Array<uint8>(NetAllocator());
    const uint32 before = oldest_;
    DropDelivered();
    return oldest_ - before;
}

void NetReliableChannel::DropDelivered() noexcept {
    while (oldest_ != nextSending_) {
        UniquePtr<Outgoing>& slot = sending_[oldest_ % desc_.window];
        if (slot->deliveredCount != slot->fragmentCount) {
            break;
        }

        sendingBytes_ -= slot->cost;
        slot.Reset();
        // 커서가 비운 자리를 가리키지 않게 한다. 그 자리는 창을 한 바퀴 돈 다른 순번이 쓴다.
        firstPending_ = firstPending_ == oldest_ ? oldest_ + 1 : firstPending_;
        ++oldest_;
    }

    AdmitWaiting();
}

NetReliableOutcome NetReliableChannel::Receive(NetBitReader& reader) noexcept {
    NetMessageHead head;
    if (!head.Read(reader)) {
        return NetReliableOutcome::Invalid;
    }

    const uint32 fragment = head.fragment;
    const uint32 fragmentCount = head.fragmentCount;
    const Span<const uint8> content = reader.TakeBytes(reader.RemainingBits() / NetBitsPerByte);
    if (reader.HasFailed() || content.IsEmpty() || content.Size() > NetReliableFragmentBytes ||
        (fragment + 1 != fragmentCount && content.Size() != NetReliableFragmentBytes) ||
        (fragmentCount - 1) * NetReliableFragmentBytes >= maxReceiveBytes_ ||
        fragment * NetReliableFragmentBytes + content.Size() > maxReceiveBytes_) {
        return NetReliableOutcome::Invalid;
    }

    // 다음에 전달할 순번에서 앞뒤로 가장 가까운 값이다.
    const uint32 distance = (head.sequence - nextDelivery_) & MessageSequenceMask;
    if (distance >= NetReliableWindow) {
        // 이미 전달한 것이 다시 왔다. 그보다 멀면 상대가 창을 넘겨 보냈다.
        const uint32 behind = MessageSequenceMask + 1 - distance;
        return behind <= NetReliableWindow ? NetReliableOutcome::Accepted
                                           : NetReliableOutcome::Invalid;
    }

    if (distance >= receiveWindow_) {
        return NetReliableOutcome::Invalid;
    }

    const uint32 sequence = nextDelivery_ + distance;
    UniquePtr<Incoming>& slot = receiving_[sequence % NetReliableWindow];
    if (!slot) {
        const usize cost = WindowCost(fragmentCount, content.Size());
        if (receivingBytes_ + cost > NetReliableWindowBytes) {
            return NetReliableOutcome::Invalid;
        }

        auto created = UniquePtr<Incoming>::TryMake(NetAllocator(), NetAllocator());
        if (!created || !created.Value()->bytes.TryResize(cost)) {
            return NetReliableOutcome::OutOfMemory;
        }

        slot = Move(created.Value());
        slot->fragmentCount = fragmentCount;
        slot->isSecret = head.isSecret;
        slot->cost = cost;
        receivingBytes_ += cost;
        ++heldCount_;
    }

    Incoming& entry = *slot;
    if (entry.fragmentCount != fragmentCount || entry.isSecret != head.isSecret) {
        return NetReliableOutcome::Invalid;
    }

    if (entry.received.Contains(fragment)) {
        return NetReliableOutcome::Accepted;
    }

    platform::MemoryCopy(entry.bytes.Data() + fragment * NetReliableFragmentBytes, content.Data(),
                         content.Size());
    entry.received.Add(fragment);
    ++entry.receivedCount;
    if (fragment + 1 == fragmentCount) {
        entry.lastBytes = content.Size();
    }

    return NetReliableOutcome::Accepted;
}

void NetReliableChannel::SetReceiveLimits(usize maxMessageBytes, uint32 maxHeldMessages) noexcept {
    maxReceiveBytes_ =
        maxMessageBytes < NetMaxReliableMessageBytes ? maxMessageBytes : NetMaxReliableMessageBytes;
    receiveWindow_ = maxHeldMessages < NetReliableWindow ? maxHeldMessages : NetReliableWindow;
    // 다음 것 하나는 늘 받는다. 아니면 아무것도 전달되지 않는다.
    receiveWindow_ = receiveWindow_ != 0 ? receiveWindow_ : 1;
}

Span<const uint8> NetReliableChannel::PeekReady() const noexcept {
    const UniquePtr<Incoming>& slot = receiving_[nextDelivery_ % NetReliableWindow];
    return slot && slot->IsComplete()
               ? Span<const uint8>(slot->bytes.Data(),
                                   (slot->fragmentCount - 1) * NetReliableFragmentBytes +
                                       slot->lastBytes)
               : Span<const uint8>();
}

bool NetReliableChannel::IsReadySecret() const noexcept {
    const UniquePtr<Incoming>& slot = receiving_[nextDelivery_ % NetReliableWindow];
    return slot && slot->IsComplete() && slot->isSecret;
}

void NetReliableChannel::PopReady() noexcept {
    UniquePtr<Incoming>& slot = receiving_[nextDelivery_ % NetReliableWindow];
    ROCKS_ASSERT(slot && slot->IsComplete());
    receivingBytes_ -= slot->cost;
    slot.Reset();
    --heldCount_;
    ++nextDelivery_;
}

} // namespace rocks::net
