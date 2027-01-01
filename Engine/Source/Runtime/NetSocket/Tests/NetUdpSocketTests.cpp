#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetInterfaces.h>
#include <NetSocket/NetResolver.h>
#include <NetSocket/NetSocket.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Memory.h>

namespace rocks::net::test {
namespace net_udp_socket_tests_file {
namespace {

// 멈춤을 막는 제한이다. 정상이면 loopback은 바로 도착한다.
constexpr uint32 HangLimitMs = 10'000;
constexpr usize PayloadBytes = 1200;

// 한 datagram이 올 때까지 기다려 받는다.
bool ReceiveOne(NetSocket& socket, Span<uint8> buffer, NetReceiveSlot& slot,
                NetStatBlock& stats) noexcept {
    slot.buffer = buffer;
    while (true) {
        auto received = socket.TryReceive(Span<NetReceiveSlot>(&slot, 1), stats);
        if (!received || received.Value().count == 1) {
            return received.IsOk();
        }

        auto waited = socket.TryWaitReadable(HangLimitMs);
        if (!waited || waited.Value() == NetWaitOutcome::TimedOut) {
            return false;
        }
    }
}

bool SendOne(NetSocket& socket, const NetAddress& to, Span<const uint8> bytes,
             NetStatBlock& stats) noexcept {
    const NetSendDatagram datagram{to, bytes};
    auto sent = socket.TrySend(Span<const NetSendDatagram>(&datagram, 1), stats);
    return sent && sent.Value() == 1;
}

} // namespace

TEST(NetUdpSocket_LoopbackRoundTrip) {
    REQUIRE(TryRegisterNetSocketStats());
    NetSocketDesc desc;
    desc.bindAddress = NetAddress::Ipv4Loopback(0);
    auto server = NetSocket::TryOpen(desc);
    auto client = NetSocket::TryOpen(desc);
    REQUIRE(server && client);
    const NetAddress serverAddress = server.Value().LocalAddress();
    CHECK(serverAddress.Kind() == NetAddressKind::Ipv4 && serverAddress.Port() != 0);

    NetStatBlock serverStats;
    NetStatBlock clientStats;
    REQUIRE(serverStats.TryInitialize(NetStatScope::Lane));
    REQUIRE(clientStats.TryInitialize(NetStatScope::Lane));
    uint8 payload[PayloadBytes];
    for (usize index = 0; index < PayloadBytes; ++index) {
        payload[index] = static_cast<uint8>(index * 7);
    }

    const uint64 beforeNs = client.Value().NowNs();
    REQUIRE(SendOne(client.Value(), serverAddress, Span<const uint8>(payload), clientStats));
    uint8 buffer[PayloadBytes] = {};
    NetReceiveSlot slot;
    REQUIRE(ReceiveOne(server.Value(), Span<uint8>(buffer), slot, serverStats));
    CHECK(slot.byteCount == PayloadBytes && platform::MemoryEquals(buffer, payload, PayloadBytes));
    CHECK(slot.address == client.Value().LocalAddress());
    CHECK(slot.receiveTimeNs >= beforeNs && slot.receiveTimeNs <= server.Value().NowNs());

    // 받은 주소로 답한다.
    REQUIRE(SendOne(server.Value(), slot.address, Span<const uint8>(payload, 3), serverStats));
    REQUIRE(ReceiveOne(client.Value(), Span<uint8>(buffer), slot, clientStats));
    CHECK(slot.byteCount == 3 && slot.address == serverAddress);
    CHECK(clientStats.Total(StatSocketSentBytes) == PayloadBytes);
    CHECK(serverStats.Total(StatSocketRecvBytes) == PayloadBytes);
    CHECK(clientStats.Total(StatSocketRecvDatagrams) == 1);
    CHECK(clientStats.Total(StatSocketSentWireBytes) == PayloadBytes + 28);
    CHECK(serverStats.Total(StatSocketRecvWireBytes) == PayloadBytes + 28);
    CHECK((serverStats.Total(StatSocketSentWireBytes) == 3 + 28 &&
           clientStats.Total(StatSocketRecvWireBytes) == 3 + 28));
}

TEST(NetUdpSocket_AnyAddressAcceptsIpv4) {
    REQUIRE(TryRegisterNetSocketStats());
    auto server = NetSocket::TryOpen({});
    auto client = NetSocket::TryOpen({});
    REQUIRE(server && client);
    NetStatBlock stats;
    const uint8 payload[] = {1, 2, 3};
    const uint16 port = server.Value().LocalAddress().Port();
    REQUIRE(
        SendOne(client.Value(), NetAddress::Ipv4Loopback(port), Span<const uint8>(payload), stats));
    uint8 buffer[16];
    NetReceiveSlot slot;
    REQUIRE(ReceiveOne(server.Value(), Span<uint8>(buffer), slot, stats));
    // mapped 주소가 아니라 IPv4로 보인다.
    CHECK(slot.address == NetAddress::Ipv4Loopback(client.Value().LocalAddress().Port()));
}

TEST(NetUdpSocket_TruncatedDatagramIsSkipped) {
    REQUIRE(TryRegisterNetSocketStats());
    NetSocketDesc desc;
    desc.bindAddress = NetAddress::Ipv4Loopback(0);
    auto server = NetSocket::TryOpen(desc);
    auto client = NetSocket::TryOpen(desc);
    REQUIRE(server && client);
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Lane));
    const uint8 large[64] = {};
    const uint8 small[] = {9};
    const NetAddress target = server.Value().LocalAddress();
    REQUIRE(SendOne(client.Value(), target, Span<const uint8>(large), stats));
    REQUIRE(SendOne(client.Value(), target, Span<const uint8>(small), stats));
    uint8 buffer[16];
    NetReceiveSlot slot;
    REQUIRE(ReceiveOne(server.Value(), Span<uint8>(buffer), slot, stats));
    CHECK(slot.byteCount == 1 && slot.buffer[0] == 9);
    CHECK(stats.Total(StatSocketRecvTruncated) == 1);
}

TEST(NetUdpSocket_BadDestinationDoesNotStopTheBatch) {
    REQUIRE(TryRegisterNetSocketStats());
    NetSocketDesc desc;
    desc.bindAddress = NetAddress::Ipv4Loopback(0);
    auto server = NetSocket::TryOpen(desc);
    auto client = NetSocket::TryOpen(desc);
    REQUIRE(server && client);
    NetStatBlock stats;
    REQUIRE(stats.TryInitialize(NetStatScope::Lane));
    const uint8 value[] = {5};
    const Span<const uint8> bytes(value);
    const NetSendDatagram datagrams[] = {{NetAddress::Memory(1), bytes},
                                         {NetAddress::Ipv6Loopback(9), bytes},
                                         {server.Value().LocalAddress(), bytes}};
    auto sent = client.Value().TrySend(Span<const NetSendDatagram>(datagrams), stats);
    CHECK(sent && sent.Value() == 3);
    CHECK(stats.Total(StatSocketSendFailed) == 2 && stats.Total(StatSocketSentDatagrams) == 1);
    uint8 buffer[16];
    NetReceiveSlot slot;
    CHECK(ReceiveOne(server.Value(), Span<uint8>(buffer), slot, stats));

    // 닫힌 포트로 보낸 뒤에도 받기가 실패하지 않는다(ICMP port unreachable).
    NetAddress closed;
    {
        auto gone = NetSocket::TryOpen(desc);
        REQUIRE(gone);
        closed = gone.Value().LocalAddress();
    }

    CHECK(SendOne(client.Value(), closed, bytes, stats));
    REQUIRE(SendOne(server.Value(), client.Value().LocalAddress(), bytes, stats));
    CHECK(ReceiveOne(client.Value(), Span<uint8>(buffer), slot, stats));
}

TEST(NetUdpSocket_WakeInterruptsTheWait) {
    auto socket = NetSocket::TryOpen({});
    REQUIRE(socket);
    socket.Value().Wake();
    auto waited = socket.Value().TryWaitReadable(HangLimitMs);
    CHECK(waited && waited.Value() == NetWaitOutcome::Woken);
    waited = socket.Value().TryWaitReadable(0);
    CHECK(waited && waited.Value() == NetWaitOutcome::TimedOut);
}

TEST(NetUdpSocket_OpenErrorsAndRebind) {
    NetSocketDesc desc;
    desc.bindAddress = NetAddress::Ipv4Loopback(0);
    auto first = NetSocket::TryOpen(desc);
    REQUIRE(first);
    const NetAddress before = first.Value().LocalAddress();
    desc.bindAddress = before;
    CHECK(NetSocket::TryOpen(desc).Error() == ErrorCode::AlreadyExists);
    desc.bindAddress = NetAddress::Memory(1);
    CHECK(NetSocket::TryOpen(desc).Error() == ErrorCode::InvalidArgument);

    REQUIRE(first.Value().TryRebind());
    const NetAddress after = first.Value().LocalAddress();
    CHECK(after.Port() != before.Port() && after.WithPort(1) == before.WithPort(1));
}

// 망의 수와 주소는 기계마다 다르다. 어디서나 참인 것만 본다.
TEST(NetInterfaces_EntriesAreConsistent) {
    Array<NetInterface> interfaces(NetAllocator());
    REQUIRE(TryListNetInterfaces(interfaces));
    bool hasLoopback = false;
    for (const NetInterface& entry : interfaces) {
        CHECK(entry.address.IsIp() && entry.address.Port() == 0 && entry.index != 0);
        CHECK(entry.isLoopback || !entry.address.IsLoopback());
        CHECK(!entry.broadcast.IsValid() || (entry.broadcast.Kind() == NetAddressKind::Ipv4 &&
                                             !(entry.broadcast == entry.address)));
        hasLoopback = hasLoopback || entry.isLoopback;
    }

    CHECK(hasLoopback);
}

TEST(NetUdpSocket_LanOptionsDoNotBreakTheSocket) {
    REQUIRE(TryRegisterNetSocketStats());
    auto group = NetAddress::TryParse("[ff12::526f:636b]:1");
    REQUIRE(group);
    NetSocketDesc desc;
    desc.allowBroadcast = true;
    desc.multicastGroup = group.Value();
    auto server = NetSocket::TryOpen(desc);
    auto client = NetSocket::TryOpen(desc);
    REQUIRE(server && client);
    NetStatBlock stats;
    const uint8 payload[] = {1, 2, 3};
    const uint16 port = server.Value().LocalAddress().Port();
    REQUIRE(
        SendOne(client.Value(), NetAddress::Ipv4Loopback(port), Span<const uint8>(payload), stats));
    uint8 buffer[16];
    NetReceiveSlot slot;
    REQUIRE(ReceiveOne(server.Value(), Span<uint8>(buffer), slot, stats));
    CHECK(slot.byteCount == 3);
}

TEST(NetResolver_LiteralsAndErrors) {
    NetAddress addresses[4];
    auto count = TryResolveNetHost("127.0.0.1", 80, Span<NetAddress>(addresses));
    REQUIRE(count);
    CHECK(count.Value() >= 1 && addresses[0] == NetAddress::Ipv4Loopback(80));
    count = TryResolveNetHost("localhost", 80, Span<NetAddress>(addresses));
    REQUIRE(count);
    CHECK(count.Value() >= 1 && addresses[0].IsLoopback() && addresses[0].Port() == 80);

    const auto rejects = [&](StringView host, uint16 port) noexcept {
        return TryResolveNetHost(host, port, Span<NetAddress>(addresses)).Error() ==
               ErrorCode::InvalidArgument;
    };
    CHECK(rejects("", 80) && rejects("localhost", 0) && rejects("a b", 80));
    CHECK(rejects("\xED\x95\x9C", 80));
    CHECK(TryResolveNetHost("localhost", 80, {}).Error() == ErrorCode::InvalidArgument);
}

TEST(NetResolver_TargetText) {
    NetAddress addresses[2];
    const auto resolve = [&](StringView text) noexcept {
        return TryResolveNetTarget(text, 7777, Span<NetAddress>(addresses));
    };
    auto count = resolve("203.0.113.7");
    REQUIRE(count);
    CHECK(count.Value() == 1 && addresses[0].Port() == 7777);
    REQUIRE(resolve("[2001:db8::1]:80"));
    CHECK(addresses[0].Kind() == NetAddressKind::Ipv6 && addresses[0].Port() == 80);
    REQUIRE(resolve("localhost:81"));
    CHECK(addresses[0].IsLoopback() && addresses[0].Port() == 81);
    REQUIRE(resolve("localhost"));
    CHECK(addresses[0].IsLoopback() && addresses[0].Port() == 7777);

    for (const StringView text :
         {StringView(""), StringView("localhost:"), StringView("localhost:0"),
          StringView("localhost:65536"), StringView("localhost:x"), StringView(":80")}) {
        CHECK(resolve(text).Error() == ErrorCode::InvalidArgument);
        CHECK(TrySplitNetTarget(text, 7777).Error() == ErrorCode::InvalidArgument);
    }

    auto split = TrySplitNetTarget("play.example.com:81", 7777);
    REQUIRE(split);
    CHECK(split.Value().host == StringView("play.example.com") && split.Value().port == 81);
    CHECK(TryResolveNetTarget("203.0.113.7", 7777, {}).Error() == ErrorCode::InvalidArgument);
}

} // namespace net_udp_socket_tests_file
} // namespace rocks::net::test
