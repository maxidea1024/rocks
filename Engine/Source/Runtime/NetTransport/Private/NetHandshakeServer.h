#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Crypto/Channel.h>
#include <Crypto/Mac.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetWatchedTime.h>
#include <NetTransport/NetHandshakeLimits.h>
#include <NetTransport/NetPrefixLimiter.h>
#include <NetTransport/NetProtocol.h>

#include "NetWire.h"

namespace rocks::net {

// 서버의 끝나지 않은 handshake 하나다. 연결로 오른 뒤에도 시한까지 남아 늦게 온 같은 Hello에 DH를
// 다시 하지 않는다.
struct NetHalfOpen {
    uint8 ephemeral[crypto::ChannelKeyBytes] = {};
    uint8 welcome[NetWelcomeBytes] = {};
    crypto::ChannelSession session; // 연결로 오르면 비어 있다
    // Welcome을 보낸 유일한 주소다. 세션을 아는 상대는 여기서 받은 것이므로, 연결은 이 주소로 연다.
    NetAddress address;
    uint32 localIndex = 0;
    uint64 startNs = 0;       // 통계의 것이다
    NetWatchedTime startedAt; // 시한은 이것으로 잰다
    bool completed = false;
};

// 서버 쪽 handshake와 방어다(Docs/Design/GameNetworking 3.3·3.12절). 소켓을 모른다: datagram을 받아
// 보낼 응답을 만든다. 할당은 받아들인 handshake마다 한 번이다. 끝나지 않은 것의 시한은 watched로,
// 한도와 쿠키 비밀의 교체는 nowNs로 잰다.
class ROCKS_NETTRANSPORT_API NetHandshakeServer {
public:
    // 응답 하나의 최대 크기다. 모든 응답은 Hello보다 작다(증폭 방지).
    static constexpr usize MaxReplyBytes = NetWelcomeBytes;

    NetHandshakeServer() noexcept;

    // 오류: 키 생성의 난수 실패(DependencyFailed), OutOfMemory, 한도가 0이면 InvalidArgument.
    Result<void> TryInitialize(crypto::ChannelServerKey key, const NetHandshakeLimits& limits,
                               uint64 nowNs) noexcept;

    crypto::ChannelPublicKey PublicKey() const noexcept {
        return key_.PublicKey();
    }

    // Hello 하나를 처리하고 reply에 쓴 응답의 길이를 돌려준다. 0이면 답하지 않는다. makeIndex는
    // 쓰이지 않는 번호를 하나 만든다(실패하면 0).
    template <class MakeIndex>
    usize HandleHello(Span<const uint8> hello, const NetAddress& address, uint64 nowNs,
                      NetWatchedTime watched, NetStatBlock& stats, Span<uint8> reply,
                      MakeIndex&& makeIndex) noexcept {
        NetHalfOpen* accepted = nullptr;
        const usize early = Screen(hello, address, nowNs, stats, reply, accepted);
        if (accepted == nullptr) {
            return early;
        }

        accepted->startedAt = watched;
        return Accept(*accepted, hello, makeIndex(), stats, reply);
    }

    // 번호로 찾는다. 없거나 이미 연결로 올랐으면 null이다.
    NetHalfOpen* Find(uint32 localIndex) noexcept;

    bool IsIndexUsed(uint32 localIndex) const noexcept {
        return byIndex_.Contains(localIndex);
    }

    // 세션을 연결로 옮겼다.
    void MarkCompleted(NetHalfOpen& entry) noexcept;

    // 시한이 지난 것을 지우고 쿠키 비밀을 교체한다. 자주 불러도 된다.
    void Update(uint64 nowNs, NetWatchedTime watched) noexcept;

    uint32 PendingCount() const noexcept {
        return pendingCount_;
    }

private:
    usize Screen(Span<const uint8> hello, const NetAddress& address, uint64 nowNs,
                 NetStatBlock& stats, Span<uint8> reply, NetHalfOpen*& accepted) noexcept;
    usize Accept(NetHalfOpen& entry, Span<const uint8> hello, uint32 localIndex,
                 NetStatBlock& stats, Span<uint8> reply) noexcept;
    usize WriteCookieReply(const NetAddress& address, Span<const uint8> hello,
                           Span<uint8> reply) const noexcept;
    bool MakeCookie(const crypto::MacKey& key, const NetAddress& address, const uint8* ephemeral,
                    uint8 (&cookie)[NetCookieBytes]) const noexcept;
    bool IsCookieValid(const NetAddress& address, Span<const uint8> hello) const noexcept;
    uint64 KeyOf(const uint8* ephemeral) const noexcept;
    void Remove(NetHalfOpen& entry) noexcept;

    crypto::ChannelServerKey key_;
    crypto::MacKey cookieKey_;
    crypto::MacKey previousCookieKey_;
    NetHandshakeLimits limits_;
    HashSeed seed_;
    // 넣은 순서(= 시작 시각 순서)다. 앞에서부터 시한이 지난다.
    Array<UniquePtr<NetHalfOpen>> entries_;
    HashMap<uint64, NetHalfOpen*> byEphemeral_;
    HashMap<uint32, NetHalfOpen*, SeededHash<uint32>> byIndex_;
    NetPrefixLimiter unverified_; // 쿠키로 확인하지 않은 Hello
    NetPrefixLimiter verified_;
    uint64 cookieKeyNs_ = 0;
    uint64 windowStartNs_ = 0;
    uint32 windowCount_ = 0;         // 이번 1초에 온 모양이 맞는 Hello
    uint32 previousWindowCount_ = 0; // 지난 1초
    uint32 agreementCount_ = 0;      // 이번 1초에 시작한 키 합의
    uint32 pendingCount_ = 0;
};

} // namespace rocks::net
