#include "NetGameRpcTestSupport.h"

#include <NetGame/NetGameStats.h>

// 서버와 클라이언트의 tick을 맞추는 것이 두 엔진에서 이어져 도는지다(Docs/Design/GameNetworking
// 9.16–9.18절). 계산은 NetPrediction의 시험이 본다.

namespace rocks::net::test::net_host_ticks_tests_file {

using namespace net_game_rpc;

namespace {

GameClock& ClockOf(Games& games) noexcept {
    return games.client.Current()->Clock();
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
    const uint64 missed = games.ServerStats().Total(StatInputMissed);
    const uint64 here = Steps(games.client);
    const uint64 there = Steps(games.server);
    games.Run(5 * Second);
    CHECK(games.ServerStats().Total(StatInputMissed) == missed);
    CHECK(games.ServerStats().Total(StatInputTooEarly) == 0);
    // 같은 빠르기다. 조절은 1% 안팎이다.
    const uint64 ours = Steps(games.client) - here;
    const uint64 theirs = Steps(games.server) - there;
    CHECK((ours + 5 >= theirs && ours <= theirs + 5));
    CHECK(games.ClientStats().Total(StatClockJumps) == 0);
}

// 서버가 멈추면 클라이언트도 멈추고, 풀면 이어 간다. 클라이언트 자신의 pause는 건드리지 않는다.
TEST(NetHostTicks_ClientFollowsThePauseOfTheServer) {
    Games games;
    games.Join();
    games.server.Current()->SetPaused(true);
    REQUIRE(games.RunUntil([&]() noexcept { return ClockOf(games).IsNetPaused(); }, 10));
    CHECK(!ClockOf(games).IsPaused());
    games.Run(3);
    const uint64 stopped = Steps(games.client);
    games.Run(Second);
    CHECK(Steps(games.client) == stopped);

    games.server.Current()->SetPaused(false);
    REQUIRE(games.RunUntil([&]() noexcept { return !ClockOf(games).IsNetPaused(); }, 10));
    games.Run(3 * Second);
    CHECK(Steps(games.client) >= stopped + 2 * Second);
    const uint64 missed = games.ServerStats().Total(StatInputMissed);
    games.Run(Second);
    CHECK(games.ServerStats().Total(StatInputMissed) == missed);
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

// 서버가 멈춘 채로 접속이 끊겨도 남은 World가 굳지 않는다.
TEST(NetHostTicks_LosingTheServerReleasesTheClock) {
    Games games;
    games.Join();
    games.server.Current()->SetPaused(true);
    REQUIRE(games.RunUntil([&]() noexcept { return ClockOf(games).IsNetPaused(); }, 10));
    GameClock& clock = ClockOf(games);
    const World* world = games.client.Current();
    games.client.Host().Disconnect();
    bool isReleased = false;
    REQUIRE(games.RunUntil([&]() noexcept {
        if (games.client.Current() == world) {
            isReleased = isReleased || (!clock.IsNetPaused() && !clock.IsFixedAccumulationHeld() &&
                                        clock.FixedAccumulationScale() == 1.0);
        }

        return games.client.Host().State() == NetHostState::Offline;
    }));
    CHECK(isReleased);
}

} // namespace rocks::net::test::net_host_ticks_tests_file
