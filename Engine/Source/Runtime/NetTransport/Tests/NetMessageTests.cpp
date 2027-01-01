#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetSocketStats.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetReliableChannel.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net::test {
namespace net_message_tests_file {
namespace {

constexpr uint32 TicksPerSecond = 60;
constexpr usize StreamFrameBytes = 900;

usize SizeOf(uint32 number) noexcept {
    return usize{1} + number * 53 % 700 + (number % 10 == 0 ? 20'000 : 0);
}

// 메시지를 차례대로 받는지 보고, streaming이면 끝없이 Datagram frame을 채운다.
struct Peer final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader& reader) noexcept override {
        streamedBytes += reader.RemainingBits() / 8;
        return NetFrameOutcome::Accepted;
    }

    bool WriteFrames(NetConnection&, NetPacketWriter& packet, uint32) noexcept override {
        if (!streaming) {
            return false;
        }

        NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Datagram);
        uint8 bytes[StreamFrameBytes] = {};
        bits.WriteBytes(Span<const uint8>(bytes));
        packet.Track({.kind = 1});
        (void)packet.EndFrame();
        return true;
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8> message) noexcept override {
        if (retryMessages != 0) {
            --retryMessages;
            return NetFrameOutcome::Retry;
        }

        intact = intact && message.Size() == SizeOf(received);
        for (usize index = 0; index < message.Size(); ++index) {
            intact = intact && message[index] == static_cast<uint8>(received + index);
        }

        ++received;
        receivedBytes += message.Size();
        return rejectMessages ? NetFrameOutcome::Rejected : NetFrameOutcome::Accepted;
    }

    void OnMessageDelivered(NetConnection& connection, uint32 sequence) noexcept override {
        intact = intact && sequence == confirmed;
        ++confirmed;
        if (closeOnDelivered) {
            connection.Close(NetCloseReason::Timeout);
        }
    }

    void OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept override {
        ++fates;
        afterClosed += closed != 0 ? 1 : 0;
        if (interfereOnLoss && !fate.delivered) {
            const uint8 byte = 1;
            sentWhileClosing += connection.TrySendMessage(Span<const uint8>(&byte, 1)) ? 1 : 0;
            connection.Close(NetCloseReason::Timeout);
            connection.Close(NetCloseReason::Kicked);
        }
    }

    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
        if (state == NetConnectionState::Closed) {
            ++closed;
            reason = connection.CloseReason();
        }
    }

    uint64 streamedBytes = 0;
    uint32 retryMessages = 0;
    uint64 receivedBytes = 0;
    uint32 received = 0;
    uint32 confirmed = 0;
    uint32 fates = 0;
    uint32 closed = 0;
    NetCloseReason reason = NetCloseReason::None;
    bool intact = true;
    bool streaming = false;
    bool rejectMessages = false;
    bool closeOnDelivered = false;
    bool interfereOnLoss = false;
    uint32 afterClosed = 0;
    uint32 sentWhileClosing = 0;
};

struct Pair {
    bool Open(const NetConnectionBedDesc& desc = {}) noexcept {
        return bed.TryInitialize(desc, server, client) && bed.TryConnectAll() &&
               bed.RunUntil([this]() noexcept { return ServerSide() != nullptr && IsClientOpen(); },
                            6 * TicksPerSecond);
    }

    NetConnection* ServerSide() noexcept {
        return bed.Server().FindConnection(1);
    }

    bool IsClientOpen() noexcept {
        const NetConnection* connection = bed.ClientConnection(0);
        return connection != nullptr && connection->State() == NetConnectionState::Open;
    }

    Peer server;
    Peer client;
    NetConnectionBed bed; // peer보다 먼저 없어진다
};

bool Send(NetConnection& connection, uint32 number) noexcept {
    Array<uint8> bytes(NetAllocator());
    if (!bytes.TryResize(SizeOf(number))) {
        return false;
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] = static_cast<uint8>(number + index);
    }

    return static_cast<bool>(connection.TrySendMessage(bytes.View()));
}

} // namespace

TEST(NetMessage_ArriveInOrderBothWays) {
    Pair pair;
    REQUIRE(pair.Open());
    for (uint32 number = 0; number < 40; ++number) {
        REQUIRE(Send(*pair.ServerSide(), number));
        REQUIRE(Send(*pair.bed.ClientConnection(0), number));
    }

    CHECK(pair.bed.RunUntil(
        [&]() noexcept { return pair.client.confirmed == 40 && pair.server.confirmed == 40; },
        30 * TicksPerSecond));
    CHECK(pair.client.received == 40 && pair.server.received == 40);
    CHECK(pair.client.intact && pair.server.intact);
    // 연결이 쓴 항목은 위 계층에 가지 않는다.
    CHECK(pair.client.fates == 0 && pair.server.fates == 0);
    CHECK(pair.ServerSide()->Stats().Total(StatConnViolations) == 0);
    CHECK(pair.ServerSide()->Stats().Total(StatReliableResent) == 0);
}

#if ROCKS_WITH_NET_SIMULATION
TEST(NetMessage_SurviveABadNetwork) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.seed = rocks::test::CurrentSeed();
    REQUIRE(pair.Open(desc));
    // 붙은 뒤에 건다. 접속의 재시도는 이 시험의 관심이 아니다.
    NetSimulationConditions conditions =
        NetSimulationPresetConditions(NetSimulationPreset::Terrible);
    conditions.reorderPercent = 5.0F;
    pair.bed.Client(0).Simulator()->SetConditions(conditions);
    for (uint32 number = 0; number < 40; ++number) {
        REQUIRE(Send(*pair.ServerSide(), number));
    }

    CHECK(pair.bed.RunUntil([&]() noexcept { return pair.server.confirmed == 40; },
                            120 * TicksPerSecond));
    CHECK(pair.client.received == 40 && pair.client.intact);
    REQUIRE(pair.ServerSide() != nullptr);
    CHECK(pair.ServerSide()->Stats().Total(StatReliableResent) > 0);
    CHECK(pair.ServerSide()->Stats().Total(StatConnViolations) == 0);
}

TEST(NetMessage_RetriedMessagesComeAgain) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.client.retryMessages = 4;
    for (uint32 number = 0; number < 20; ++number) {
        REQUIRE(Send(*pair.ServerSide(), number));
    }

    // 받지 않은 동안에는 뒤의 것도 오지 않고, 보낸 쪽에 처리했다고 알리지 않는다.
    CHECK(pair.bed.RunUntil(
        [&]() noexcept {
            const bool waiting = pair.client.retryMessages != 0;
            CHECK((!waiting || (pair.client.received == 0 && pair.server.confirmed == 0)));
            return pair.server.confirmed == 20;
        },
        30 * TicksPerSecond));
    CHECK((pair.client.retryMessages == 0 && pair.client.received == 20));
    CHECK((pair.client.intact && pair.server.intact));
    CHECK(pair.ServerSide()->Stats().Total(StatReliableResent) > 0);
    CHECK(pair.bed.ClientConnection(0)->Stats().Total(StatConnViolations) == 0);
    CHECK(pair.bed.ClientConnection(0)->Stats().Total(StatConnRecvRetried) == 4);
}

TEST(NetMessage_RateFollowsTheNetwork) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.server.streaming = true;
    pair.bed.Run(5 * TicksPerSecond);
    NetConnection& server = *pair.ServerSide();
    CHECK(server.SendRate() == server.MaxSendRate());
    CHECK(server.IsSendLimited());
    pair.bed.Client(0).Simulator()->SetConditions({.lossPercent = 30.0F});
    pair.bed.Run(10 * TicksPerSecond);
    // 바닥 근처에서는 초당 패킷이 적어 손실률을 믿지 않으므로 조금 오르내린다.
    CHECK(server.SendRate() <= 20'000);
    CHECK(server.Stats().Total(StatRateAdjustDown) > 0);
    pair.bed.Client(0).Simulator()->SetConditions({});
    pair.bed.Run(20 * TicksPerSecond);
    CHECK(server.SendRate() == server.MaxSendRate());
    CHECK(server.Stats().Total(StatRateAdjustUp) > 0);
}
#endif

TEST(NetMessage_SendingStaysWithinTheRate) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.server.streaming = true;
    pair.bed.Run(2 * TicksPerSecond);
    NetConnection& server = *pair.ServerSide();
    const uint64 before = server.Stats().Total(StatBudgetUsedBytes);
    pair.bed.Run(10 * TicksPerSecond);
    const uint64 used = server.Stats().Total(StatBudgetUsedBytes) - before;
    CHECK(used >= 600'000 && used <= 660'000);
    CHECK(server.Stats().Total(StatBudgetExhaustedTicks) > 0);

    server.SetMaxSendRate(20'000);
    pair.bed.Run(2 * TicksPerSecond);
    const uint64 lowered = server.Stats().Total(StatBudgetUsedBytes);
    pair.bed.Run(10 * TicksPerSecond);
    const uint64 usedLowered = server.Stats().Total(StatBudgetUsedBytes) - lowered;
    CHECK(usedLowered >= 185'000 && usedLowered <= 210'000);
    // 0을 넣어도 하한은 남는다.
    server.SetMaxSendRate(0);
    CHECK(server.SendRate() == server.Settings().rate.minimum);
    // 설정의 상한은 넘지 못한다.
    server.SetMaxSendRate(1'000'000);
    CHECK(server.SendRate() == server.Settings().rate.maximum);
}

TEST(NetMessage_LargeMessagesDoNotStarveOtherContent) {
    Pair pair;
    REQUIRE(pair.Open());
    for (uint32 number = 0; number < 40; ++number) {
        REQUIRE(Send(*pair.ServerSide(), number * 10)); // 모두 크다
    }

    pair.server.streaming = true;
    pair.bed.Run(8 * TicksPerSecond);
    // 받은 순번과 크기는 이 시험의 관심이 아니다. 둘 다 제 몫을 받는지만 본다.
    const uint64 streamed = pair.client.streamedBytes;
    const uint64 messages = pair.client.receivedBytes;
    CHECK(streamed > 120'000);
    CHECK(messages > 120'000);

    // 다른 것이 없으면 메시지가 남은 대역을 모두 쓴다.
    pair.server.streaming = false;
    pair.bed.Run(4 * TicksPerSecond);
    CHECK(pair.client.receivedBytes - messages > 180'000);
}

TEST(NetMessage_TooMuchQueuedClosesTheConnection) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.reliable.maxQueuedBytes = 50'000;
    REQUIRE(pair.Open(desc));
    NetConnection& server = *pair.ServerSide();
    CHECK(server.TrySendMessage({}).Error() == ErrorCode::InvalidArgument);
    uint8 bytes[NetReliableFragmentBytes] = {};
    uint32 queued = 0;
    while (server.TrySendMessage(Span<const uint8>(bytes))) {
        ++queued;
    }

    CHECK(queued == 45);
    CHECK(server.State() == NetConnectionState::Closing);
    CHECK(server.TrySendMessage(Span<const uint8>(bytes)).Error() == ErrorCode::NotReady);
    pair.bed.Run(10);
    CHECK(pair.client.closed == 1 && pair.client.reason == NetCloseReason::ReliableOverflow);
    // 닫느라 놓은 메시지는 도착했다고 알리지 않는다.
    CHECK(pair.server.confirmed == 0);
}

TEST(NetMessage_RejectedOrOversizedIsAViolation) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.server.rejectMessages = true;
    REQUIRE(Send(*pair.bed.ClientConnection(0), 1));
    pair.bed.Run(TicksPerSecond);
    // 거절한 메시지는 건너뛸 수 없으므로 바로 닫는다. 보낸 쪽은 처리됐다고 듣지 않는다.
    CHECK(pair.server.received == 1 && pair.client.confirmed == 0);
    CHECK(pair.server.closed == 1 && pair.server.reason == NetCloseReason::ProtocolViolation);

    Pair limited;
    REQUIRE(limited.Open());
    limited.ServerSide()->SetReceiveLimits(4096, 8);
    REQUIRE(Send(*limited.bed.ClientConnection(0), 10));
    limited.bed.Run(10 * TicksPerSecond);
    CHECK(limited.server.received == 0);
    CHECK(limited.server.closed == 1 && limited.server.reason == NetCloseReason::ProtocolViolation);
}

// 물어본 자리만큼만 넣으면 닫히지 않고, 닫는 연결에는 자리가 없다.
TEST(NetMessage_RoomIsNeverMoreThanTheQueueTakes) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.reliable.maxQueuedBytes = 50'000;
    REQUIRE(pair.Open(desc));
    NetConnection& server = *pair.ServerSide();
    static const uint8 bytes[50'000] = {};
    const usize largest = server.MessageRoom().largest;
    CHECK((largest > 20'000 && largest < 25'000));
    while (server.MessageRoom().now != 0) {
        const usize room = server.MessageRoom().now;
        REQUIRE(server.TrySendMessage(Span<const uint8>(bytes, room < 700 ? room : 700)));
    }

    CHECK((server.State() == NetConnectionState::Open && server.MessageRoom().largest == largest));
    server.Close(NetCloseReason::Kicked);
    CHECK((server.MessageRoom().now == 0 && server.MessageRoom().largest == 0));
}

// 보내는 쪽의 설정이 받는 쪽보다 커도 위반이 아니다.
TEST(NetMessage_SendLimitsDoNotLimitThePeer) {
    NetConnectionBedDesc desc;
    desc.connection.reliable.maxMessageBytes = 4096;
    Pair pair;
    REQUIRE(pair.Open(desc));
    CHECK(Send(*pair.ServerSide(), 1));
    CHECK(!Send(*pair.ServerSide(), 10)); // 20 KB다
    CHECK(pair.ServerSide()->State() == NetConnectionState::Open);
    NetReliableChannel narrow;
    REQUIRE(narrow.TryInitialize(desc.connection.reliable));
    NetReliableChannel wide;
    REQUIRE(wide.TryInitialize({}));
    Array<uint8> message(NetAllocator());
    REQUIRE(message.TryResize(20'000));
    REQUIRE(wide.TryQueue(message.View()));
    NetStatBlock stats;
    for (uint32 packet = 0; packet < 30 && narrow.PeekReady().IsEmpty(); ++packet) {
        uint8 body[NetMaxBodyBytes] = {};
        NetPacketWriter writer(Span<uint8>(body), NetMaxPacketItems);
        while (wide.WriteNext(writer, stats)) {
        }

        NetFrameReader frames(writer.Body());
        NetFrameView view;
        while (frames.Next(view)) {
            NetBitReader content(view.content);
            CHECK(narrow.Receive(content) == NetReliableOutcome::Accepted);
        }
    }

    CHECK(narrow.PeekReady().Size() == 20'000);
}

TEST(NetMessage_ClosingInACallbackStaysConsistent) {
    {
        // 도착을 알리는 도중에 바로 닫는다. 그 뒤에는 아무것도 알리지 않는다.
        Pair pair;
        REQUIRE(pair.Open());
        pair.server.streaming = true;
        pair.server.closeOnDelivered = true;
        REQUIRE(Send(*pair.ServerSide(), 0));
        REQUIRE(Send(*pair.ServerSide(), 1));
        pair.bed.Run(3 * TicksPerSecond);
        CHECK(pair.server.confirmed == 1 && pair.server.closed == 1);
        CHECK(pair.server.fates != 0 && pair.server.afterClosed == 0);
    }

    // 상대가 닫아 남은 것을 놓는 동안 위 계층이 끼어들어도 사유와 횟수는 그대로다.
    Pair pair;
    REQUIRE(pair.Open());
    pair.server.streaming = true;
    pair.bed.Run(10);
    pair.server.interfereOnLoss = true;
    pair.bed.ClientConnection(0)->Close(NetCloseReason::Quit);
    pair.bed.Run(TicksPerSecond);
    CHECK(pair.server.closed == 1 && pair.server.reason == NetCloseReason::Quit);
    CHECK(pair.server.sentWhileClosing == 0 && pair.server.afterClosed == 0);
}

TEST(NetMessage_CloseCanWaitForMessages) {
    Pair pair;
    REQUIRE(pair.Open());
    REQUIRE(Send(*pair.ServerSide(), 0));
    pair.ServerSide()->CloseAfterMessages(NetCloseReason::Rejected);
    CHECK(!Send(*pair.ServerSide(), 1));
    pair.bed.Run(2 * TicksPerSecond);
    CHECK(pair.client.received == 1 && pair.client.intact);
    CHECK(pair.client.closed == 1 && pair.client.reason == NetCloseReason::Rejected);

    // 상대가 듣지 않으면 기다리다 닫는다.
    Pair silent;
    REQUIRE(silent.Open());
    REQUIRE(Send(*silent.ServerSide(), 0));
    REQUIRE(silent.bed.Client(0).TryRebind());
    silent.bed.ClientConnection(0)->Close(NetCloseReason::Timeout);
    silent.ServerSide()->CloseAfterMessages(NetCloseReason::Rejected);
    silent.bed.Run(TicksPerSecond);
    CHECK(silent.server.closed == 0);
    silent.bed.Run(2 * TicksPerSecond);
    CHECK(silent.server.closed == 1 && silent.server.reason == NetCloseReason::Rejected);
}

#if ROCKS_WITH_NET_SIMULATION
TEST(NetConnection_MovingDoesNotLowerTheRate) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.conditions.delayMs = 50.0F;
    REQUIRE(pair.Open(desc));
    pair.server.streaming = true;
    pair.bed.Run(3 * TicksPerSecond);
    NetConnection& server = *pair.ServerSide();
    REQUIRE(server.SendRate() == server.MaxSendRate());
    const uint64 lowered = server.Stats().Total(StatRateAdjustDown);
    REQUIRE(pair.bed.Client(0).TryRebind());
    REQUIRE(
        pair.bed.RunUntil([&]() noexcept { return server.Stats().Total(StatPathMigrated) == 1; },
                          3 * TicksPerSecond));
    pair.bed.Run(3 * TicksPerSecond);
    // 옛 주소로 가다 사라진 것은 세지만 새 길의 손실이 아니다.
    CHECK(server.Stats().Total(StatPacketLost) > 0);
    CHECK(server.LossPercent(pair.bed.NowNs()) == 0.0);
    CHECK(server.Stats().Total(StatRateAdjustDown) == lowered);
    CHECK(server.SendRate() == server.MaxSendRate());
}
#endif

// 소켓이 고장 나면 받기와 보내기가 알리고, 다시 열면 같은 연결이 이어진다.
TEST(NetConnection_ReboundSocketsCarryOn) {
    Pair pair;
    REQUIRE(pair.Open());
    NetEndpoint& client = pair.bed.Client(0);
    REQUIRE(pair.bed.Network().BreakSocket(client.LocalAddress()));
    CHECK(client.Receive(pair.bed.Tick()).Error() == ErrorCode::IoError);
    CHECK(client.Send(pair.bed.Tick()).Error() == ErrorCode::IoError);
    // 저절로 낫지 않는다.
    CHECK(client.Receive(pair.bed.Tick()).Error() == ErrorCode::IoError);
    REQUIRE(Send(*pair.bed.ClientConnection(0), 0));
    REQUIRE(client.TryRebind());
    CHECK(client.Receive(pair.bed.Tick()));
    CHECK(client.Send(pair.bed.Tick()));
    REQUIRE(Send(*pair.ServerSide(), 0));
    CHECK(pair.bed.RunUntil(
        [&]() noexcept { return pair.client.received == 1 && pair.server.received == 1; },
        5 * TicksPerSecond));
    CHECK((pair.client.closed == 0 && pair.server.closed == 0));
}

TEST(NetConnection_FollowsTheClientToANewAddress) {
    Pair pair;
    REQUIRE(pair.Open());
    NetConnection& server = *pair.ServerSide();
    const NetAddress before = server.RemoteAddress();
    pair.bed.Run(TicksPerSecond);
    REQUIRE(pair.bed.Client(0).TryRebind());
    REQUIRE(!(pair.bed.Client(0).LocalAddress() == before));
    for (uint32 number = 0; number < 5; ++number) {
        REQUIRE(Send(server, number));
    }

    CHECK(pair.bed.RunUntil([&]() noexcept { return pair.client.received == 5; },
                            5 * TicksPerSecond));
    CHECK(server.RemoteAddress() == pair.bed.Client(0).LocalAddress());
    CHECK(server.Stats().Total(StatPathMigrated) == 1);
    CHECK(server.Stats().Total(StatPathProbeFailed) == 0);
    CHECK(pair.client.intact && pair.client.closed == 0 && pair.server.closed == 0);
    // 클라이언트에게 서버의 주소는 그대로다.
    CHECK(pair.bed.ClientConnection(0)->Stats().Total(StatPathMigrated) == 0);
}

// 연결을 여는 첫 패킷이 다른 주소에서 온다. 출발 주소는 꾸밀 수 있으므로, 확인하기 전에는 Welcome을
// 보낸 주소로만 보낸다.
TEST(NetConnection_OpensAtTheAddressThatWasAnswered) {
    for (const bool isFull : {false, true}) {
        Pair pair;
        NetConnectionBedDesc desc;
        desc.clientCount = 2;
        desc.maxConnections = isFull ? 1 : 2;
        REQUIRE(pair.bed.TryInitialize(desc, pair.server, pair.client));
        NetEndpoint& server = pair.bed.Server();
        const auto connect = [&](uint32 index) noexcept {
            REQUIRE(pair.bed.Client(index).TryConnect(server.LocalAddress(), server.PublicKey()));
        };
        connect(1);
        REQUIRE(pair.bed.RunUntil([&]() noexcept { return server.ConnectionCount() == 1; },
                                  TicksPerSecond));
        pair.bed.Run(TicksPerSecond);
        REQUIRE(server.HalfOpenCount() == 0);
        NetEndpoint& client = pair.bed.Client(0);
        connect(0);
        // Welcome까지만 주고받는다. 클라이언트의 첫 패킷은 아직 나가지 않았다.
        REQUIRE(client.Send(pair.bed.Tick()));
        REQUIRE(server.Receive(pair.bed.Tick()));
        REQUIRE(server.HalfOpenCount() == 1);
        REQUIRE(client.Receive(pair.bed.Tick()));
        REQUIRE(pair.bed.ClientConnection(0)->State() == NetConnectionState::Open);
        REQUIRE(pair.bed.ClientConnection(0)->Stats().Total(StatPacketSent) == 0);
        const NetAddress answered = client.LocalAddress();
        REQUIRE(client.TryRebind());
        const uint64 before = client.LaneTotal(StatSocketRecvDatagrams);
        if (isFull) {
            // 정원이 찼다는 답도 새 주소로는 가지 않는다.
            pair.bed.Run(TicksPerSecond);
            CHECK(server.Stats().Host().Total(StatHandshakeDroppedFull) != 0);
            CHECK(client.LaneTotal(StatSocketRecvDatagrams) == before);
            continue;
        }

        const NetConnection* opened = nullptr;
        REQUIRE(pair.bed.RunUntil(
            [&]() noexcept {
                opened = server.FindConnection(2);
                return opened != nullptr;
            },
            TicksPerSecond));
        CHECK(opened->RemoteAddress() == answered);
        pair.bed.Run(TicksPerSecond);
        CHECK(opened->RemoteAddress() == client.LocalAddress());
        CHECK(opened->Stats().Total(StatPathMigrated) == 1);
    }
}

// 서버가 매 tick 신뢰 메시지와 번호가 늘어나는 frame을 함께 보낸다. 받는 쪽은 그 순서를 적는다.
struct Orderly final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader&) noexcept override {
        ++frames;
        framesFirst += messages < frames ? 1 : 0;
        return NetFrameOutcome::Accepted;
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
        ++messages;
        messagesFirst += frames < messages ? 1 : 0;
        return NetFrameOutcome::Accepted;
    }

    bool WantsWholePacket(NetConnection&) noexcept override {
        ++asked;
        return isWhole;
    }

    bool WriteFrames(NetConnection&, NetPacketWriter& packet, uint32) noexcept override {
        if (!isSending) {
            return false;
        }

        ++writes;
        whole += packet.RemainingContentBytes() >= NetGuaranteedContentBytes ? 1 : 0;
        const usize size = frameBytes < packet.RemainingContentBytes()
                               ? frameBytes
                               : packet.RemainingContentBytes();
        NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Datagram);
        for (usize byte = 0; byte < size; ++byte) {
            bits.WriteBits(1, 8);
        }

        packet.Track({.kind = 1});
        CHECK(packet.EndFrame());
        return hasMore;
    }

    void OnPacketFate(NetConnection&, const NetPacketFate&) noexcept override {
    }

    void OnStateChanged(NetConnection&, NetConnectionState state) noexcept override {
        closed += state == NetConnectionState::Closed ? 1 : 0;
    }

    usize frameBytes = 8;
    uint32 frames = 0;
    uint32 messages = 0;
    // 한 패킷에서 그것이 먼저 온 수다.
    uint32 framesFirst = 0;
    uint32 messagesFirst = 0;
    uint32 asked = 0;
    uint32 writes = 0;
    uint32 whole = 0;
    uint32 closed = 0;
    bool isWhole = false;
    bool isSending = false;
    bool hasMore = false;
};

struct OrderlyPair {
    OrderlyPair() noexcept {
        REQUIRE((bed.TryInitialize({}, server, client) && bed.TryConnectAll()));
        REQUIRE(bed.RunUntil(
            [this]() noexcept {
                const NetConnection* mine = bed.ClientConnection(0);
                return bed.Server().FindConnection(1) != nullptr && mine != nullptr &&
                       mine->State() == NetConnectionState::Open;
            },
            6 * TicksPerSecond));
    }

    // tick마다 100 byte 메시지 하나와 frame 하나를 보낸다.
    void Run(uint32 ticks) noexcept {
        server.isSending = true;
        const uint8 bytes[100] = {};
        for (uint32 tick = 0; tick < ticks; ++tick) {
            REQUIRE(bed.Server().FindConnection(1)->TrySendMessage(Span<const uint8>(bytes)));
            bed.Run(1);
        }
    }

    Orderly server;
    Orderly client;
    NetConnectionBed bed; // 위의 것보다 먼저 없어진다
};

// 메시지가 앞이고, WantsWholePacket이 참이면 frame이 앞이다. 남은 자리에는 메시지가 함께 실린다.
TEST(NetMessage_WholePacketsComeBeforeMessages) {
    for (const bool isWhole : {false, true}) {
        OrderlyPair pair;
        pair.server.isWhole = isWhole;
        pair.Run(60);
        pair.bed.Run(10);
        CHECK((pair.server.asked != 0 && pair.client.messages == 60 && pair.client.frames >= 60));
        if (isWhole) {
            CHECK((pair.server.whole == pair.server.writes && pair.client.messagesFirst == 0));
            CHECK(pair.client.framesFirst >= 55);
        } else {
            CHECK((pair.server.whole < 15 && pair.client.framesFirst <= pair.client.frames - 60));
        }
    }
}

// 큰 것을 먼저 실어 자리가 없어도 메시지는 다음 패킷에 간다. 메시지의 몫도 그대로 센다.
TEST(NetMessage_WholePacketsDoNotLoseMessages) {
    OrderlyPair pair;
    pair.server.isWhole = true;
    pair.server.frameBytes = 1'000;
    pair.server.hasMore = true;
    pair.Run(60);
    // 언제나 frame이 앞이고 더 있다고 답해도 남은 자리에 메시지가 실린다. 한 패킷에 하나쯤이다.
    CHECK((pair.server.whole == pair.server.writes && pair.client.messages >= 25));
    pair.server.isWhole = false;
    pair.server.hasMore = false;
    pair.bed.Run(60);
    CHECK(pair.client.messages == 60);
}

} // namespace net_message_tests_file
} // namespace rocks::net::test
