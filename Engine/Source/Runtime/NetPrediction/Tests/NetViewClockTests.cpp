#include <Core/Math/MathUtility.h>
#include <NetPrediction/NetViewClock.h>
#include <TestSupport/Test.h>

// 조종하지 않는 것을 보는 시각의 시험이다(Docs/Design/GameNetworking 9.25절). 시각은 모두 손으로
// 정한다.
namespace rocks::net::test {
namespace net_view_clock_tests_file {

namespace {

constexpr uint64 Ms = 1'000'000;
constexpr uint64 TickNs = 20 * Ms;
constexpr uint64 BeginNs = 10'000 * Ms;
constexpr uint64 FirstTick = 1'000;
constexpr uint32 SendTicks = 2;

// 서버는 tick마다 돌고 SendTicks마다 보낸다. 클라이언트는 frameNs마다 본다.
struct Bed {
    NetTick ServerTick() const noexcept {
        return NetTick(FirstTick + (nowNs - BeginNs) / TickNs - dropped);
    }

    // 서버가 지금까지 간 tick이다. 도는 중인 것의 몫까지 센다.
    double ServerTime() const noexcept {
        return static_cast<double>(FirstTick) +
               static_cast<double>(nowNs - BeginNs) / static_cast<double>(TickNs) -
               static_cast<double>(dropped);
    }

    double Shown() const noexcept {
        return clock.Time().Since(NetTick(0));
    }

    double Behind() const noexcept {
        return ServerTime() - Shown();
    }

    // ms 동안 돈다. late가 참이면 이때 보낸 것은 lateNs만큼 늦게 온다.
    void Run(uint32 ms) noexcept {
        const uint64 end = nowNs + ms * Ms;
        while (nowNs < end) {
            nowNs += frameNs;
            const NetTick tick = ServerTick();
            if (isSending && tick.value / SendTicks != sent.value / SendTicks) {
                sent = tick;
                clock.OnState(tick, nowNs + lateNs);
            }

            const double before = clock.Time().IsValid() ? Shown() : 0.0;
            clock.Update(tickNs, SendTicks, nowNs, settings);
            if (clock.Time().IsValid()) {
                CHECK(Shown() >= before);
                largestStep = math::Max(largestStep, before != 0.0 ? Shown() - before : 0.0);
            }
        }
    }

    NetViewClock clock;
    NetInterpolationSettings settings;
    uint64 nowNs = BeginNs;
    uint64 frameNs = 5 * Ms;
    uint64 tickNs = TickNs;
    uint64 lateNs = 0;
    uint64 dropped = 0;
    NetTick sent;
    double largestStep = 0.0;
    bool isSending = true;
};

bool IsNear(double value, double wanted, double slack) noexcept {
    return math::Abs(value - wanted) <= slack;
}

} // namespace

TEST(NetViewClock_KnowsNothingBeforeTheFirstState) {
    NetViewClock clock;
    clock.Update(TickNs, SendTicks, BeginNs, {});
    CHECK(!clock.Time().IsValid());
    clock.OnState(NetTick(FirstTick), BeginNs);
    clock.Update(TickNs, SendTicks, BeginNs, {});
    CHECK(clock.Time().IsValid());
}

TEST(NetViewClock_TimeCountsTicksAndFractions) {
    const NetViewTime time{.tick = NetTick(10), .fraction = 0.75};
    CHECK(time.Since(NetTick(8)) == 2.75);
    CHECK(time.Since(NetTick(12)) == -1.25);
    const NetViewTime later = time.After(1.5);
    CHECK((later.tick == NetTick(12) && later.fraction == 0.25));
    CHECK(later.Since(time) == 1.5);
    const NetViewTime same = time.After(-1.0);
    CHECK((same.tick == time.tick && same.fraction == time.fraction));
}

// 고르게 오면 보내는 간격의 두 배만큼 뒤를 보고, 서버와 같은 빠르기로 흐른다.
TEST(NetViewClock_StaysTwoSendsBehindOnASteadyLink) {
    Bed bed;
    bed.Run(3'000);
    CHECK(IsNear(bed.clock.DelayTicks(), 2.0 * SendTicks, 1.0e-6));
    CHECK(IsNear(bed.Behind(), 2.0 * SendTicks, 0.3));
    CHECK(bed.largestStep <= 5.0 / 20.0 * 1.051);
}

// 흔들림이 크면 그만큼 더 뒤를 본다. 상한은 넘지 않는다.
TEST(NetViewClock_WaitsLongerWhenArrivalsVary) {
    NetViewClock clock;
    const NetInterpolationSettings settings;
    const auto feed = [&](uint64 lateNs) noexcept {
        for (uint32 at = 1; at <= 64; ++at) {
            const uint64 sentNs = BeginNs + at * SendTicks * TickNs;
            clock.OnState(NetTick(FirstTick + uint64{at} * SendTicks),
                          sentNs + (at % 4 == 0 ? lateNs : 0));
        }

        clock.Update(TickNs, SendTicks, BeginNs + 65 * SendTicks * TickNs, settings);
    };
    feed(60 * Ms);
    CHECK(IsNear(clock.DelayTicks(), SendTicks + 3.0, 1.0e-6));
    clock = NetViewClock{};
    feed(1'000 * Ms);
    CHECK(IsNear(clock.DelayTicks(), 10.0, 1.0e-6)); // 200 ms
}

// 드문 지연 하나로 지연을 늘리지 않는다.
TEST(NetViewClock_IgnoresARareDelay) {
    NetViewClock clock;
    for (uint32 at = 1; at <= 64; ++at) {
        clock.OnState(NetTick(FirstTick + uint64{at} * SendTicks),
                      BeginNs + at * SendTicks * TickNs + (at == 30 ? 150 * Ms : 0));
    }

    clock.Update(TickNs, SendTicks, BeginNs + 65 * SendTicks * TickNs, {});
    CHECK(IsNear(clock.DelayTicks(), 2.0 * SendTicks, 1.0e-6));
}

TEST(NetViewClock_KeepsTheConfiguredLeastDelay) {
    Bed bed;
    bed.settings.minDelayMs = 160;
    bed.Run(3'000);
    CHECK(IsNear(bed.clock.DelayTicks(), 8.0, 1.0e-6));
    CHECK(IsNear(bed.Behind(), 8.0, 0.3));
    // 상한이 이긴다.
    bed.settings.maxDelayMs = 100;
    bed.Run(3'000);
    CHECK(IsNear(bed.clock.DelayTicks(), 5.0, 1.0e-6));
}

// 한 번에 보낸 것이 여러 패킷이면 먼저 온 것만 센다.
TEST(NetViewClock_CountsEachTickOnce) {
    NetViewClock clock;
    for (uint32 at = 1; at <= 20; ++at) {
        const uint64 sentNs = BeginNs + at * SendTicks * TickNs;
        for (uint32 packet = 0; packet < 6; ++packet) {
            clock.OnState(NetTick(FirstTick + uint64{at} * SendTicks), sentNs + packet * 8 * Ms);
        }
    }

    clock.Update(TickNs, SendTicks, BeginNs + 21 * SendTicks * TickNs, {});
    CHECK(IsNear(clock.DelayTicks(), 2.0 * SendTicks, 1.0e-6));
}

// 서버가 tick을 버려 추정이 내려가면 낡은 것을 버리고, 보는 시각은 기다린다.
TEST(NetViewClock_FollowsAServerThatDroppedTicks) {
    Bed bed;
    bed.Run(3'000);
    // 서버가 1초 동안 멈췄다가 그만큼의 tick을 돌리지 않고 이어 간다.
    bed.isSending = false;
    bed.Run(1'000);
    bed.dropped = 50;
    bed.isSending = true;
    bed.Run(6'000); // 기다린 뒤 남은 것은 5%씩 줄인다
    CHECK(IsNear(bed.Behind(), 2.0 * SendTicks, 0.5));
}

// 오래 끊겼다 이어지면 바로 목표로 간다.
TEST(NetViewClock_JumpsWhenFarBehind) {
    Bed bed;
    bed.Run(1'000);
    bed.nowNs += 2'000 * Ms; // 이쪽이 멈췄다
    bed.clock.OnState(bed.ServerTick(), bed.nowNs);
    bed.clock.Update(TickNs, SendTicks, bed.nowNs, bed.settings);
    CHECK(IsNear(bed.Behind(), 2.0 * SendTicks, 0.5));
}

// 서버가 멈춘 동안 멈추고, 풀리면 들은 것이 없어도 이어 간다.
TEST(NetViewClock_StopsWhileTheServerIsPaused) {
    Bed bed;
    bed.Run(1'000);
    bed.tickNs = 0;
    bed.isSending = false;
    const double stopped = bed.Shown();
    bed.Run(2'000);
    CHECK(bed.Shown() == stopped);
    bed.dropped += 100; // 멈춘 동안 돌지 않은 tick이다
    bed.tickNs = TickNs;
    bed.Run(100);
    CHECK(IsNear(bed.Shown(), stopped + 5.0, 0.3));
    bed.isSending = true;
    bed.Run(3'000);
    CHECK(IsNear(bed.Behind(), 2.0 * SendTicks, 0.5));
}

// 배율이 바뀌면 그 앞에 온 것으로 재지 않는다.
TEST(NetViewClock_MeasuresAgainWhenTheTickLengthChanges) {
    NetViewClock clock;
    uint64 nowNs = BeginNs;
    uint64 tick = FirstTick;
    const auto run = [&](uint64 tickNs) noexcept {
        for (uint32 at = 0; at < 40; ++at) {
            nowNs += tickNs * SendTicks;
            tick += SendTicks;
            clock.OnState(NetTick(tick), nowNs);
            clock.Update(tickNs, SendTicks, nowNs, {});
            CHECK(IsNear(clock.DelayTicks(), 2.0 * SendTicks, 1.0e-6));
        }

        CHECK(IsNear(clock.Time().Since(NetTick(tick)), -2.0 * SendTicks, 0.3));
    };
    run(TickNs);
    run(TickNs / 2);
    run(TickNs * 2);
}

// 상한은 보내는 간격 하나보다 작지 않고, 줄에 담을 수 있는 만큼을 넘지 않는다.
TEST(NetViewClock_KeepsTheLimitWithinWhatCanBeHeld) {
    Bed slow;
    slow.settings.maxDelayMs = 1;
    slow.Run(2'000);
    CHECK(IsNear(slow.clock.DelayTicks(), SendTicks, 1.0e-6));
    Bed fast;
    fast.settings.minDelayMs = 100'000;
    fast.settings.maxDelayMs = 100'000;
    fast.Run(3'000);
    CHECK(IsNear(fast.clock.DelayTicks(), NetViewClock::MaxDelaySends * SendTicks, 1.0e-6));
}

} // namespace net_view_clock_tests_file
} // namespace rocks::net::test
