#pragma once

#include <Core/Containers/Span.h>
#include <NetBase/NetBitReader.h>
#include <NetTransport/NetAck.h>
#include <NetTransport/NetProtocol.h>

namespace rocks::net {

// 패킷 본문에서 떼어 낸 frame 하나다. 종류에 맞는 칸만 뜻이 있다.
struct NetFrameView {
    NetFrameKind kind = NetFrameKind::Padding;
    // 본문 안의 위치와, 머리까지 더한 크기다.
    uint32 byteOffset = 0;
    uint32 byteCount = 0;
    NetAckFrame ack;             // Ack
    uint32 receiverIndex = 0;    // Open
    uint32 protocolVersion = 0;  // Open
    uint64 nonce = 0;            // Ping, Pong
    uint8 closeReason = 0;       // Close. 모르는 값일 수 있다
    Span<const uint8> closeText; // Close
    Span<const uint8> content;   // Message 이상
};

// 본문의 frame을 차례로 읽는다(Docs/Design/GameNetworking 3.5절). 연결과 캡처 분석이 함께 쓴다.
//
// 사용 예:
//   NetFrameReader frames(packet.body);
//   NetFrameView frame;
//   while (frames.Next(frame)) { Count(frame.kind, frame.byteCount); }
//   if (frames.HasFailed()) { ... frame.kind가 깨진 곳이다 ... }
//
// 뒤의 frame이 깨져 있어도 앞의 것은 이미 나온 뒤다. 본문을 빌린다.
class ROCKS_NETTRANSPORT_API NetFrameReader {
public:
    explicit NetFrameReader(Span<const uint8> body) noexcept : reader_(body) {
    }

    // 다음 frame이다. 끝(0으로 채운 나머지까지)이거나 깨졌으면 거짓이다. 깨졌을 때도 frame.kind에는
    // 읽은 종류를 둔다.
    bool Next(NetFrameView& frame) noexcept;

    bool HasFailed() const noexcept {
        return reader_.HasFailed();
    }

    // 실패가 모르는 종류 때문인지다.
    bool HasUnknownKind() const noexcept {
        return unknownKind_;
    }

private:
    bool ReadPadding() noexcept;

    NetBitReader reader_;
    bool unknownKind_ = false;
};

} // namespace rocks::net
