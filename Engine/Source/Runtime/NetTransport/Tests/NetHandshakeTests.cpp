#include "../Private/NetHandshakeClient.h"
#include "../Private/NetHandshakeServer.h"

#include <TestSupport/Test.h>
#include <Crypto/KeyId.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net::test {
namespace net_handshake_tests_file {
namespace {

constexpr uint64 Second = 1'000'000'000;

// 서버 하나와 응답 자리다. 번호는 1부터 차례로 준다.
struct ServerFixture {
    bool Start(const NetHandshakeLimits& limits = {}) noexcept {
        auto id = crypto::TryNewKeyId();
        if (!TryRegisterNetTransportStats() || !id || !stats.TryInitialize(NetStatScope::Host)) {
            return false;
        }

        auto key = crypto::ChannelServerKey::TryGenerate(id.Value());
        return key && server.TryInitialize(Move(key.Value()), limits, Second);
    }

    Span<const uint8> Handle(Span<const uint8> hello, const NetAddress& from,
                             uint64 nowNs = Second) noexcept {
        const usize size =
            server.HandleHello(hello, from, nowNs, NetWatchedTime(nowNs), stats, Span<uint8>(reply),
                               [this]() noexcept { return nextIndex++; });
        return Span<const uint8>(reply, size);
    }

    NetHandshakeServer server;
    NetStatBlock stats;
    uint8 reply[NetHandshakeServer::MaxReplyBytes] = {};
    uint32 nextIndex = 1;
};

NetDatagramKind KindOf(Span<const uint8> datagram) noexcept {
    return datagram.IsEmpty() ? NetDatagramKind{} : static_cast<NetDatagramKind>(datagram[0]);
}

NetAddress Peer(uint32 node) noexcept {
    return NetAddress::Memory(node);
}

} // namespace

TEST(NetHandshake_MakesTwoMatchingSessions) {
    ServerFixture fixture;
    REQUIRE(fixture.Start());
    NetHandshakeClient client;
    REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
    CHECK(client.IsSendDue(Second));
    const Span<const uint8> hello = client.TakeHello(Second);
    CHECK(hello.Size() == NetMaxDatagramBytes);
    const Span<const uint8> welcome = fixture.Handle(hello, Peer(9));
    REQUIRE(KindOf(welcome) == NetDatagramKind::Welcome);
    CHECK(welcome.Size() < hello.Size());
    uint32 index = 0;
    auto session = client.TryAcceptWelcome(welcome, index);
    REQUIRE(session);
    CHECK(index == 1 && fixture.server.PendingCount() == 1);
    NetHalfOpen* entry = fixture.server.Find(1);
    REQUIRE(entry != nullptr);

    uint8 plain[] = {1, 2, 3};
    uint8 sealed[sizeof(plain) + crypto::DatagramTagBytes];
    const uint64 counter = session.Value().send.NextCounter();
    REQUIRE(session.Value().send.TrySeal({}, Span<const uint8>(plain), Span<uint8>(sealed)));
    uint8 opened[sizeof(plain)] = {};
    REQUIRE(entry->session.receive.TryOpen(counter, {}, Span<const uint8>(sealed),
                                           Span<uint8>(opened)));
    CHECK(opened[2] == 3);
    fixture.server.MarkCompleted(*entry);
    CHECK(fixture.server.PendingCount() == 0 && fixture.server.Find(1) == nullptr);
    CHECK(fixture.server.IsIndexUsed(1));
}

TEST(NetHandshake_RetransmissionGetsTheSameWelcome) {
    ServerFixture fixture;
    REQUIRE(fixture.Start());
    NetHandshakeClient client;
    REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
    const Span<const uint8> hello = client.TakeHello(Second);
    uint8 first[NetWelcomeBytes];
    const Span<const uint8> welcome = fixture.Handle(hello, Peer(9));
    REQUIRE(welcome.Size() == NetWelcomeBytes);
    platform::MemoryCopy(first, welcome.Data(), NetWelcomeBytes);
    const Span<const uint8> again = fixture.Handle(hello, Peer(9));
    REQUIRE(again.Size() == NetWelcomeBytes);
    CHECK(platform::MemoryEquals(first, again.Data(), NetWelcomeBytes));
    CHECK(fixture.nextIndex == 2 && fixture.server.PendingCount() == 1);
    // 다른 주소에는 답하지 않는다. 연결은 Welcome을 보낸 주소로 연다.
    CHECK(fixture.Handle(hello, Peer(10)).IsEmpty());
    CHECK(fixture.stats.Total(StatHandshakeDroppedAddress) == 1);
    REQUIRE(fixture.server.Find(1) != nullptr);
    CHECK(fixture.server.Find(1)->address == Peer(9));
    // 시한이 지나면 잊는다. 그 뒤의 같은 Hello는 새 handshake다.
    fixture.server.Update(Second * 7, NetWatchedTime(Second * 7));
    CHECK(fixture.server.PendingCount() == 0 && !fixture.server.IsIndexUsed(1));
    CHECK(fixture.Handle(hello, Peer(9), Second * 7).Size() == NetWelcomeBytes);
    CHECK(fixture.nextIndex == 3);
}

TEST(NetHandshake_ClientBacksOff) {
    ServerFixture fixture;
    REQUIRE(fixture.Start());
    NetHandshakeClient client;
    REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
    (void)client.TakeHello(Second);
    CHECK(!client.IsSendDue(Second + 249'999'999));
    CHECK(client.IsSendDue(Second + 250'000'000));
    (void)client.TakeHello(Second + 250'000'000);
    CHECK(!client.IsSendDue(Second + 749'999'999));
    CHECK(client.IsSendDue(Second + 750'000'000));
    CHECK(client.SentCount() == 2);
}

TEST(NetHandshake_UnderLoadEveryoneNeedsACookie) {
    ServerFixture fixture;
    NetHandshakeLimits limits;
    limits.cookieHalfOpen = 0;
    REQUIRE(fixture.Start(limits));
    NetHandshakeClient client;
    REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
    const Span<const uint8> reply = fixture.Handle(client.TakeHello(Second), Peer(9));
    REQUIRE(KindOf(reply) == NetDatagramKind::CookieReply);
    CHECK(fixture.server.PendingCount() == 0);
    CHECK(fixture.stats.Total(StatHandshakeCookieSent) == 1);
    CHECK(!client.IsSendDue(Second + 1));
    REQUIRE(client.AcceptCookie(reply, Second + 1));
    CHECK(client.IsSendDue(Second + 1));
    const Span<const uint8> hello = client.TakeHello(Second + 1);
    // 쿠키는 그 주소의 것이다. 다른 주소에서는 다시 쿠키를 요구한다.
    CHECK(KindOf(fixture.Handle(hello, Peer(10))) == NetDatagramKind::CookieReply);
    CHECK(KindOf(fixture.Handle(hello, Peer(9))) == NetDatagramKind::Welcome);
}

TEST(NetHandshake_CookieSurvivesOneKeyChange) {
    ServerFixture fixture;
    NetHandshakeLimits limits;
    limits.cookieHalfOpen = 0;
    REQUIRE(fixture.Start(limits));
    NetHandshakeClient client;
    REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
    REQUIRE(client.AcceptCookie(fixture.Handle(client.TakeHello(Second), Peer(9)), Second));
    const Span<const uint8> hello = client.TakeHello(Second);
    fixture.server.Update(Second * 122, NetWatchedTime(Second * 122));
    fixture.server.Update(Second * 243, NetWatchedTime(Second * 243));
    CHECK(KindOf(fixture.Handle(hello, Peer(9), Second * 243)) == NetDatagramKind::CookieReply);
    ServerFixture other;
    REQUIRE(other.Start(limits));
    NetHandshakeClient second;
    REQUIRE(second.TryStart(other.server.PublicKey(), Second));
    REQUIRE(second.AcceptCookie(other.Handle(second.TakeHello(Second), Peer(9)), Second));
    other.server.Update(Second * 122, NetWatchedTime(Second * 122));
    CHECK(KindOf(other.Handle(second.TakeHello(Second * 122), Peer(9), Second * 122)) ==
          NetDatagramKind::Welcome);
}

TEST(NetHandshake_OnePrefixIsAskedForCookiesThenLimited) {
    ServerFixture fixture;
    NetHandshakeLimits limits;
    limits.prefixBurst = 3;
    limits.prefixPerSecond = 1;
    REQUIRE(fixture.Start(limits));
    uint32 welcomes = 0;
    uint32 cookies = 0;
    uint32 dropped = 0;
    for (uint32 index = 0; index < 10; ++index) {
        NetHandshakeClient client;
        REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
        Span<const uint8> reply = fixture.Handle(client.TakeHello(Second), Peer(9));
        if (KindOf(reply) == NetDatagramKind::CookieReply) {
            ++cookies;
            REQUIRE(client.AcceptCookie(reply, Second));
            reply = fixture.Handle(client.TakeHello(Second), Peer(9));
        }

        welcomes += KindOf(reply) == NetDatagramKind::Welcome ? 1 : 0;
        dropped += reply.IsEmpty() ? 1 : 0;
    }

    // 확인되지 않은 3번, 쿠키로 확인된 3번까지다.
    CHECK(welcomes == 6 && cookies == 7 && dropped == 4);
    CHECK(fixture.stats.Total(StatHandshakeCookieForced) == 7);
    CHECK(fixture.stats.Total(StatHandshakeDroppedRate) == 4);
    // 다른 prefix는 영향이 없고(자리가 겹칠 확률은 4,096분의 1), 시간이 지나면 다시 찬다.
    NetHandshakeClient later;
    REQUIRE(later.TryStart(fixture.server.PublicKey(), Second));
    CHECK(KindOf(fixture.Handle(later.TakeHello(Second), Peer(9), Second * 5)) ==
          NetDatagramKind::Welcome);
}

TEST(NetHandshake_ForgedHellosDoNotBlockOthers) {
    ServerFixture fixture;
    REQUIRE(fixture.Start());
    // 모양이 틀린 것과 위조한 주소의 온전한 Hello를 한도보다 훨씬 많이 보낸다.
    const uint8 garbage[] = {static_cast<uint8>(NetDatagramKind::Hello)};
    NetHandshakeClient forged;
    REQUIRE(forged.TryStart(fixture.server.PublicKey(), Second));
    uint8 hello[NetMaxDatagramBytes];
    platform::MemoryCopy(hello, forged.TakeHello(Second).Data(), sizeof(hello));
    for (uint32 index = 0; index < 5000; ++index) {
        CHECK(fixture.Handle(Span<const uint8>(garbage), Peer(index + 100)).IsEmpty());
        // e를 바꾸면 저장한 응답이 없는 새 handshake다.
        StoreLittleEndian<uint32>(hello + NetHelloMessageOffset, index);
        (void)fixture.Handle(Span<const uint8>(hello), Peer(index + 100));
    }

    NetHandshakeClient client;
    REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
    const Span<const uint8> cookie = fixture.Handle(client.TakeHello(Second), Peer(9));
    REQUIRE(KindOf(cookie) == NetDatagramKind::CookieReply);
    REQUIRE(client.AcceptCookie(cookie, Second));
    CHECK(KindOf(fixture.Handle(client.TakeHello(Second), Peer(9))) == NetDatagramKind::Welcome);
}

TEST(NetHandshake_AgreementAndHalfOpenLimits) {
    ServerFixture fixture;
    NetHandshakeLimits limits;
    limits.maxHalfOpen = 5;
    limits.maxPerSecond = 4;
    REQUIRE(fixture.Start(limits));
    uint32 welcomes = 0;
    for (uint32 index = 0; index < 6; ++index) {
        NetHandshakeClient client;
        REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
        welcomes += fixture.Handle(client.TakeHello(Second), Peer(index + 1)).IsEmpty() ? 0 : 1;
    }

    CHECK(welcomes == 4);
    CHECK(fixture.stats.Total(StatHandshakeDroppedRate) == 2);
    for (uint32 index = 0; index < 3; ++index) {
        NetHandshakeClient client;
        REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
        welcomes +=
            fixture.Handle(client.TakeHello(Second), Peer(index + 1), Second * 2).IsEmpty() ? 0 : 1;
    }

    CHECK(welcomes == 5);
    CHECK(fixture.stats.Total(StatHandshakeDroppedHalfOpenFull) == 2);
}

TEST(NetHandshake_RejectsMalformedHellos) {
    ServerFixture fixture;
    REQUIRE(fixture.Start());
    NetHandshakeClient client;
    REQUIRE(client.TryStart(fixture.server.PublicKey(), Second));
    uint8 hello[NetMaxDatagramBytes];
    platform::MemoryCopy(hello, client.TakeHello(Second).Data(), sizeof(hello));
    // 짧으면 답하지 않는다(증폭 방지).
    CHECK(fixture.Handle(Span<const uint8>(hello, sizeof(hello) - 1), Peer(1)).IsEmpty());
    CHECK(fixture.Handle(Span<const uint8>(hello, 40), Peer(1)).IsEmpty());
    hello[sizeof(hello) - 1] = 1;
    CHECK(fixture.Handle(Span<const uint8>(hello), Peer(1)).IsEmpty());
    hello[sizeof(hello) - 1] = 0;

    // version과 키가 다르면 평문으로 알린다.
    hello[NetHelloVersionOffset] ^= 0x40;
    Span<const uint8> reply = fixture.Handle(Span<const uint8>(hello), Peer(1));
    REQUIRE(KindOf(reply) == NetDatagramKind::Reject);
    CHECK(client.AcceptReject(reply));
    CHECK(client.RejectReason() == NetRejectReason::VersionMismatch);
    CHECK(client.RejectVersion() == NetProtocolVersion);
    hello[NetHelloVersionOffset] ^= 0x40;
    hello[NetHelloKeyIdOffset] ^= 0x40;
    reply = fixture.Handle(Span<const uint8>(hello), Peer(1));
    REQUIRE(KindOf(reply) == NetDatagramKind::Reject);
    CHECK(client.AcceptReject(reply));
    CHECK(client.RejectReason() == NetRejectReason::UnknownServerKey);
    hello[NetHelloKeyIdOffset] ^= 0x40;

    // e나 tag가 상하면 DH 뒤에 버리고 자리를 남기지 않는다.
    hello[NetHelloMessageOffset + crypto::ChannelKeyBytes] ^= 1;
    CHECK(fixture.Handle(Span<const uint8>(hello), Peer(1)).IsEmpty());
    CHECK(fixture.stats.Total(StatHandshakeDroppedBadKey) == 2);
    CHECK(fixture.server.PendingCount() == 0);
    hello[NetHelloMessageOffset + crypto::ChannelKeyBytes] ^= 1;
    CHECK(fixture.Handle(Span<const uint8>(hello), Peer(1)).Size() == NetWelcomeBytes);
}

TEST(NetHandshake_ClientIgnoresForeignReplies) {
    ServerFixture fixture;
    NetHandshakeLimits limits;
    limits.cookieHalfOpen = 1;
    REQUIRE(fixture.Start(limits));
    NetHandshakeClient first;
    NetHandshakeClient second;
    REQUIRE(first.TryStart(fixture.server.PublicKey(), Second));
    REQUIRE(second.TryStart(fixture.server.PublicKey(), Second));
    uint8 welcome[NetWelcomeBytes];
    const Span<const uint8> reply = fixture.Handle(first.TakeHello(Second), Peer(1));
    REQUIRE(reply.Size() == NetWelcomeBytes);
    platform::MemoryCopy(welcome, reply.Data(), NetWelcomeBytes);
    uint32 index = 0;
    CHECK(second.TryAcceptWelcome(Span<const uint8>(welcome), index).Error() ==
          ErrorCode::AuthenticationFailed);
    // 위조한 응답 뒤에도 진짜 응답을 받는다.
    for (usize at = 1; at < NetWelcomeBytes; at += 7) {
        welcome[at] ^= 1;
        CHECK(!first.TryAcceptWelcome(Span<const uint8>(welcome), index));
        welcome[at] ^= 1;
    }

    CHECK(!first.TryAcceptWelcome(Span<const uint8>(welcome, NetWelcomeBytes - 1), index));
    const Span<const uint8> cookie = fixture.Handle(second.TakeHello(Second), Peer(1));
    REQUIRE(KindOf(cookie) == NetDatagramKind::CookieReply);
    CHECK(!first.AcceptCookie(cookie, Second));
    CHECK(second.AcceptCookie(cookie, Second));
    CHECK(first.TryAcceptWelcome(Span<const uint8>(welcome), index));
}

} // namespace net_handshake_tests_file
} // namespace rocks::net::test
