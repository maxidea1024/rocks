#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Crypto/Channel.h>
#include <NetTransport/NetProtocol.h>

namespace rocks::net {

// 클라이언트 쪽 handshake 하나다(Docs/Design/GameNetworking 3.3절). datagram을 만들고 읽을 뿐
// 소켓을 모른다.
class ROCKS_NETTRANSPORT_API NetHandshakeClient {
public:
    // Hello를 만든다. 재시도는 같은 Hello를 다시 보낸다(쿠키만 바뀐다). 오류: 키가 잘못됐으면
    // AuthenticationFailed, 그 밖은 crypto::NoiseHandshake와 같다.
    Result<void> TryStart(const crypto::ChannelPublicKey& serverKey, uint64 nowNs) noexcept;

    bool IsSendDue(uint64 nowNs) const noexcept {
        return nowNs >= nextSendNs_;
    }

    // 보낼 Hello다. 보낸 것으로 치고 다음 시각을 두 배 뒤로 미룬다.
    Span<const uint8> TakeHello(uint64 nowNs) noexcept;

    uint32 SentCount() const noexcept {
        return sentCount_;
    }

    uint64 StartNs() const noexcept {
        return startNs_;
    }

    // 첫 Hello를 보낸 뒤로 지난 시간이다. 서버가 이 접속을 이보다 먼저 알았을 수는 없다. 아직
    // 보내지 않았으면 0이다.
    uint64 NsSinceFirstHello(uint64 nowNs) const noexcept {
        return nowNs > firstSendNs_ ? nowNs - firstSendNs_ : 0;
    }

    // 내 Hello에 대한 CookieReply면 쿠키를 넣고 바로 다시 보내게 한다. 아니면 거짓이다.
    bool AcceptCookie(Span<const uint8> datagram, uint64 nowNs) noexcept;

    // 내 Hello에 대한 Reject면 사유를 적는다. 인증되지 않은 값이라 재시도는 그대로 한다.
    bool AcceptReject(Span<const uint8> datagram) noexcept;

    NetRejectReason RejectReason() const noexcept {
        return rejectReason_;
    }

    uint32 RejectVersion() const noexcept {
        return rejectVersion_;
    }

    // 새 키로 처음부터 다시 시작한다. 앞의 Hello에 대한 답은 이제 내 것이 아니다. 한 번만 된다:
    // 아주 드물게 도는 끝점도 언젠가 열려야 한다. 거짓이면 아무것도 바뀌지 않았다.
    bool TryRestart(uint64 nowNs) noexcept;

    // Welcome을 읽어 세션을 만든다. 내 것이 아니거나 위조면 AuthenticationFailed이고 상태는
    // 그대로다.
    Result<crypto::ChannelSession> TryAcceptWelcome(Span<const uint8> datagram,
                                                    uint32& remoteIndex) noexcept;

private:
    bool IsEchoOfHello(const uint8* echo) const noexcept;

    crypto::ChannelPublicKey serverKey_;
    crypto::NoiseHandshake noise_;
    uint8 hello_[NetMaxDatagramBytes] = {};
    uint64 startNs_ = 0;
    uint64 firstSendNs_ = NumericLimits<uint64>::Max();
    uint64 nextSendNs_ = 0;
    uint64 intervalNs_ = 0;
    uint32 sentCount_ = 0;
    uint32 rejectVersion_ = 0;
    NetRejectReason rejectReason_ = NetRejectReason::None;
    bool hasRestarted_ = false;
};

} // namespace rocks::net
