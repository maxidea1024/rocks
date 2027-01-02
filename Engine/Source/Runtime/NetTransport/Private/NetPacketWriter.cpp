#include <NetTransport/NetPacketWriter.h>

#include <Core/Assert.h>

#include "NetWire.h"

namespace rocks::net {
namespace {

// 종류를 뺀 Ack 하나의 최대다: 번호 16, 늦은 수 4, mask 수 2, 지연 40, mask 4 × 64 bit.
constexpr usize MaxAckContentBytes = 40;
constexpr usize FrameKindBytes = NetFrameKindBits / NetBitsPerByte;
constexpr usize MaxLeadingBytes = FrameKindBytes + MaxAckContentBytes + FrameKindBytes +
                                  (NetReceiverIndexBits + NetProtocolVersionBits) / NetBitsPerByte +
                                  FrameKindBytes + NetPingNonceBits / NetBitsPerByte;

static_assert(MaxLeadingBytes + NetFrameHeaderBytes + NetGuaranteedContentBytes <= NetMaxBodyBytes);

} // namespace

NetBitWriter& NetPacketWriter::BeginFrame(NetFrameKind kind) noexcept {
    ROCKS_ASSERT(openKind_ == NetFrameKind::Padding && kind != NetFrameKind::Padding);
    openKind_ = kind;
    frameStart_ = bits_.Mark();
    frameItemStart_ = items_.Size();
    itemsFull_ = false;
    bits_.WriteBits(static_cast<uint8>(kind), NetFrameKindBits);
    if (HasFrameLength(kind)) {
        bits_.WriteBits(0, NetFrameLengthBits);
    }

    return bits_;
}

void NetPacketWriter::Track(const NetPacketItem& item) noexcept {
    ROCKS_ASSERT(openKind_ != NetFrameKind::Padding);
    if (items_.Size() >= itemLimit_) {
        itemsFull_ = true;
        return;
    }

    items_.PushBack(item);
}

bool NetPacketWriter::EndFrame() noexcept {
    ROCKS_ASSERT(openKind_ != NetFrameKind::Padding);
    bits_.AlignToByte();
    if (bits_.HasOverflowed() || itemsFull_) {
        CancelFrame();
        return false;
    }

    const usize bytes = (bits_.BitPosition() - frameStart_.bitPosition) / NetBitsPerByte;
    if (HasFrameLength(openKind_)) {
        bits_.PatchBits(frameStart_.bitPosition + NetFrameKindBits, bytes - NetFrameHeaderBytes,
                        NetFrameLengthBits);
    }

    ++frameCount_;
    ++frameCounts_[static_cast<usize>(openKind_)];
    frameBytes_[static_cast<usize>(openKind_)] += static_cast<uint32>(bytes);
    eliciting_ = eliciting_ || IsAckEliciting(openKind_);
    openKind_ = NetFrameKind::Padding;
    closedFrame_ = frameStart_.bitPosition / NetBitsPerByte;
    return true;
}

void NetPacketWriter::AddNote(Span<const uint8> first, Span<const uint8> second,
                              Span<const uint8> third) noexcept {
    ROCKS_ASSERT(openKind_ == NetFrameKind::Padding && frameCount_ != 0);
    if (notes_ != nullptr) {
        notes_->Add(closedFrame_, first, second, third);
    }
}

void NetPacketWriter::CutNotes() noexcept {
    if (notes_ != nullptr) {
        notes_->Cut();
    }
}

void NetPacketWriter::CancelFrame() noexcept {
    bits_.RollBack(frameStart_);
    while (items_.Size() > frameItemStart_) {
        items_.PopBack();
    }

    openKind_ = NetFrameKind::Padding;
}

usize NetPacketWriter::RemainingContentBytes() const noexcept {
    const usize bytes = bits_.RemainingBits() / NetBitsPerByte;
    return bytes > NetFrameHeaderBytes ? bytes - NetFrameHeaderBytes : 0;
}

} // namespace rocks::net
