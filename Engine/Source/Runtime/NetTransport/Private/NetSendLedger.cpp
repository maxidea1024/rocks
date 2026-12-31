#include <NetTransport/NetSendLedger.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr uint32 LedgerMaxPackets = 32'768;
constexpr uint64 LedgerAckNumberMask = 0xFFFF;
// 이만큼 뒤의 번호가 확인됐는데 확인되지 않은 패킷은 손실이다.
constexpr uint64 LedgerReorderLimit = 3;

} // namespace

NetSendLedger::NetSendLedger() noexcept : slots_(NetAllocator()), items_(NetAllocator()) {
}

Result<void> NetSendLedger::TryInitialize(const NetSendLedgerDesc& desc) noexcept {
    if (desc.packetCapacity == 0 || desc.packetCapacity > LedgerMaxPackets ||
        (desc.packetCapacity & (desc.packetCapacity - 1)) != 0 || desc.itemCapacity == 0 ||
        desc.firstItems == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = slots_.TryResize(desc.packetCapacity); !sized) {
        return sized;
    }

    itemCapacity_ = desc.itemCapacity;
    return items_.TryResize(math::Min(desc.firstItems, desc.itemCapacity));
}

Result<void> NetSendLedger::TryGrowItems() noexcept {
    const usize size = items_.Size();
    if (size == itemCapacity_ || (itemEnd_ - itemBegin_) * 4 <= size) {
        return Result<void>::Success();
    }

    Array<NetPacketItem> grown(NetAllocator());
    if (auto sized = grown.TryResize(math::Min(size * 2, usize{itemCapacity_})); !sized) {
        return sized;
    }

    // 결말이 없는 것만 처음부터 다시 놓는다. 한 패킷의 것은 이어져 있어야 하는데, 크기가 배수가
    // 아니면 누적 위치를 그대로 쓸 수 없다.
    uint64 end = 0;
    for (uint64 number = oldest_; number < next_; ++number) {
        Slot* slot = Find(number);
        if (slot == nullptr || slot->state != SlotState::InFlight) {
            continue;
        }

        const uint64 from = slot->firstItem % size;
        slot->firstItem = end;
        for (uint32 at = 0; at < slot->itemCount; ++at) {
            grown[end++] = items_[from + at];
        }
    }

    items_ = Move(grown);
    itemBegin_ = 0;
    itemEnd_ = end;
    return Result<void>::Success();
}

bool NetSendLedger::CanSend(uint64 number, uint32 itemCount) const noexcept {
    // 비어 있으면 어떤 번호든 새로 시작한다.
    const bool slotFree =
        inFlightCount_ == 0 ? slots_.Size() != 0 : number - oldest_ < slots_.Size();
    // 항목은 끝에서 끊지 않고 이어 둔다. 앞으로 돌아가며 남기는 자리도 쓴 것으로 센다.
    const uint64 offset = items_.Size() != 0 ? itemEnd_ % items_.Size() : 0;
    const uint64 skipped = offset + itemCount > items_.Size() ? items_.Size() - offset : 0;
    return slotFree && itemEnd_ - itemBegin_ + skipped + itemCount <= items_.Size();
}

uint32 NetSendLedger::FreeItemCount() const noexcept {
    if (items_.IsEmpty()) {
        return 0;
    }

    const uint64 used = itemEnd_ - itemBegin_;
    const uint64 offset = itemEnd_ % items_.Size();
    const uint64 tail = items_.Size() - offset;
    const uint64 free = items_.Size() - used;
    // 끝에 이어 붙이거나, 끝을 건너뛰고 앞에서 시작하거나 둘 중 큰 쪽이다.
    const uint64 inTail = free < tail ? free : tail;
    const uint64 inHead = free > tail ? free - tail : 0;
    return static_cast<uint32>(inTail > inHead ? inTail : inHead);
}

void NetSendLedger::Record(const Packet& packet, Span<const NetPacketItem> items) noexcept {
    ROCKS_ASSERT(packet.number >= next_);
    ROCKS_ASSERT(CanSend(packet.number, static_cast<uint32>(items.Size())));
    if (inFlightCount_ == 0) {
        oldest_ = packet.number;
    }

    const uint64 offset = itemEnd_ % items_.Size();
    if (offset + items.Size() > items_.Size()) {
        itemEnd_ += items_.Size() - offset;
    }

    Slot& slot = slots_[packet.number & (slots_.Size() - 1)];
    slot.packet = packet;
    slot.firstItem = itemEnd_;
    slot.itemCount = static_cast<uint32>(items.Size());
    slot.state = SlotState::InFlight;
    for (const NetPacketItem& item : items) {
        items_[itemEnd_ % items_.Size()] = item;
        ++itemEnd_;
    }

    next_ = packet.number + 1;
    ++inFlightCount_;
    inFlightBytes_ += packet.datagramBytes;
}

void NetSendLedger::SetSentTime(uint64 number, uint64 sentNs) noexcept {
    if (Slot* slot = Find(number)) {
        slot->packet.sentNs = sentNs;
    }
}

NetSendLedger::Slot* NetSendLedger::Find(uint64 number) noexcept {
    Slot& slot = slots_[number & (slots_.Size() - 1)];
    return slot.state != SlotState::Empty && slot.packet.number == number ? &slot : nullptr;
}

void NetSendLedger::Resolve(Slot& slot, bool delivered, NetPacketFateSink& sink) noexcept {
    slot.state = delivered ? SlotState::Delivered : SlotState::Lost;
    --inFlightCount_;
    inFlightBytes_ -= slot.packet.datagramBytes;
    NetPacketFate fate;
    fate.number = slot.packet.number;
    fate.sentNs = slot.packet.sentNs;
    fate.datagramBytes = slot.packet.datagramBytes;
    fate.delivered = delivered;
    fate.eliciting = slot.packet.eliciting;
    fate.isMeasured = slot.packet.number >= measuredFirst_;
    if (slot.itemCount != 0) {
        fate.items = Span<const NetPacketItem>(items_.Data() + slot.firstItem % items_.Size(),
                                               slot.itemCount);
    }

    sink.OnPacketFate(fate);
}

void NetSendLedger::AdvanceOldest() noexcept {
    if (inFlightCount_ == 0) {
        // 비었으면 처음부터 다시 쓴다. 그래야 빈 장부에 용량만 한 묶음이 들어간다.
        oldest_ = next_;
        itemBegin_ = 0;
        itemEnd_ = 0;
        return;
    }

    while (true) {
        const Slot* slot = Find(oldest_);
        if (slot != nullptr && slot->state == SlotState::InFlight) {
            itemBegin_ = slot->firstItem;
            return;
        }

        ++oldest_;
    }
}

void NetSendLedger::Confirm(uint64 number, NetAckResult& result, NetPacketFateSink& sink) noexcept {
    Slot* slot = Find(number);
    if (slot == nullptr) {
        // 기록하지 않은 keep-alive이거나 오래전에 정해진 번호다.
        return;
    }

    if (slot->state == SlotState::Delivered) {
        return;
    }

    result.hasNewlyConfirmed = true;
    if (slot->packet.hasAck) {
        result.hasConfirmedAck = true;
        result.confirmedAck = slot->packet.ackLargest;
    }

    if (slot->packet.eliciting && number >= confirmedFirst_ && !result.hasConfirmation) {
        // 번호 오름차순으로 부르므로 첫 것이 가장 먼저 보낸 것이다.
        result.hasConfirmation = true;
        result.earliestSentNs = slot->packet.sentNs;
    }

    if (slot->state == SlotState::Lost) {
        // 손실로 보고 내용을 다시 보냈다. 한 번만 센다.
        slot->state = SlotState::Delivered;
        result.unknownCount += slot->packet.eliciting ? 1 : 0;
        result.lateCount += slot->packet.eliciting && number >= measuredFirst_ ? 1 : 0;
    } else {
        Resolve(*slot, true, sink);
    }
}

NetAckResult NetSendLedger::ProcessAck(const NetAckFrame& frame, uint64 nextNumber,
                                       NetPacketFateSink& sink) noexcept {
    NetAckResult result;
    if (nextNumber == 0) {
        result.outcome = NetAckOutcome::Invalid;
        return result;
    }

    // 보낸 가장 큰 번호 이하이면서 하위 16 bit가 같은 가장 큰 값이다.
    const uint64 sent = nextNumber - 1;
    uint64 largest = (sent & ~LedgerAckNumberMask) | frame.largest;
    if (largest > sent) {
        if (largest <= LedgerAckNumberMask) {
            result.outcome = NetAckOutcome::Invalid;
            return result;
        }

        largest -= LedgerAckNumberMask + 1;
    }

    const Slot& place = slots_[largest & (slots_.Size() - 1)];
    result.isForgotten = (!hasAcked_ || largest > largestAcked_) && largest >= measuredFirst_ &&
                         place.state != SlotState::Empty && place.packet.number > largest;
    const Slot* newest = Find(largest);
    if (newest != nullptr && newest->state != SlotState::Delivered && newest->packet.eliciting) {
        result.hasRttSample = true;
        result.largestSentNs = newest->packet.sentNs;
        result.isSampleMeasured = largest >= measuredFirst_;
    }

    for (uint32 word = frame.maskWords; word-- != 0;) {
        for (uint32 bit = NetAckMaskWordBits; frame.mask[word] != 0 && bit-- != 0;) {
            const uint64 distance = uint64{word} * NetAckMaskWordBits + bit + 1;
            if ((frame.mask[word] >> bit & 1) != 0 && distance <= largest) {
                Confirm(largest - distance, result, sink);
            }
        }
    }

    Confirm(largest, result, sink);
    largestAcked_ = !hasAcked_ || largest > largestAcked_ ? largest : largestAcked_;
    hasAcked_ = true;
    for (uint64 number = oldest_; number < next_ && number + LedgerReorderLimit <= largestAcked_;
         ++number) {
        Slot* slot = Find(number);
        if (slot != nullptr && slot->state == SlotState::InFlight) {
            Resolve(*slot, false, sink);
        }
    }

    AdvanceOldest();
    return result;
}

void NetSendLedger::ExpireBefore(uint64 deadlineNs, NetPacketFateSink& sink) noexcept {
    for (uint64 number = oldest_; number < next_ && inFlightCount_ != 0; ++number) {
        Slot* slot = Find(number);
        if (slot == nullptr || slot->state != SlotState::InFlight) {
            continue;
        }

        // 보낸 순서가 번호 순서이므로 뒤의 것은 더 늦게 보냈다.
        if (slot->packet.sentNs > deadlineNs) {
            break;
        }

        Resolve(*slot, false, sink);
    }

    AdvanceOldest();
}

void NetSendLedger::DropAll(NetPacketFateSink& sink) noexcept {
    for (uint64 number = oldest_; number < next_ && inFlightCount_ != 0; ++number) {
        Slot* slot = Find(number);
        if (slot != nullptr && slot->state == SlotState::InFlight) {
            Resolve(*slot, false, sink);
        }
    }

    AdvanceOldest();
}

} // namespace rocks::net
