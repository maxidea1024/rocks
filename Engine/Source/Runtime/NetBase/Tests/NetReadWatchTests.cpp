#include <TestSupport/Test.h>
#include <Base/InitializerList.h>
#include <NetBase/NetReadWatch.h>

// 멈춰 있던 시간을 가르는 두 타입이다(Docs/Design/GameNetworking 7.54절).
namespace rocks::net::test {
namespace net_read_watch_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 Second = 1'000 * Millisecond;

// Receive와 Send를 한 번씩 돈다. 읽고 처리하는 데 workNs가 걸린다. 멈췄다고 한 횟수를 돌려준다.
uint32 Turn(NetReadWatch& watch, uint64 beginNs, uint64 workNs = 0) noexcept {
    uint32 stalls = watch.BeginReceive(beginNs) ? 1 : 0;
    watch.EndReceive(beginNs, true, beginNs);
    stalls += watch.BeginSend(beginNs + workNs) ? 1 : 0;
    return stalls;
}

} // namespace

TEST(NetWatchedClock_CountsNoMoreThanAStep) {
    NetWatchedClock clock;
    CHECK(clock.At(7 * Second) == NetWatchedTime());
    clock.Update(5 * Second); // 처음 부른 때부터 센다
    const NetWatchedTime begin = clock.Now();
    clock.Update(5 * Second + 10 * Millisecond);
    CHECK(clock.Now().NsSince(begin) == 10 * Millisecond);
    clock.Update(65 * Second);
    CHECK(clock.Now().NsSince(begin) == 10 * Millisecond + NetWatchedClock::MaxStepNs);
    // 시각이 뒤로 가면 가지 않고, 되돌아온 만큼도 세지 않는다.
    const NetWatchedTime before = clock.Now();
    clock.Update(64 * Second);
    clock.Update(65 * Second);
    CHECK(clock.Now() == before);
    clock.Update(66 * Second, 2 * Second);
    CHECK(clock.Now().NsSince(before) == Second);
}

TEST(NetWatchedClock_TellsTheTimeBetweenUpdates) {
    NetWatchedClock clock;
    clock.Update(Second);
    const NetWatchedTime updated = clock.Now();
    CHECK(clock.At(Second + 30 * Millisecond).NsSince(updated) == 30 * Millisecond);
    CHECK(clock.At(9 * Second).NsSince(updated) == NetWatchedClock::MaxStepNs);
    CHECK(clock.At(0) == updated);
    CHECK(clock.Now() == updated); // 묻기만 해서는 가지 않는다
    // 앞의 것에서 뒤의 것을 빼면 0이다.
    CHECK(updated.NsSince(clock.At(9 * Second)) == 0);
}

TEST(NetReadWatch_SteadyTurnsAreNotStalls) {
    for (const uint64 intervalMs : {8ULL, 16ULL, 100ULL}) {
        NetReadWatch watch;
        watch.Start(Second);
        uint32 stalls = 0;
        for (uint64 turn = 1; turn <= 100; ++turn) {
            stalls += Turn(watch, Second + turn * intervalMs * Millisecond);
        }

        CHECK(stalls == 0);
        CHECK(watch.ReadThroughNs() == Second + 100 * intervalMs * Millisecond);
        CHECK(watch.Clock().Now().NsSince(NetWatchedTime()) == 100 * intervalMs * Millisecond);
    }
}

// 받기 앞의 멈춤과 받기와 보내기 사이의 멈춤을 한 번씩만 센다.
TEST(NetReadWatch_AStallIsCountedOnce) {
    for (const bool isBeforeSend : {false, true}) {
        NetReadWatch watch;
        watch.Start(0);
        uint64 nowNs = 0;
        for (uint32 turn = 0; turn < 60; ++turn) {
            nowNs += 16 * Millisecond;
            REQUIRE(Turn(watch, nowNs) == 0);
        }

        const NetWatchedTime before = watch.Clock().Now();
        const uint64 beforeNs = watch.ReadThroughNs();
        if (isBeforeSend) {
            nowNs += 16 * Millisecond;
            REQUIRE(!watch.BeginReceive(nowNs));
            watch.EndReceive(nowNs, true, nowNs);
            nowNs += 3 * Second;
            CHECK(watch.BeginSend(nowNs));
            // 아직 읽지 않았으므로 시한이 가지 않는다.
            CHECK(watch.ReadThroughNs() == beforeNs + 16 * Millisecond);
            CHECK(watch.Clock().Now().NsSince(before) == 16 * Millisecond);
            nowNs += 16 * Millisecond;
            CHECK(!watch.BeginReceive(nowNs));
        } else {
            nowNs += 3 * Second;
            CHECK(watch.BeginReceive(nowNs));
            CHECK(watch.ReadThroughNs() == beforeNs);
        }

        watch.EndReceive(nowNs, true, nowNs);
        CHECK(!watch.BeginSend(nowNs));
        CHECK(watch.ReadThroughNs() == nowNs);
        CHECK(watch.Clock().Now().NsSince(before) ==
              NetWatchedClock::MaxStepNs + (isBeforeSend ? 16 * Millisecond : 0));
        CHECK(Turn(watch, nowNs + 16 * Millisecond) == 0);
    }
}

// 늘 느리게 도는 것은 멈춘 것이 아니다. 긴 멈춤 하나가 다음 멈춤을 가리지 않는다.
TEST(NetReadWatch_LearnsTheUsualGap) {
    NetReadWatch watch;
    watch.Start(0);
    uint64 nowNs = 0;
    uint32 early = 0;
    uint32 late = 0;
    for (uint32 turn = 0; turn < 60; ++turn) {
        nowNs += 500 * Millisecond;
        (turn < 20 ? early : late) += Turn(watch, nowNs);
    }

    CHECK((early > 0 && late == 0));
    // 다시 빨라진 뒤에는 짧은 멈춤도 알아챈다.
    for (uint32 turn = 0; turn < 60; ++turn) {
        nowNs += 16 * Millisecond;
        REQUIRE(Turn(watch, nowNs) == 0);
    }

    for (uint32 round = 0; round < 3; ++round) {
        nowNs += 60 * Second;
        CHECK(Turn(watch, nowNs) == 1);
        nowNs += 16 * Millisecond;
        CHECK(Turn(watch, nowNs) == 0);
        nowNs += 300 * Millisecond;
        CHECK(Turn(watch, nowNs) == 1);
        for (uint32 turn = 0; turn < 20; ++turn) {
            nowNs += 16 * Millisecond;
            CHECK(Turn(watch, nowNs) == 0);
        }
    }

    // 1초를 넘으면 늘 그래도 멈춘 것이다.
    for (uint32 turn = 0; turn < 60; ++turn) {
        nowNs += 1'100 * Millisecond;
        CHECK(Turn(watch, nowNs) == 1);
    }
}

// 비우지 못한 채 1초를 받으면 읽은 것으로 친다. 시한은 제 빠르기로 간다.
TEST(NetReadWatch_FloodsDoNotStopTheClock) {
    for (const uint64 intervalMs : {16ULL, 100ULL, 400ULL}) {
        NetReadWatch watch;
        watch.Start(0);
        const NetWatchedTime begin = watch.Clock().Now();
        uint64 nowNs = 0;
        uint64 farthestNs = 0;
        while (nowNs < 20 * Second) {
            nowNs += intervalMs * Millisecond;
            (void)watch.BeginReceive(nowNs);
            watch.EndReceive(0, true, nowNs);
            const uint64 behindNs = nowNs - watch.ReadThroughNs();
            farthestNs = behindNs > farthestNs ? behindNs : farthestNs;
        }

        const uint64 watchedNs = watch.Clock().Now().NsSince(begin);
        const uint64 expectedNs = intervalMs > 250 ? 12'500 * Millisecond : 20 * Second;
        CHECK((watchedNs <= expectedNs && watchedNs + Second + 400 * Millisecond > expectedNs));
        CHECK(farthestNs < 2 * Second);
    }
}

TEST(NetReadWatch_PausedReadersDoNotCountAsFloods) {
    NetReadWatch watch;
    watch.Start(Second);
    for (uint64 turn = 1; turn <= 200; ++turn) {
        (void)watch.BeginReceive(Second + turn * 16 * Millisecond);
        watch.EndReceive(0, false, Second + turn * 16 * Millisecond);
    }

    CHECK(watch.ReadThroughNs() == Second);
    CHECK(watch.Clock().Now() == NetWatchedTime());
    // 뒤로 가는 값은 받지 않는다.
    (void)watch.BeginReceive(5 * Second);
    watch.EndReceive(Second / 2, true, 5 * Second);
    CHECK(watch.ReadThroughNs() == Second);
}

} // namespace net_read_watch_tests_file
} // namespace rocks::net::test
