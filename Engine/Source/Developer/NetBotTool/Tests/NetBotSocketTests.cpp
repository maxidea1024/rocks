#include <Core/Move.h>
#include <Crypto/KeyId.h>
#include <NetBotTool/NetBotRun.h>
#include <NetSession/NetSessionServer.h>
#include <NetSession/NetSessionStats.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 봇이 OS의 소켓과 진짜 시각으로 서버 하나에 붙었다 나간다(Docs/Design/GameNetworking 7.58절).
// 규칙은 NetBotToolTests가 프로세스 안의 망으로 보고, 여기서는 이어지는지만 본다.
namespace rocks::net::test {
namespace net_bot_socket_tests_file {
namespace {

constexpr uint64 TickNs = 1'000'000'000 / 60;
constexpr uint64 LimitNs = 60'000'000'000;

struct Host final : public NetSessionServerHandler {
    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        CHECK(session->TryStartPlayer(player, false));
        ++joined;
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        quit += player.Connection().CloseReason() == NetCloseReason::Quit ? 1 : 0;
    }

    NetFrameOutcome OnMessage(NetSessionPlayer&, Span<const uint8>) noexcept override {
        return NetFrameOutcome::Accepted; // 레벨의 보고다
    }

    // 상태가 tick마다 간다.
    bool WriteFrames(NetSessionPlayer&, NetPacketWriter& packet, uint32) noexcept override {
        packet.BeginFrame(NetFrameKind::State).WriteBits(0x5A, 8);
        (void)packet.EndFrame();
        return false;
    }

    NetSessionServer* session = nullptr;
    uint32 joined = 0;
    uint32 quit = 0;
};

} // namespace

TEST(NetBotRun_WorksOverRealSockets) {
    REQUIRE(TryRegisterNetTransportStats() && TryRegisterNetSessionStats());
    auto keyId = crypto::TryNewKeyId();
    REQUIRE(keyId);
    auto key = crypto::ChannelServerKey::TryGenerate(keyId.Value());
    REQUIRE(key);
    NetAuthNone auth;
    Host host;
    NetSessionServer server;
    NetSessionServerDesc desc;
    desc.auth = &auth;
    desc.worldName = "Arena";
    desc.contentHash.bytes[0] = 1;
    desc.limits.maxPlayers = 16;
    desc.endpoint.serverKey = Move(key.Value());
    desc.endpoint.socket.bindAddress = NetAddress::Ipv4Loopback(0);
    desc.endpoint.stats.role = NetStatRole::Server;
    REQUIRE(server.TryInitialize(Move(desc), host));
    host.session = &server;

    NetBotRunDesc bots;
    bots.addresses[0] = server.Endpoint().LocalAddress();
    bots.addressCount = 1;
    bots.crowd.count = 8;
    bots.crowd.threads = 2;
    bots.crowd.joinRate = 200;
    const uint64 startNs = platform::MonotonicNanoseconds();
    NetBotRun run;
    REQUIRE(run.TryStart(Move(bots), startNs));
    uint32 ticks = 0;
    const auto runUntil = [&](auto&& done) noexcept {
        for (;;) {
            const uint64 nowNs = platform::MonotonicNanoseconds();
            if (done()) {
                return true;
            } else if (nowNs - startNs > LimitNs || run.HasFailed()) {
                return false; // 시험이 멈추지 않게 하는 시한일 뿐이다
            }

            if (nowNs - startNs >= ticks * TickNs) {
                ++ticks;
                CHECK(server.Receive(NetTick(ticks)) && server.Send(NetTick(ticks)));
            }

            run.Update(nowNs);
            platform::SleepFor(1);
        }
    };
    REQUIRE(runUntil([&]() noexcept {
        const NetBotCrowdStatus& status = run.Status();
        return status.playing == 8 && status.stateFrames > 200 && status.probes > 16;
    }));
    CHECK(run.ThreadCount() == 2 && run.Status().travels == 0 && run.Status().errors == 0);
    run.Leave();
    REQUIRE(runUntil([&]() noexcept { return run.Stage() == NetBotRunStage::Done; }));
    REQUIRE(runUntil([&]() noexcept { return host.quit == 8; }));
    CHECK(!run.HasFailed() && run.Status().left == 8 && host.joined == 8);
}

} // namespace net_bot_socket_tests_file
} // namespace rocks::net::test
