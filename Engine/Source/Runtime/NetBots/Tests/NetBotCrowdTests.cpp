#include "../Private/NetBotGroup.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <NetBots/NetBotCrowd.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTestFixtures/NetSessionBed.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 봇 여럿의 접속 속도, Travel 뒤에 다시 붙기, 끝내기와 세기다(Docs/Design/GameNetworking 7.58절).
// 규칙은 가상 시각으로 스레드 없이 보고, 스레드를 잇는 것만 진짜 스레드로 본다.
namespace rocks::net::test {
namespace net_bot_crowd_tests_file {
namespace {

constexpr uint64 Second = 1'000'000'000;
constexpr uint32 TicksPerSecond = 60;
constexpr uint32 Forever = 3'600'000;

// 접속을 받아 바로 시작시키고, 들어온 순서대로 이름을 적는 서버다.
struct Host final : public NetSessionServerHandler {
    Result<void> ApproveJoin(NetSessionPlayer&, StringBuilderBase& reason) noexcept override {
        if (!isOpen) {
            ++refused;
            (void)reason.TryAppend("The world is not open");
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        return Result<void>::Success();
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        CHECK(names.TryAppendFormat("{},", player.Name()));
        CHECK(player.Request().buildId == buildId);
        CHECK(session->TryStartPlayer(player, false));
        ++joined;
    }

    void OnPlayerLeft(NetSessionPlayer& player) noexcept override {
        ++left;
        quit += player.Connection().CloseReason() == NetCloseReason::Quit ? 1 : 0;
    }

    NetFrameOutcome OnMessage(NetSessionPlayer&, Span<const uint8>) noexcept override {
        ++reports;
        return NetFrameOutcome::Accepted;
    }

    // stateFrames는 한 접속자에 한 번에 여러 패킷으로, sendsAlways는 모두에게 tick마다 하나씩이다.
    bool WriteFrames(NetSessionPlayer&, NetPacketWriter& packet, uint32) noexcept override {
        if (stateFrames != 0 || sendsAlways) {
            NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
            bits.WriteBits(0x5A, 8);
            const bool isWritten = packet.EndFrame();
            stateFrames -= isWritten && stateFrames != 0 ? 1 : 0;
        }

        return stateFrames != 0;
    }

    NetSessionServer* session = nullptr;
    StringBuilder<> names{NetAllocator()};
    uint32 joined = 0;
    uint32 left = 0;
    uint32 quit = 0;
    uint32 refused = 0;
    uint32 reports = 0;
    uint32 stateFrames = 0;
    bool isOpen = true;
    bool sendsAlways = false;
    StringView buildId;
};

struct Arena {
    explicit Arena(NetAuthProvider* check = nullptr) noexcept {
        NetSessionBedDesc desc;
        desc.server.auth = check != nullptr ? check : &auth;
        desc.server.worldName = "Arena";
        desc.server.contentHash.bytes[0] = 1;
        desc.server.limits.maxPlayers = 64;
        desc.server.limits.joinTimeoutMs = Forever;
        desc.server.limits.authTimeoutMs = Forever;
        desc.server.endpoint.connection.timeoutMs = Forever;
        desc.server.endpoint.handshake.halfOpenMs = Forever;
        REQUIRE(bed.TryInitialize(Move(desc), host));
        host.session = &bed.Server();
        crowd.socket.memoryNetwork = &bed.Network();
        crowd.levels = NetBotLevels::None;
        crowd.joinRate = 5;
        REQUIRE(crowd.namePrefix.TryAssign("Bot "));
    }

    NetBotTarget Target() noexcept {
        NetBotTarget target;
        target.address = bed.Server().Endpoint().LocalAddress();
        target.publicKey = bed.Server().Endpoint().PublicKey();
        target.contentHash.bytes[0] = 1;
        return target;
    }

    // crowd를 채운 뒤에 부른다.
    void Start(uint32 first = 0, uint32 stride = 1) noexcept {
        startNs = bed.Network().NowNs();
        auto made = UniquePtr<NetBotGroup>::TryMake(
            NetAllocator(),
            NetBotGroupDesc{.crowd = &crowd, .first = first, .stride = stride, .startNs = startNs});
        REQUIRE(made && made.Value()->TryInitialize());
        group = Move(made.Value());
        group->Retarget(Target());
    }

    // 서버의 tick 하나 동안 봇의 차례를 모두 돈다.
    void Step() noexcept {
        for (uint32 phase = 0; phase < NetBotPhases; ++phase) {
            group->Step({.tick = bed.Tick().value, .phase = phase}, bed.Network().NowNs());
        }

        if (isServerStopped) {
            bed.StallServer(1);
        } else {
            bed.Step();
        }
    }

    void RunTo(double seconds) noexcept {
        while (Seconds() < seconds) {
            Step();
        }
    }

    double Seconds() noexcept {
        return static_cast<double>(bed.Network().NowNs() - startNs) * 1e-9;
    }

    template <class Done>
    bool RunUntil(Done&& done, double seconds) noexcept {
        for (const double end = Seconds() + seconds; Seconds() < end && !done();) {
            Step();
        }

        return done();
    }

    // 붙은 봇을 모두 Travel로 내보내고 새 월드를 연다.
    void Travel(StringView world) noexcept {
        bed.Server().CloseAll(NetCloseReason::Travel);
        Step();
        REQUIRE(RunUntil([&]() noexcept { return bed.Server().SeatCount() == 0; }, 5.0));
        REQUIRE(bed.Server().TrySetWorld(world, {}));
    }

    NetAuthNone auth;
    Host host;
    NetSessionBed bed;
    NetBotCrowdDesc crowd;
    UniquePtr<NetBotGroup> group; // bed의 망보다 먼저 없어진다
    uint64 startNs = 0;
    bool isServerStopped = false;
};

} // namespace

// 차례는 간격을 여덟로 고르게 나누고, 초마다 정확히 맞는다.
TEST(NetBotPacer_SpreadsTurnsEvenly) {
    for (const uint32 rate : {1u, 7u, 30u, 60u, 1000u}) {
        NetBotPacer pacer(5 * Second, rate);
        uint64 last = pacer.NextNs();
        CHECK(last == 5 * Second);
        for (uint32 turn = 0; turn < 3 * rate * NetBotPhases; ++turn) {
            const uint64 next = pacer.NextNs();
            CHECK(next - last <= Second / (rate * NetBotPhases) + 1);
            last = next;
            const NetBotTurn taken = pacer.Take(next);
            CHECK(taken.tick == turn / NetBotPhases + 1 && taken.phase == turn % NetBotPhases);
            CHECK(taken.lateNs == 0 && !taken.isLate && taken.skippedTicks == 0);
        }

        CHECK(pacer.NextNs() == 8 * Second);
    }
}

// 절반 간격까지는 늦은 것이 아니고, 한 간격부터는 밀린 tick을 버린다.
TEST(NetBotPacer_DropsWholeTicksWhenItFallsBehind) {
    NetBotPacer pacer(Second, 10); // 간격 100 ms, 차례 12.5 ms
    constexpr uint64 Ms = 1'000'000;
    NetBotTurn turn = pacer.Take(Second + 50 * Ms);
    CHECK(turn.lateNs == 50 * Ms && !turn.isLate && turn.skippedTicks == 0);
    turn = pacer.Take(Second + 50 * Ms + 12'500'001);
    CHECK(turn.isLate && turn.skippedTicks == 0 && turn.tick == 1 && turn.phase == 1);
    // 자지 않고 이어 돌아 따라잡는다.
    CHECK(pacer.NextNs() == Second + 25 * Ms);

    // 셋째 조가 347 ms 늦었다. 세 tick을 버리고 47 ms 늦은 것으로 돈다.
    turn = pacer.Take(Second + 25 * Ms + 347 * Ms);
    CHECK(turn.tick == 4 && turn.phase == 2 && turn.skippedTicks == 3);
    CHECK(turn.lateNs == 347 * Ms && !turn.isLate);
    CHECK(pacer.NextNs() == Second + 300 * Ms + 37'500'000);
    turn = pacer.Take(Second + 300 * Ms + 37'500'000 + 160 * Ms);
    CHECK(turn.skippedTicks == 1 && turn.isLate && turn.phase == 3 && turn.tick == 5);
}

// 접속은 정한 속도로 하나씩 들어간다. 스레드가 나눠 맡으면 그만큼 벌어진다.
TEST(NetBotCrowd_JoinsAtTheGivenRate) {
    for (const uint32 stride : {1u, 2u}) {
        Arena arena;
        arena.crowd.count = 11;
        REQUIRE(arena.crowd.buildId.TryAssign("build 7"));
        arena.host.buildId = "build 7";
        arena.Start(stride - 1, stride);
        const uint32 total = stride == 1 ? 11 : 5; // 2, 4, 6, 8, 10번
        for (uint32 second = 0; second < 3; ++second) {
            // 200 ms마다 하나다. 둘째 무리는 200 ms부터 400 ms마다 하나다.
            arena.RunTo(second + 0.5);
            const uint32 started = stride == 1 ? second * 5 + 3 : (second * 5 + 3) / 2;
            const NetBotCrowdStatus status = arena.group->Status();
            CHECK(status.Count() == total);
            CHECK(status.joining + status.playing == (started < total ? started : total));
        }

        REQUIRE(
            arena.RunUntil([&]() noexcept { return arena.group->Status().playing == total; }, 2.0));
        CHECK(arena.host.names.View() ==
              (stride == 1 ? StringView("Bot 1,Bot 2,Bot 3,Bot 4,Bot 5,Bot 6,Bot 7,Bot 8,Bot 9,"
                                        "Bot 10,Bot 11,")
                           : StringView("Bot 2,Bot 4,Bot 6,Bot 8,Bot 10,")));
        const NetBotCrowdStatus status = arena.group->Status();
        CHECK(status.waiting == 0 && status.failed == 0 && status.returning == 0);
        CHECK(!status.IsOver());
    }
}

// 여러 봇이 밀려도 속도를 넘겨 몰아 쓰지 않는다.
TEST(NetBotCrowd_DoesNotBurstAfterAPause) {
    Arena arena;
    arena.crowd.count = 30;
    arena.Start();
    arena.RunTo(0.5);
    CHECK(arena.group->Status().waiting == 27);
    arena.bed.Run(3 * TicksPerSecond); // 봇의 스레드가 3초 멈췄다
    arena.Step();
    CHECK(arena.group->Status().waiting >= 26);
    // 3.5초부터 4.5초까지의 자리는 다섯이다. 처음에 정한 자리(200 ms의 배수)가 그대로 간다.
    arena.RunTo(4.5);
    CHECK(arena.group->Status().waiting == 21);
}

// 조금씩 늦게 깨는 스레드도 정한 속도를 지킨다. 이미 온 자리를 버리면 다음 자리까지 한 간격을 쉰다.
TEST(NetBotCrowd_SmallDelaysKeepTheRate) {
    Arena arena;
    arena.crowd.count = 400;
    arena.crowd.joinRate = 15;
    arena.Start(3, 8); // 자리는 200 ms, 733 ms, …
    const uint64 startNs = arena.bed.Network().NowNs();
    constexpr uint64 TurnNs = Second / TicksPerSecond / NetBotPhases;
    uint32 turn = 0;
    for (; turn * TurnNs < 20 * Second; ++turn) {
        const uint64 lateNs = turn * 7 % 11 * 300'000; // 3 ms까지
        arena.group->Step({.tick = turn / NetBotPhases + 1, .phase = turn % NetBotPhases},
                          startNs + turn * TurnNs + lateNs);
    }

    const NetBotCrowdStatus status = arena.group->Status();
    CHECK(status.joining == 38 && status.errors == 0); // 200 + 533.3 * 37 = 19,933 ms
}

// 차례보다 촘촘한 속도는 한 차례에 여럿으로 지킨다.
TEST(NetBotCrowd_JoinsSeveralInOneTurn) {
    Arena arena;
    arena.crowd.count = 40;
    arena.crowd.tickRate = 1; // 차례가 125 ms다
    arena.crowd.joinRate = 40;
    arena.Start();
    const uint64 startNs = arena.bed.Network().NowNs();
    for (uint32 turn = 0; turn < 8; ++turn) {
        arena.group->Step({.tick = 1, .phase = turn}, startNs + turn * 125'000'000ull);
        const NetBotCrowdStatus status = arena.group->Status();
        CHECK(status.joining == turn * 5 + 1); // 25 ms마다 하나다
    }
}

// 모두 붙어 쉬는 동안에도 스레드끼리 어긋난 자리를 지킨다.
TEST(NetBotCrowd_KeepsItsPlaceWhenIdle) {
    Arena arena;
    arena.crowd.count = 2;
    arena.Start(1, 2); // 봇 하나, 자리는 200 ms, 600 ms, …
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 1; }, 3.0));
    arena.RunTo(2.05);
    arena.Travel("Next");
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().joining == 1; }, 3.0));
    const double past = arena.Seconds() - 0.2;
    CHECK(past - static_cast<double>(static_cast<uint32>(past / 0.4)) * 0.4 < 0.04);
}

// Travel은 끊김이 아니다. 1초 뒤부터 같은 속도로 다시 붙고, 받은 것은 이어서 센다.
TEST(NetBotCrowd_ReturnsAfterTravel) {
    Arena arena;
    arena.crowd.count = 5;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 5; }, 3.0));
    arena.host.stateFrames = 20;
    arena.RunTo(arena.Seconds() + 0.5);
    CHECK(arena.group->Status().stateFrames == 20);

    for (uint32 round = 1; round <= 2; ++round) {
        arena.Travel("Next");
        const double leftAt = arena.Seconds();
        NetBotCrowdStatus status = arena.group->Status();
        CHECK(status.travels == 5 * round && status.returning == 5 && status.waiting == 5);
        CHECK(status.failed == 0 && status.stateFrames == 20 && !status.IsOver());
        arena.RunTo(leftAt + 0.8);
        CHECK(arena.group->Status().waiting == 5);
        // 1초 뒤에 첫째가, 그 뒤로 200 ms마다 하나가 붙는다.
        arena.RunTo(leftAt + 1.5);
        CHECK(arena.group->Status().waiting >= 2 && arena.group->Status().waiting <= 3);
        REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 5; }, 3.0));
        status = arena.group->Status();
        CHECK(status.returning == 0 && status.failed == 0);
        CHECK(arena.host.joined == 5 * (round + 1));
    }
}

// 먼저 끊긴 봇이 먼저 돌아온다. 번호의 차례가 아니다.
TEST(NetBotCrowd_ReturnsInTheOrderTheyLeft) {
    Arena arena;
    arena.crowd.count = 3;
    arena.crowd.joinRate = 2;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 3; }, 3.0));
    arena.host.names.Clear();
    for (const StringView name : {"Bot 3", "Bot 1", "Bot 2"}) {
        arena.bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
            if (player.Name() == name) {
                player.Connection().Close(NetCloseReason::Travel);
            }
        });
        arena.RunTo(arena.Seconds() + 0.1);
    }

    REQUIRE(arena.RunUntil([&]() noexcept { return arena.host.joined == 6; }, 5.0));
    CHECK(arena.host.names.View() == StringView("Bot 3,Bot 1,Bot 2,"));
}

// 연결의 설정이 봇까지 간다. 서버가 답하지 않으면 그 시한에 끊긴다.
TEST(NetBotCrowd_KeepsTheConnectionSettings) {
    Arena arena;
    arena.crowd.count = 1;
    arena.crowd.connection.timeoutMs = 2'000;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 1; }, 3.0));
    arena.isServerStopped = true;
    const double stoppedAt = arena.Seconds();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().failed == 1; }, 9.0));
    CHECK(arena.Seconds() - stoppedAt > 1.8 && arena.Seconds() - stoppedAt < 2.5);
    CHECK(arena.group->Status().reasons[static_cast<uint32>(NetCloseReason::Timeout)] == 1);
}

// 월드를 아직 열지 않은 서버는 거절한다. 열릴 때까지 1초마다 다시 해 본다.
TEST(NetBotCrowd_RetriesUntilTheWorldOpens) {
    Arena arena;
    arena.crowd.count = 3;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 3; }, 3.0));
    arena.host.isOpen = false;
    arena.Travel("Slow");
    arena.RunTo(arena.Seconds() + 30.0);
    const NetBotCrowdStatus status = arena.group->Status();
    CHECK(status.returning == 3 && status.failed == 0 && status.travels == 3);
    // 봇마다 1초 남짓에 한 번이다.
    CHECK(arena.host.refused >= 3 * 20 && arena.host.refused <= 3 * 30);
    arena.host.isOpen = true;
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 3; }, 3.0));

    // 다시 붙은 뒤에 거절되는 것은 끊긴 것이다. 앞의 Travel이 이어지지 않는다.
    arena.bed.Server().CloseAll(NetCloseReason::Rejected);
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().failed == 3; }, 3.0));
    CHECK(arena.group->Status().reasons[static_cast<uint32>(NetCloseReason::Rejected)] == 3);
}

// 끝내 열리지 않거나 답이 없으면 60초에 그만둔다.
TEST(NetBotCrowd_GivesUpReturningAfterAMinute) {
    for (const bool isStopped : {false, true}) {
        Arena arena;
        arena.crowd.count = 2;
        arena.crowd.connection.handshakeTimeoutMs = 4'000;
        arena.Start();
        REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 3.0));
        arena.Travel("Never");
        arena.host.isOpen = false;
        arena.isServerStopped = isStopped;
        const double leftAt = arena.Seconds();
        arena.RunTo(leftAt + 60.0);
        CHECK(arena.group->Status().returning == 2 && arena.group->Status().failed == 0);
        REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().IsOver(); }, 9.0));
        const NetBotCrowdStatus status = arena.group->Status();
        const NetCloseReason reason =
            isStopped ? NetCloseReason::Timeout : NetCloseReason::Rejected;
        CHECK(status.failed == 2 && status.reasons[static_cast<uint32>(reason)] == 2);
        CHECK(status.returning == 0 && status.errors == 0);
        const uint32 refused = arena.host.refused;
        arena.RunTo(arena.Seconds() + 5.0);
        CHECK(arena.host.refused == refused);
    }
}

// 서버와 한 프로세스에 있는 무리는 맵을 오래 열어도 기다린다. 처음 붙는 봇도 그렇다.
TEST(NetBotCrowd_KeepsTryingUntilTheServerAnswers) {
    for (const bool isStopped : {false, true}) {
        Arena arena;
        arena.crowd.count = 3;
        arena.crowd.keepsTrying = true;
        arena.crowd.connection.handshakeTimeoutMs = 4'000;
        arena.host.isOpen = false;
        arena.isServerStopped = isStopped;
        arena.Start();
        arena.RunTo(90.0);
        NetBotCrowdStatus status = arena.group->Status();
        CHECK(status.failed == 0 && status.neverPlayed == 3 && status.returning == 0);
        CHECK(status.retries >= 3 * 10);
        arena.host.isOpen = true;
        arena.isServerStopped = false;
        REQUIRE(
            arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 3; }, 10.0));

        // Travel 뒤에도 1분이 지났다고 그만두지 않는다.
        arena.Travel("Slow");
        arena.host.isOpen = false;
        arena.isServerStopped = isStopped;
        arena.RunTo(arena.Seconds() + 90.0);
        status = arena.group->Status();
        CHECK(status.failed == 0 && status.returning == 3);
        arena.host.isOpen = true;
        arena.isServerStopped = false;
        REQUIRE(
            arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 3; }, 10.0));

        // 들어온 뒤에 끊긴 것은 다시 붙지 않는다.
        arena.bed.Server().CloseAll(NetCloseReason::Rejected);
        REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().failed == 3; }, 3.0));
    }
}

// 봇이 많아 차례가 드물어도 세 번은 해 본다.
TEST(NetBotCrowd_TriesThriceEvenWhenTurnsAreRare) {
    Arena arena;
    arena.crowd.count = 2;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 3.0));
    arena.host.isOpen = false;
    arena.Travel("Never");
    for (uint32 attempt = 1; attempt <= 3; ++attempt) {
        REQUIRE(arena.RunUntil([&]() noexcept { return arena.host.refused >= 2 * attempt; }, 3.0));
        arena.RunTo(arena.Seconds() + 0.2);
        CHECK(arena.group->Status().failed == (attempt == 3 ? 2u : 0u));
        arena.bed.Run(61 * TicksPerSecond); // 다음 차례가 1분 뒤에 온다
    }
}

// 붙었지만 새 월드의 명단이 오지 않으면 60초 뒤에 끊긴 것으로 센다.
TEST(NetBotCrowd_GivesUpWithoutTheNewLevels) {
    Arena arena;
    arena.crowd.count = 2;
    arena.crowd.levels = NetBotLevels::Persistent;
    arena.Start();
    arena.RunTo(70.0);
    // 처음 접속은 시한이 없다. 기다리는 것이 보인다.
    CHECK(arena.group->Status().joining == 2 && arena.group->Status().waitingForLevels == 2);
    auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    REQUIRE(made);
    made.Value()->worldNumber = arena.bed.Server().WorldNumber();
    made.Value()->isComplete = true;
    arena.group->FollowLevels(made.Value());
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 3.0));
    CHECK(arena.group->Status().waitingForLevels == 0);

    arena.Travel("Next");
    const double leftAt = arena.Seconds();
    arena.RunTo(leftAt + 60.0);
    CHECK(arena.group->Status().returning == 2 && arena.group->Status().waitingForLevels == 2);
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().failed == 2; }, 4.0));
    CHECK(arena.group->Status().reasons[static_cast<uint32>(NetCloseReason::StartTimeout)] == 2);
}

// 시작하지 못한 봇은 Travel을 겪어도 시작한 것이 아니다.
TEST(NetBotCrowd_CountsWhoNeverPlayed) {
    Arena arena;
    arena.crowd.count = 2;
    arena.crowd.levels = NetBotLevels::Persistent;
    arena.Start();
    CHECK(arena.group->Status().neverPlayed == 2);
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().waitingForLevels == 2; },
                           3.0));
    arena.Travel("Next");
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().returning == 2; }, 1.0));
    CHECK(arena.group->Status().neverPlayed == 2 && arena.group->Status().playingNs == 0);
    arena.crowd.levels = NetBotLevels::None;
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 5.0));
    CHECK(arena.group->Status().neverPlayed == 0);
    const uint64 countedNs = arena.group->Status().playingNs;
    arena.RunTo(arena.Seconds() + 10.0);
    const double grownSeconds =
        static_cast<double>(arena.group->Status().playingNs - countedNs) * 1e-9;
    CHECK(grownSeconds > 19.8 && grownSeconds < 20.2); // 둘이 10초씩
    arena.Travel("Again");
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().returning == 2; }, 1.0));
    CHECK(arena.group->Status().neverPlayed == 0);
}

// 다시 붙는 중에 월드가 또 바뀌면 시한도 새로 간다.
TEST(NetBotCrowd_SecondTravelStartsTheLimitAgain) {
    Arena arena;
    arena.crowd.count = 1;
    arena.crowd.levels = NetBotLevels::Persistent;
    arena.Start();
    auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    REQUIRE(made);
    made.Value()->worldNumber = arena.bed.Server().WorldNumber();
    made.Value()->isComplete = true;
    arena.group->FollowLevels(made.Value());
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 1; }, 3.0));
    for (uint32 travel = 1; travel <= 3; ++travel) {
        arena.Travel("Next");
        REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().travels == travel; },
                               1.0));
        arena.RunTo(arena.Seconds() + 50.0);
        CHECK(arena.group->Status().waitingForLevels == 1 && arena.group->Status().failed == 0);
    }

    // 세 번째 월드에서 거절되기 시작해도, 앞의 것이 아니라 이번 Travel부터 60초다.
    arena.host.isOpen = false;
    arena.Travel("Closed");
    arena.RunTo(arena.Seconds() + 50.0);
    CHECK(arena.group->Status().failed == 0 && arena.group->Status().returning == 1);
}

// 새 목적지는 그 뒤에 붙는 봇이 쓴다.
TEST(NetBotCrowd_RetargetsReturningBots) {
    Arena arena;
    arena.crowd.count = 2;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 3.0));
    arena.Travel("Patched");
    NetBotTarget target = arena.Target();
    target.contentHash.bytes[0] = 2;
    arena.group->Retarget(target);
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().failed == 2; }, 5.0));
    CHECK(arena.group->Status().reasons[static_cast<uint32>(NetCloseReason::ContentMismatch)] == 2);
}

// Travel 밖의 까닭으로 끝난 봇은 다시 붙지 않는다.
TEST(NetBotCrowd_CountsWhyBotsFailed) {
    Arena arena;
    arena.crowd.count = 4;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 3.0));
    arena.host.isOpen = false; // 뒤의 둘은 처음부터 거절된다
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().failed == 2; }, 3.0));
    CHECK(arena.host.refused == 2);

    bool isFirst = true;
    arena.bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
        if (isFirst) {
            player.Connection().Close(NetCloseReason::Kicked);
        } else {
            CHECK(arena.bed.Network().BreakSocket(player.Connection().RemoteAddress()));
        }

        isFirst = false;
    });
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().IsOver(); }, 3.0));
    arena.RunTo(arena.Seconds() + 3.0);
    const NetBotCrowdStatus status = arena.group->Status();
    CHECK(status.failed == 4 && status.errors == 1 && status.lastError == ErrorCode::IoError);
    CHECK(status.reasons[static_cast<uint32>(NetCloseReason::Rejected)] == 2);
    CHECK(status.reasons[static_cast<uint32>(NetCloseReason::Kicked)] == 1);
    CHECK(status.returning == 0 && status.travels == 0 && arena.host.refused == 2);
}

// 붙은 봇은 알리고 나가고, 기다리던 봇은 붙지 않는다.
TEST(NetBotCrowd_LeavesTogether) {
    Arena arena;
    arena.crowd.count = 10;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 4; }, 3.0));
    arena.group->Leave();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().IsOver(); }, 2.0));
    const NetBotCrowdStatus status = arena.group->Status();
    CHECK(status.left == 10 && status.failed == 0);
    arena.RunTo(arena.Seconds() + 2.0);
    CHECK(arena.host.joined == arena.host.left && arena.host.quit == arena.host.left);
    CHECK(arena.bed.Server().SeatCount() == 0);

    // 다시 붙으려던 봇도 그만둔다.
    Arena other;
    other.crowd.count = 2;
    other.Start();
    REQUIRE(other.RunUntil([&]() noexcept { return other.group->Status().playing == 2; }, 3.0));
    other.Travel("Next");
    other.group->Leave();
    other.group->Leave();
    CHECK(other.group->Status().IsOver() && other.group->Status().left == 2);
    CHECK(other.group->Status().returning == 0);
}

// 나가는 동안 소켓이 죽어도 나간 것이다. 잃은 봇으로 세지 않는다.
TEST(NetBotCrowd_LeavesThroughABrokenSocket) {
    Arena arena;
    arena.crowd.count = 2;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 3.0));
    arena.bed.Server().ForEachPlayer([&](NetSessionPlayer& player) noexcept {
        CHECK(arena.bed.Network().BreakSocket(player.Connection().RemoteAddress()));
    });
    arena.group->Leave();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().IsOver(); }, 3.0));
    const NetBotCrowdStatus status = arena.group->Status();
    CHECK(status.left == 2 && status.failed == 0 && status.errors == 0);
}

// 명단은 이미 붙은 봇과 뒤에 붙는 봇이 모두 받는다.
TEST(NetBotCrowd_GivesLevelsToEveryBot) {
    Arena arena;
    arena.crowd.count = 4;
    arena.crowd.levels = NetBotLevels::Persistent;
    arena.Start();
    arena.RunTo(0.3); // 둘이 붙어 명단을 기다린다
    CHECK(arena.group->Status().joining == 2 && arena.host.joined == 0);
    auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    REQUIRE(made);
    made.Value()->worldNumber = arena.bed.Server().WorldNumber();
    made.Value()->isComplete = true;
    for (uint64 key = 1; key <= 3; ++key) {
        NetLevelRosterItem item;
        item.key = Guid{0x4c56, key};
        item.isPersistent = key == 1;
        REQUIRE(made.Value()->levels.TryPushBack(Move(item)));
    }

    arena.group->FollowLevels(made.Value());
    // 온전하지 않은 것은 흘려버린다. 뒤에 붙는 봇도 앞의 것을 받는다.
    auto half = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
    REQUIRE(half);
    half.Value()->worldNumber = arena.bed.Server().WorldNumber();
    arena.group->FollowLevels(half.Value());
    arena.group->FollowLevels({});
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 4; }, 3.0));
    arena.RunTo(arena.Seconds() + 0.5);
    const NetBotCrowdStatus status = arena.group->Status();
    CHECK(status.loadedLevels == 4 && status.skippedLevels == 8);
    CHECK(arena.host.reports == 4 * 2); // 레벨 하나와 끝
}

// 늦은 차례와 건너뛴 차례는 그때 돌던 봇의 수만큼 센다. 봇이 없는 차례는 세지 않는다.
TEST(NetBotCrowd_CountsLateTurns) {
    Arena arena;
    arena.crowd.count = 9; // 0번 조에 둘, 나머지에 하나씩이다
    arena.crowd.joinRate = 1'000;
    arena.Start();
    arena.group->Step({.tick = 1, .phase = 0, .lateNs = 9 * Second, .isLate = true},
                      arena.bed.Network().NowNs());
    CHECK(arena.group->Status().steps == 0 && arena.group->Status().longestLateMs == 0.0);
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 9; }, 3.0));
    const NetBotCrowdStatus before = arena.group->Status();
    CHECK(before.steps != 0 && before.lateSteps == 0 && before.stalledSteps == 0);

    const uint64 nowNs = arena.bed.Network().NowNs();
    arena.group->Step({.tick = 500, .phase = 0, .lateNs = 9'000'000, .isLate = true}, nowNs);
    NetBotCrowdStatus status = arena.group->Status();
    CHECK(status.steps == before.steps + 2 && status.lateSteps == 2);
    CHECK(status.longestLateMs == 9.0);
    arena.group->Step({.tick = 504, .phase = 1, .lateNs = 51'000'000, .skippedTicks = 3}, nowNs);
    status = arena.group->Status();
    CHECK(status.steps == before.steps + 2 + 27 + 1 && status.lateSteps == 2 + 27);
    CHECK(status.longestLateMs == 51.0 && status.stalledSteps == 0);

    // 크게 늦은 차례에는 건너뛴 것도 든다.
    arena.group->Step({.tick = 505, .phase = 0, .lateNs = NetBotStallNs, .isLate = true}, nowNs);
    CHECK(arena.group->Status().stalledSteps == 0);
    arena.group->Step(
        {.tick = 512, .phase = 0, .lateNs = NetBotStallNs + 1, .isLate = true, .skippedTicks = 2},
        nowNs);
    CHECK(arena.group->Status().stalledSteps == 2 + 18);
}

// 상태가 쏟아지는 동안에도 왕복 시간과 보낸 것의 손실을 잰다. 봇이 스스로 보내는 것은 ACK뿐이라
// probe가 없으면 접속할 때의 값에 머문다.
TEST(NetBotCrowd_SamplesTheLine) {
#if ROCKS_WITH_NET_SIMULATION
    for (const bool isLossy : {false, true}) {
        Arena arena;
        arena.crowd.count = 2;
        arena.crowd.joinRate = 1'000;
        arena.crowd.seed = rocks::test::CurrentSeed();
        arena.crowd.conditions.delayMs = isLossy ? 50.0F : 0.0F;
        arena.crowd.conditions.lossPercent = isLossy ? 20.0F : 0.0F;
        arena.host.sendsAlways = true;
        arena.Start();
        REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 9.0));
        // 손실이 있으면 둘이 시작하는 때가 몇 초 어긋날 수 있다.
        const uint64 early = arena.group->Status().rttMs.Count();
        CHECK(isLossy || early == 0);
        arena.RunTo(arena.Seconds() + 60.5);
        const NetBotCrowdStatus status = arena.group->Status();
        CHECK(status.rttMs.Count() >= early + 119 && status.rttMs.Count() <= early + 121);
        CHECK(status.stateFrames > 2 * 45 * TicksPerSecond);
        // 봇마다 초당 열이다.
        CHECK(status.probes > 1'000 && status.probes < 1'250);
        const double lossPercent =
            100.0 * static_cast<double>(status.lostProbes) / static_cast<double>(status.probes);
        CHECK(isLossy ? lossPercent > 12.0 && lossPercent < 28.0 : status.lostProbes == 0);
        CHECK(isLossy ? status.rttMs.Quantile(0.5) > 90.0 : status.rttMs.maximum < 60.0);
    }

    // 회선이 나빠지면 값이 따라온다.
    Arena arena;
    arena.crowd.count = 1;
    arena.host.sendsAlways = true;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 1; }, 3.0));
    arena.RunTo(arena.Seconds() + 3.0);
    CHECK(arena.group->Status().rttMs.maximum < 60.0);
    NetSimulationConditions slow;
    slow.delayMs = 100.0F;
    arena.bed.Server().Endpoint().Simulator()->SetConditions(slow);
    arena.RunTo(arena.Seconds() + 5.0);
    CHECK(arena.group->Status().rttMs.maximum > 150.0);
#endif
}

// 봇마다, 다시 붙을 때마다 난수가 다르다.
TEST(NetBotCrowd_SeedsDiffer) {
    NetBotCrowdDesc crowd;
    crowd.count = 3;
    crowd.seed = 7;
    Array<uint64> seeds(NetAllocator());
    for (uint32 attempt = 0; attempt < 3; ++attempt) {
        for (uint32 number = 0; number < 3; ++number) {
            const uint64 seed = NetBotGroup::SeedOf(crowd, number, attempt);
            for (const uint64 other : seeds) {
                CHECK(other != seed);
            }

            REQUIRE(seeds.TryPushBack(seed));
        }
    }

    CHECK(seeds[0] == 7);
}

// 비밀번호의 키 하나를 모두가 쓴다.
TEST(NetBotCrowd_SharesThePassword) {
    auto keyId = crypto::TryNewKeyId();
    REQUIRE(keyId);
    auto serverSecret = NetSharedSecret::TryDerive("open sesame", keyId.Value());
    auto botSecret = NetSharedSecret::TryDerive("open sesame", keyId.Value());
    REQUIRE(serverSecret && botSecret);
    NetAuthSharedSecret check(Move(serverSecret.Value()));
    Arena arena(&check);
    arena.crowd.count = 3;
    arena.Start();
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().failed == 1; }, 1.0));
    CHECK(arena.group->Status().reasons[static_cast<uint32>(NetCloseReason::AuthFailed)] >= 1);

    Arena open(&check);
    open.crowd.count = 3;
    open.Start();
    NetBotTarget target = open.Target();
    auto shared = SharedPtr<NetSharedSecret>::TryMake(NetAllocator(), Move(botSecret.Value()));
    REQUIRE(shared);
    target.secret = shared.Value();
    open.group->Retarget(target);
    REQUIRE(open.RunUntil([&]() noexcept { return open.group->Status().playing == 3; }, 3.0));
}

// 봇마다 자기 토큰을 낸다.
TEST(NetBotCrowd_GivesEachBotItsToken) {
    struct TokenCheck final : public NetAuthProvider {
        void BeginVerify(uint64 request, Span<const uint8> token, const NetAuthContext&,
                         NetAuthSink& sink) noexcept override {
            seen |= token.Size() == 1 ? 1u << token[0] : 0x8000'0000;
            sink.OnVerified(request, Result<NetAuthResult>::Success({}));
        }

        uint32 seen = 0;
    };

    TokenCheck check;
    Arena arena(&check);
    arena.crowd.count = 4;
    for (uint8 value = 1; value <= 4; ++value) {
        Array<uint8> token(NetAllocator());
        REQUIRE(token.TryPushBack(value) && arena.crowd.tokens.TryPushBack(Move(token)));
    }

    arena.Start(1, 2); // 둘째와 넷째
    REQUIRE(arena.RunUntil([&]() noexcept { return arena.group->Status().playing == 2; }, 3.0));
    CHECK(check.seen == (1u << 2 | 1u << 4));
}

// 시작하지 못할 값은 스레드를 만들기 앞에서 걸린다.
TEST(NetBotCrowd_RefusesBadSettings) {
    Arena arena;
    const auto start = [&](auto&& change) noexcept {
        NetBotCrowdDesc desc;
        desc.socket = arena.crowd.socket;
        NetBotTarget target = arena.Target();
        change(desc, target);
        NetBotCrowd crowd;
        auto started = crowd.TryStart(Move(desc), target);
        CHECK(crowd.ThreadCount() == (started ? 1u : 0u));
        return started ? ErrorCode::None : started.Error();
    };
    using Desc = NetBotCrowdDesc;
    using To = NetBotTarget;
    CHECK(start([](Desc&, To&) noexcept {}) == ErrorCode::None);
    constexpr ErrorCode Bad = ErrorCode::InvalidArgument;
    CHECK(start([](Desc& desc, To&) noexcept { desc.count = 0; }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { desc.count = NetBotMaxCount + 1; }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { desc.tickRate = 0; }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { desc.tickRate = 1'001; }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { desc.joinRate = 0; }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { desc.joinRate = 1'001; }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { desc.threads = NetBotMaxThreads + 1; }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { CHECK(desc.namePrefix.TryAssign("a\nb")); }) == Bad);
    CHECK(start([](Desc& desc, To&) noexcept { CHECK(desc.buildId.TryAssign("a\nb")); }) == Bad);
    const auto addToken = [](Desc& desc) noexcept {
        CHECK(desc.tokens.TryPushBack(Array<uint8>(NetAllocator())));
    };
    CHECK(start([&](Desc& desc, To&) noexcept { addToken(desc); }) == ErrorCode::None);
    CHECK(start([&](Desc& desc, To&) noexcept {
              desc.count = 2;
              addToken(desc);
          }) == Bad);
    CHECK(start([&](Desc& desc, To& target) noexcept {
              addToken(desc);
              auto secret = SharedPtr<NetSharedSecret>::TryMake(NetAllocator());
              CHECK(secret);
              target.secret = secret.Value();
          }) == Bad);
}

// 진짜 스레드로 붙고, 명단과 새 목적지를 받고, 나간다. 시한에 걸리지 않게 시한은 모두 길다.
TEST(NetBotCrowd_RunsOnItsThreads) {
    Arena arena;
    NetBotCrowdDesc desc;
    desc.count = 24;
    desc.threads = 3;
    desc.joinRate = 1'000;
    desc.socket = arena.crowd.socket;
    desc.connection.handshakeTimeoutMs = Forever;
    desc.connection.timeoutMs = Forever;
    desc.levels = NetBotLevels::All;
    REQUIRE(desc.namePrefix.TryAssign("Bot "));
    NetBotCrowd crowd;
    CHECK(crowd.Status().Count() == 0);
    crowd.Leave(); // 시작하기 전에는 아무 일도 없다
    REQUIRE(crowd.TryStart(Move(desc), arena.Target()));
    CHECK(crowd.ThreadCount() == 3 && crowd.Status().Count() == 24);
    CHECK(crowd.TryStart({}, arena.Target()).Error() == ErrorCode::AlreadyExists);

    const auto runUntil = [&](auto&& done) noexcept {
        for (uint32 tick = 0; tick < 30'000 && !done(crowd.Status()); ++tick) {
            arena.bed.Step();
            platform::SleepFor(1);
        }

        return done(crowd.Status());
    };
    const auto give = [&]() noexcept {
        auto made = SharedPtr<NetLevelRoster>::TryMake(NetAllocator());
        REQUIRE(made);
        made.Value()->worldNumber = arena.bed.Server().WorldNumber();
        made.Value()->isComplete = true;
        crowd.FollowLevels(made.Value());
    };
    give();
    const auto isPlaying = [](const NetBotCrowdStatus& status) noexcept {
        return status.playing == 24;
    };
    REQUIRE(runUntil(isPlaying));
    CHECK(crowd.Status().failed == 0 && arena.host.joined == 24);

    arena.bed.Server().CloseAll(NetCloseReason::Travel);
    REQUIRE(runUntil([&](const NetBotCrowdStatus& status) noexcept {
        return status.travels == 24 && arena.bed.Server().SeatCount() == 0;
    }));
    REQUIRE(arena.bed.Server().TrySetWorld("Next", {}));
    crowd.Retarget(arena.Target());
    give();
    REQUIRE(runUntil(isPlaying));
    CHECK(crowd.Status().returning == 0 && crowd.Status().failed == 0);

    crowd.Leave();
    REQUIRE(runUntil([](const NetBotCrowdStatus& status) noexcept { return status.IsOver(); }));
    crowd.Stop();
    crowd.Stop();
    const NetBotCrowdStatus status = crowd.Status();
    CHECK(status.left == 24 && status.failed == 0 && status.steps != 0);
}

// 붙어 있는 채로 끝내도 멈추지 않는다. 마지막 상태는 남는다.
TEST(NetBotCrowd_StopsInTheMiddle) {
    for (uint32 round = 0; round < 8; ++round) {
        Arena arena;
        NetBotCrowdDesc desc;
        desc.count = 8;
        desc.threads = 4;
        desc.joinRate = 1'000;
        desc.socket = arena.crowd.socket;
        NetBotCrowd crowd;
        REQUIRE(crowd.TryStart(Move(desc), arena.Target()));
        for (uint32 tick = 0; tick < round; ++tick) {
            arena.bed.Step();
            platform::SleepFor(1);
        }

        if (round % 2 == 0) {
            crowd.Stop();
            CHECK(crowd.Status().Count() == 8);
        }
    }
}

// 상태는 100 ms마다 나오지만 끝낸 뒤에는 마지막 것이 보인다.
TEST(NetBotCrowd_PublishesItsLastStatus) {
    Arena arena;
    NetBotCrowdDesc desc;
    desc.count = 8;
    desc.threads = 1;
    desc.joinRate = 1'000;
    desc.socket = arena.crowd.socket;
    desc.connection.handshakeTimeoutMs = Forever;
    desc.connection.timeoutMs = Forever;
    NetBotCrowd crowd;
    REQUIRE(crowd.TryStart(Move(desc), arena.Target()));
    for (uint32 tick = 0; tick < 30'000 && arena.host.joined != 8; ++tick) {
        arena.bed.Step();
        platform::SleepFor(1);
    }

    REQUIRE(arena.host.joined == 8);
    crowd.Stop();
    // 서버가 여덟을 받아들였으면 봇마다 적어도 두 번은 차례가 왔다.
    CHECK(crowd.Status().steps >= 16 && crowd.Status().waiting == 0);
}

// 스레드의 수를 주지 않으면 봇의 수로 정한다.
TEST(NetBotCrowd_PicksItsThreads) {
    const struct {
        uint32 count;
        uint32 threads;
        uint32 expected;
    } cases[] = {{1, 0, 1},
                 {NetBotsPerThread, 0, 1},
                 {NetBotsPerThread + 1, 0, 2},
                 {NetBotsPerThread * NetBotMaxThreads + 1, 0, NetBotMaxThreads},
                 {2, 5, 2}};
    for (const auto& item : cases) {
        Arena arena;
        NetBotCrowdDesc desc;
        desc.count = item.count;
        desc.threads = item.threads;
        desc.joinRate = 1;
        desc.socket = arena.crowd.socket;
        NetBotCrowd crowd;
        REQUIRE(crowd.TryStart(Move(desc), arena.Target()));
        CHECK(crowd.ThreadCount() == item.expected && crowd.Status().Count() == item.count);
    }
}

// 스레드마다의 것을 더하면 어느 칸도 빠지지 않는다.
TEST(NetBotCrowd_AddsUpEveryThread) {
    NetBotCrowdStatus sum;
    for (const uint32 part : {1u, 2u}) {
        NetBotCrowdStatus status;
        uint32 next = 10;
        for (uint32* const count : {&status.waiting, &status.joining, &status.playing, &status.left,
                                    &status.failed, &status.returning, &status.neverPlayed,
                                    &status.waitingForLevels, &status.reasons[2], &status.errors}) {
            *count = part * next++;
        }

        for (uint64* const count :
             {&status.travels, &status.retries, &status.playingNs, &status.receivedBytes,
              &status.stateFrames, &status.rpcFrames, &status.probes, &status.lostProbes,
              &status.loadedLevels, &status.skippedLevels, &status.steps, &status.lateSteps,
              &status.stalledSteps}) {
            *count = part * next++;
        }

        status.lastError = part == 1 ? ErrorCode::IoError : ErrorCode::None;
        status.longestLateMs = part == 1 ? 7.0 : 3.0;
        status.stateGapMs.Record(part * 10.0);
        status.rttMs.Record(part * 20.0);
        sum.Merge(status);
    }

    uint32 next = 10;
    for (const uint64 count : {uint64{sum.waiting},
                               uint64{sum.joining},
                               uint64{sum.playing},
                               uint64{sum.left},
                               uint64{sum.failed},
                               uint64{sum.returning},
                               uint64{sum.neverPlayed},
                               uint64{sum.waitingForLevels},
                               uint64{sum.reasons[2]},
                               uint64{sum.errors},
                               sum.travels,
                               sum.retries,
                               sum.playingNs,
                               sum.receivedBytes,
                               sum.stateFrames,
                               sum.rpcFrames,
                               sum.probes,
                               sum.lostProbes,
                               sum.loadedLevels,
                               sum.skippedLevels,
                               sum.steps,
                               sum.lateSteps,
                               sum.stalledSteps}) {
        CHECK(count == 3 * uint64{next++});
    }

    CHECK(sum.lastError == ErrorCode::IoError && sum.longestLateMs == 7.0);
    CHECK(sum.stateGapMs.Count() == 2 && sum.stateGapMs.maximum == 20.0);
    CHECK(sum.rttMs.Count() == 2 && sum.rttMs.maximum == 40.0);
}

// 무리의 어느 자리에서 메모리가 모자라도 만든 것을 모두 치우고, 다시 시작할 수 있다.
TEST(NetBotCrowd_StartSurvivesAllocationFailure) {
    bool isDone = false;
    for (uint64 attempt = 1; attempt < 100 && !isDone; ++attempt) {
        Arena arena;
        rocks::test::NFailAllocator allocator(NetAllocator());
        NetBotCrowd crowd;
        const auto describe = [&]() noexcept {
            NetBotCrowdDesc desc;
            desc.count = 4;
            desc.threads = 2;
            desc.socket = arena.crowd.socket;
            return desc;
        };
        {
            const ScopedNetAllocatorOverride scope(allocator);
            allocator.FailOnAttempt(attempt);
            auto started = crowd.TryStart(describe(), arena.Target());
            isDone = allocator.Attempts() < attempt;
            allocator.DisableFailure();
            CHECK(started.IsOk() == isDone);
            CHECK(started || started.Error() == ErrorCode::OutOfMemory);
        }

        CHECK(crowd.ThreadCount() == (isDone ? 2u : 0u));
        CHECK(crowd.Status().Count() == (isDone ? 4u : 0u));
        if (!isDone) {
            REQUIRE(crowd.TryStart(describe(), arena.Target()));
        }

        crowd.Stop();
        CHECK(crowd.Status().Count() == 4);
    }

    CHECK(isDone);
}

// 할당이 어디에서 실패해도 시작하지 못할 뿐이다. 봇 하나가 못 붙은 것은 센다.
TEST(NetBotCrowd_SurvivesAllocationFailure) {
    bool isDone = false;
    for (uint64 attempt = 1; attempt < 400 && !isDone; ++attempt) {
        Arena arena;
        arena.crowd.count = 2;
        arena.crowd.joinRate = 1'000;
        rocks::test::NFailAllocator allocator(NetAllocator());
        {
            const ScopedNetAllocatorOverride scope(allocator);
            allocator.FailOnAttempt(attempt);
            auto group = UniquePtr<NetBotGroup>::TryMake(
                NetAllocator(),
                NetBotGroupDesc{.crowd = &arena.crowd, .startNs = arena.bed.Network().NowNs()});
            if (!group || !group.Value()->TryInitialize()) {
                continue;
            }

            group.Value()->Retarget(arena.Target());
            for (uint32 phase = 0; phase < 2; ++phase) {
                group.Value()->Step({.tick = 1, .phase = phase},
                                    arena.bed.Network().NowNs() + phase * 1'000'000);
            }

            const NetBotCrowdStatus status = group.Value()->Status();
            isDone = allocator.Attempts() < attempt;
            CHECK(status.Count() == 2 && status.errors == status.failed);
            CHECK(status.failed == 0 || status.lastError == ErrorCode::OutOfMemory);
            CHECK(!isDone || status.joining == 2);
        }
    }

    CHECK(isDone);
}

} // namespace net_bot_crowd_tests_file
} // namespace rocks::net::test
