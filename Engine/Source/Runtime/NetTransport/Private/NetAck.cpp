#include <NetTransport/NetAck.h>

#include <Base/NumericLimits.h>
#include <Core/Assert.h>

namespace rocks::net {
namespace {

constexpr uint32 AckNumberBits = 16;
constexpr uint32 AckLateBits = 4;
constexpr uint32 AckMaskCountBits = 2;
constexpr uint32 AckStallBits = 2;
constexpr uint64 AckNanosecondsPerMicrosecond = 1000;
// 이만큼 쌓이면 시간을 기다리지 않는다.
constexpr uint32 AckPendingLimit = 2;

static_assert(NetLowBitMask(AckLateBits) == NetAckMaxLate);
static_assert((1U << AckMaskCountBits) == NetAckMaxMaskWords);
static_assert((1U << AckStallBits) == NetAckStallCounts);
// 가변 길이와 mask는 8의 배수다. 끝을 byte로 맞추면 언제나 남는 자리에 횟수를 싣는다.
static_assert((AckNumberBits + AckLateBits + AckMaskCountBits + AckStallBits) % 8 == 0);

} // namespace

void NetAckFrame::Write(NetBitWriter& writer) const noexcept {
    writer.WriteBits(largest, AckNumberBits);
    writer.WriteBits(late, AckLateBits);
    writer.WriteBits(maskWords - 1U, AckMaskCountBits);
    writer.WriteVarUInt(delayUs);
    for (uint32 word = 0; word < maskWords; ++word) {
        writer.WriteBits(mask[word], NetAckMaskWordBits);
    }

    writer.WriteBits(stallCount, AckStallBits);
}

NetAckFrame NetAckFrame::Read(NetBitReader& reader) noexcept {
    NetAckFrame frame;
    frame.largest = static_cast<uint16>(reader.ReadBits(AckNumberBits));
    frame.late = static_cast<uint8>(reader.ReadBits(AckLateBits));
    frame.maskWords = static_cast<uint8>(reader.ReadBits(AckMaskCountBits) + 1);
    const uint64 delay = reader.ReadVarUInt();
    if (delay > NumericLimits<uint32>::Max()) {
        reader.MarkFailed();
    }

    frame.delayUs = static_cast<uint32>(delay);
    for (uint32 word = 0; word < frame.maskWords; ++word) {
        frame.mask[word] = reader.ReadBits(NetAckMaskWordBits);
    }

    frame.stallCount = static_cast<uint8>(reader.ReadBits(AckStallBits));
    return frame;
}

bool NetReceiveHistory::TryBegin(uint64 number) noexcept {
    if (number < nextToProcess_) {
        return false;
    }

    nextToProcess_ = number + 1;
    return true;
}

void NetReceiveHistory::CountLate() noexcept {
    late_ = late_ < NetAckMaxLate ? late_ + 1 : late_;
}

void NetReceiveHistory::Confirm(uint64 number, uint64 receiveTimeNs, bool eliciting) noexcept {
    ROCKS_ASSERT(!received_ || number > largest_);
    if (received_) {
        // mask를 번호 차이만큼 밀고, 밀려난 자리에 이전 largest를 넣는다.
        const uint64 distance = number - largest_;
        const uint64 wordShift = distance / NetAckMaskWordBits;
        const uint32 bitShift = static_cast<uint32>(distance % NetAckMaskWordBits);
        for (uint32 word = NetAckMaxMaskWords; word-- != 0;) {
            uint64 value = 0;
            if (word >= wordShift) {
                const uint32 source = word - static_cast<uint32>(wordShift);
                value = mask_[source] << bitShift;
                if (bitShift != 0 && source != 0) {
                    value |= mask_[source - 1] >> (NetAckMaskWordBits - bitShift);
                }
            }

            mask_[word] = value;
        }

        const uint64 previous = distance - 1;
        if (previous < uint64{NetAckMaxMaskWords} * NetAckMaskWordBits) {
            mask_[previous / NetAckMaskWordBits] |= uint64{1} << (previous % NetAckMaskWordBits);
        }
    }

    received_ = true;
    largest_ = number;
    largestTimeNs_ = receiveTimeNs;
    if (eliciting) {
        firstPendingNs_ = pendingCount_ == 0 ? receiveTimeNs : firstPendingNs_;
        ++pendingCount_;
    }
}

bool NetReceiveHistory::IsAckDue(uint64 nowNs, uint64 delayNs) const noexcept {
    return pendingCount_ >= AckPendingLimit ||
           (pendingCount_ != 0 && nowNs >= firstPendingNs_ + delayNs);
}

NetAckFrame NetReceiveHistory::MakeAck(uint64 nowNs) const noexcept {
    ROCKS_ASSERT(received_);
    NetAckFrame frame;
    frame.largest = static_cast<uint16>(largest_);
    frame.late = static_cast<uint8>(late_);
    frame.stallCount = stallCount_;
    const uint64 delayUs =
        nowNs > largestTimeNs_ ? (nowNs - largestTimeNs_) / AckNanosecondsPerMicrosecond : 0;
    frame.delayUs = delayUs < NumericLimits<uint32>::Max() ? static_cast<uint32>(delayUs)
                                                           : NumericLimits<uint32>::Max();
    // 상대가 확인한 ACK 뒤의 번호를 모두 덮는다.
    const uint64 span = largest_ - confirmedAck_;
    const uint64 words = (span + NetAckMaskWordBits - 1) / NetAckMaskWordBits;
    frame.maskWords = static_cast<uint8>(
        words < 1 ? 1 : (words < NetAckMaxMaskWords ? words : NetAckMaxMaskWords));
    for (uint32 word = 0; word < frame.maskWords; ++word) {
        frame.mask[word] = mask_[word];
    }

    return frame;
}

void NetReceiveHistory::MarkAcked() noexcept {
    pendingCount_ = 0;
    late_ = 0;
    isStallTold_ = true;
}

void NetReceiveHistory::NoteStall() noexcept {
    if (isStallTold_) {
        stallCount_ = static_cast<uint8>((stallCount_ + 1) % NetAckStallCounts);
        isStallTold_ = false;
    }
}

void NetReceiveHistory::ConfirmAck(uint64 largest) noexcept {
    confirmedAck_ = largest > confirmedAck_ ? largest : confirmedAck_;
}

} // namespace rocks::net
