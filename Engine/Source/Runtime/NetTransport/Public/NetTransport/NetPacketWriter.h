#pragma once

#include <Core/Containers/InlineArray.h>
#include <NetBase/NetBitWriter.h>
#include <NetTransport/NetCaptureNotes.h>
#include <NetTransport/NetProtocol.h>
#include <NetTransport/NetSendLedger.h>

namespace rocks::net {

// 패킷 하나에 적을 수 있는 항목 수다.
inline constexpr usize NetMaxPacketItems = 256;

// 신뢰 메시지가 앞에 없는 패킷에서 길이를 싣는 frame 하나가 언제나 쓸 수 있는 내용 byte 수다. 앞에
// 올 수 있는 Ack·Open·Pong frame의 최대와 머리를 뺐다. 이만큼 비어 있는데도 들어가지 않는 내용은
// 다음 패킷에도 들어가지 않는다.
inline constexpr usize NetGuaranteedContentBytes = 1104;

// 만드는 중인 패킷 본문이다. NetConnectionClient::WriteFrames가 받아 frame을 채운다.
//
// 사용 예:
//   NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
//   WriteRecord(bits, object);
//   packet.Track({.kind = ItemObject, .id = object.id, .first = from, .second = to});
//   if (!packet.EndFrame()) { return true; }      // 다 들어가지 않았다. 다음 패킷에 쓴다
//
// EndFrame이 거짓이면 그 frame과 그동안 적은 항목이 모두 없던 것이 된다.
class ROCKS_NETTRANSPORT_API NetPacketWriter {
public:
    // body는 이 패킷에 쓸 수 있는 자리, itemLimit은 장부에 남은 항목 자리다.
    NetPacketWriter(Span<uint8> body, usize itemLimit) noexcept
        : bits_(body), ledgerItems_(itemLimit),
          itemLimit_(itemLimit < NetMaxPacketItems ? itemLimit : NetMaxPacketItems) {
    }

    NetPacketWriter(const NetPacketWriter&) = delete;
    NetPacketWriter& operator=(const NetPacketWriter&) = delete;

    // frame 하나를 연다. 겹쳐 열 수 없다.
    NetBitWriter& BeginFrame(NetFrameKind kind) noexcept;

    // 열린 frame의 내용을 쓰는 곳이다(BeginFrame이 돌려준 것과 같다).
    NetBitWriter& Bits() noexcept {
        return bits_;
    }

    // 이 frame의 결말을 알아야 하는 것을 적는다. 자리가 없으면 EndFrame이 거짓을 낸다.
    void Track(const NetPacketItem& item) noexcept;

    // 닫는다. 자리가 모자랐으면 되돌리고 거짓이다.
    bool EndFrame() noexcept;

    // 캡처에 남길 쪽지를 받는지다. 거짓이면 쪽지를 만들지 않아도 된다.
    bool WantsNote() const noexcept {
        return notes_ != nullptr;
    }

    // 방금 닫은 frame의 쪽지다. EndFrame이 참을 낸 바로 뒤에 한 번만 부른다. 받지 않으면 아무 일도
    // 없다.
    void AddNote(Span<const uint8> first, Span<const uint8> second = {},
                 Span<const uint8> third = {}) noexcept;

    // 쪽지를 만들지 못했다. 이 패킷의 주석을 모두 버린다.
    void CutNotes() noexcept;

    // 쪽지를 받을 곳이다. 연결이 첫 frame 앞에 정한다. null이면 받지 않는다.
    void SetNotes(NetPacketNotes* notes) noexcept {
        notes_ = notes;
    }

    // 열린 frame을 버린다.
    void CancelFrame() noexcept;

    // 길이를 싣는 frame 하나의 내용에 쓸 수 있는 byte 수다(머리를 뺀 값).
    usize RemainingContentBytes() const noexcept;

    // 더 적을 수 있는 항목 수다.
    usize RemainingItems() const noexcept {
        return itemLimit_ - items_.Size();
    }

    // 다음 패킷에 적을 항목 자리가 장부에 남는지다.
    bool HasLedgerSpace() const noexcept {
        return ledgerItems_ > items_.Size();
    }

    uint32 FrameCount() const noexcept {
        return frameCount_;
    }

    bool HasElicitingFrame() const noexcept {
        return eliciting_;
    }

    // 종류별로 쓴 byte 수와 frame 수다(통계).
    uint32 BytesOf(NetFrameKind kind) const noexcept {
        return frameBytes_[static_cast<usize>(kind)];
    }

    uint32 CountOf(NetFrameKind kind) const noexcept {
        return frameCounts_[static_cast<usize>(kind)];
    }

    Span<const uint8> Body() const noexcept {
        return bits_.View();
    }

    Span<const NetPacketItem> Items() const noexcept {
        return Span<const NetPacketItem>(items_.Data(), items_.Size());
    }

private:
    NetBitWriter bits_;
    InlineArray<NetPacketItem, NetMaxPacketItems> items_;
    NetPacketNotes* notes_ = nullptr;
    usize closedFrame_ = 0; // 마지막으로 닫은 frame의 자리
    usize ledgerItems_;
    usize itemLimit_;
    NetBitMark frameStart_;
    usize frameItemStart_ = 0;
    uint32 frameCount_ = 0;
    uint32 frameBytes_[NetFrameKindCount] = {};
    uint32 frameCounts_[NetFrameKindCount] = {};
    NetFrameKind openKind_ = NetFrameKind::Padding; // Padding이면 열린 frame이 없다
    bool itemsFull_ = false;
    bool eliciting_ = false;
};

} // namespace rocks::net
