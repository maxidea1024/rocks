#include "NetGameRpcTestSupport.h"

#include <Core/Assert.h>
#include <NetGame/NetGameStats.h>
#include <World/WorldSettingsValues.h>

// 서버와 클라이언트의 tick을 맞추는 것이 두 엔진에서 이어져 도는지다(Docs/Design/GameNetworking
// 9.16–9.18절). 계산은 NetPrediction의 시험이 본다.

namespace rocks::net::test::net_host_ticks_tests_file {

using namespace net_game_rpc;

namespace {

GameClock& ClockOf(Games& games) noexcept {
    return games.client.Current()->Clock();
}

// 서버가 그 접속자에 대해 센 것이다.
const NetStatBlock& PlayerStats(Games& games) noexcept {
    const NetStatBlock* stats = nullptr;
    games.server.Host().ServerSession()->ForEachPlayer(
        [&](NetSessionPlayer& player) noexcept { stats = &player.Connection().Stats(); });
    ROCKS_ASSERT(stats != nullptr);
    return *stats;
}

// 클라이언트가 서버와의 접속에 대해 센 것이다.
const NetStatBlock& LinkStats(Games& games) noexcept {
    return games.client.Host().ClientSession()->Connection()->Stats();
}

uint64 Steps(Table& table) noexcept {
    return table.Current()->Clock().FixedStepCount();
}

} // namespace

// 시작하기 전에는 스텝이 없고, 시작하면 서버보다 앞서 달려 입력이 늦지 않는다.
TEST(NetHostTicks_ClientStepsOnceItMayPlayAndStaysAhead) {
    Games games;
    games.Connect();
    bool hasStepped = false;
    bool isHeld = false;
    REQUIRE(games.RunUntil([&]() noexcept {
        const NetHostState state = games.client.Host().State();
        if (state == NetHostState::Syncing) {
            isHeld = isHeld || ClockOf(games).IsFixedAccumulationHeld();
            hasStepped = hasStepped || Steps(games.client) != 0;
        }

        return state == NetHostState::Started && Steps(games.client) > 0;
    }));
    CHECK((isHeld && !hasStepped));

    // 처음의 어림이 자리 잡을 때까지 준다.
    games.Run(5 * Second);
    const uint64 missed = PlayerStats(games).Total(StatInputMissed);
    const uint64 here = Steps(games.client);
    const uint64 there = Steps(games.server);
    games.Run(5 * Second);
    CHECK(PlayerStats(games).Total(StatInputMissed) == missed);
    CHECK(PlayerStats(games).Total(StatInputTooEarly) == 0);
    // 같은 빠르기다. 조절은 1% 안팎이다.
    const uint64 ours = Steps(games.client) - here;
    const uint64 theirs = Steps(games.server) - there;
    CHECK((ours + 5 >= theirs && ours <= theirs + 5));
    CHECK(LinkStats(games).Total(StatClockJumps) == 0);
}

// 서버가 멈추면 클라이언트도 멈추고, 풀면 이어 간다. 클라이언트 자신의 pause는 건드리지 않는다.
TEST(NetHostTicks_ClientFollowsThePauseOfTheServer) {
    Games games;
    games.Join();
    games.server.Current()->SetPaused(true);
    REQUIRE(games.RunUntil([&]() noexcept { return ClockOf(games).IsNetPaused(); }, 10));
    CHECK(!ClockOf(games).IsGamePaused());
    games.Run(3);
    const uint64 stopped = Steps(games.client);
    games.Run(Second);
    CHECK(Steps(games.client) == stopped);

    games.server.Current()->SetPaused(false);
    REQUIRE(games.RunUntil([&]() noexcept { return !ClockOf(games).IsNetPaused(); }, 10));
    games.Run(3 * Second);
    CHECK(Steps(games.client) >= stopped + 2 * Second);
    const uint64 missed = PlayerStats(games).Total(StatInputMissed);
    games.Run(Second);
    CHECK(PlayerStats(games).Total(StatInputMissed) == missed);
}

// 시간 배율은 서버의 것이다.
TEST(NetHostTicks_ClientFollowsTheTimeScaleOfTheServer) {
    Games games;
    games.Join();
    CHECK(games.server.Current()->Clock().SetTimeScale(0.5));
    REQUIRE(games.RunUntil([&]() noexcept { return ClockOf(games).TimeScale() == 0.5; }, 10));
    games.Run(3 * Second);
    const uint64 here = Steps(games.client);
    games.Run(2 * Second);
    const uint64 ours = Steps(games.client) - here;
    CHECK((ours + 5 >= Second && ours <= Second + 5));

    CHECK(games.server.Current()->Clock().SetTimeScale(1.0));
    CHECK(games.RunUntil([&]() noexcept { return ClockOf(games).TimeScale() == 1.0; }, 10));
}

// 배율을 끝까지 올려도 스텝을 버리지 않는다.
TEST(NetHostTicks_ClientKeepsUpWithTheFastestServer) {
    Games games;
    games.Join();
    // 전용 서버의 ServerLoop가 하는 것이다. 기본 상한은 서버가 먼저 스텝을 버린다.
    GameClock& there = games.server.Current()->Clock();
    TimeStepPolicy policy = there.Policy();
    policy.maxSubsteps = static_cast<uint32>(DefaultMaxGlobalTimeDilation);
    REQUIRE(there.SetPolicy(policy));
    CHECK(games.server.Current()->Clock().SetTimeScale(DefaultMaxGlobalTimeDilation));
    REQUIRE(games.RunUntil(
        [&]() noexcept { return ClockOf(games).TimeScale() == DefaultMaxGlobalTimeDilation; }, 10));
    games.Run(3 * Second);
    const uint64 ours = Steps(games.client);
    const uint64 theirs = Steps(games.server);
    games.Run(Second);
    CHECK(Steps(games.server) - theirs >= 19 * uint64{Second});
    CHECK(Steps(games.client) - ours >= 19 * uint64{Second});
}

// 클라이언트만 오래 멈췄다 풀려도 곧 다시 제때 보낸다.
TEST(NetHostTicks_ClientRecoversFromItsOwnPause) {
    Games games;
    games.Join();
    games.client.Current()->SetPaused(true);
    games.Run(10 * Second);
    games.client.Current()->SetPaused(false);
    games.Run(3 * Second);
    CHECK(LinkStats(games).Total(StatClockRestarts) >= 1);
    const uint64 missed = PlayerStats(games).Total(StatInputMissed);
    games.Run(2 * Second);
    CHECK(PlayerStats(games).Total(StatInputMissed) == missed);
}

// 서버가 멈춘 채로 접속이 끊겨도 남은 World가 굳지 않는다.
TEST(NetHostTicks_LosingTheServerReleasesTheClock) {
    Games games;
    games.Join();
    CHECK(games.server.Current()->Clock().SetTimeScale(0.0));
    games.server.Current()->SetPaused(true);
    REQUIRE(games.RunUntil([&]() noexcept { return ClockOf(games).IsNetPaused(); }, 10));
    CHECK(ClockOf(games).TimeScale() == 0.0);
    GameClock& clock = ClockOf(games);
    const World* world = games.client.Current();
    games.client.Host().Disconnect();
    bool isReleased = false;
    REQUIRE(games.RunUntil([&]() noexcept {
        if (games.client.Current() == world) {
            isReleased =
                isReleased || (!clock.IsNetPaused() && !clock.IsFixedAccumulationHeld() &&
                               clock.FixedAccumulationScale() == 1.0 && clock.TimeScale() == 1.0);
        }

        return games.client.Host().State() == NetHostState::Offline;
    }));
    CHECK(isReleased);
}

} // namespace rocks::net::test::net_host_ticks_tests_file
