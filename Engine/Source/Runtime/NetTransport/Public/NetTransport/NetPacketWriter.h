#pragma once

#include <Core/Containers/InlineArray.h>
#include <NetBase/NetBitWriter.h>
#include <NetTransport/NetProtocol.h>
#include <NetTransport/NetSendLedger.h>

namespace rocks::net {

// 패킷 하나에 적을 수 있는 항목 수다.
inline constexpr usize NetMaxPacketItems = 256;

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
        : bits_(body), itemLimit_(itemLimit < NetMaxPacketItems ? itemLimit : NetMaxPacketItems) {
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

    // 열린 frame을 버린다.
    void CancelFrame() noexcept;

    // 길이를 싣는 frame 하나의 내용에 쓸 수 있는 byte 수다(머리를 뺀 값).
    usize RemainingContentBytes() const noexcept;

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
