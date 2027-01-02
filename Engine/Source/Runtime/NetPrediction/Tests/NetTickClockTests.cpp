#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Time/GameClock.h>
#include <NetBase/NetMemory.h>
#include <NetPrediction/NetInputTiming.h>
#include <NetPrediction/NetTickClock.h>
#include <TestSupport/Test.h>

// 클라이언트의 tick 시계의 시험이다(Docs/Design/GameNetworking 9.18절). 서버와 클라이언트의 frame,
// 회선의 지연을 모두 손으로 정한 시각으로 돌린다.
namespace rocks::net::test {
namespace net_tick_clock_tests_file {

namespace {

constexpr uint64 Ms = 1'000'000;
constexpr uint64 TickNs = 16'666'667;
constexpr uint64 Second = 1'000 * Ms;
constexpr uint64 BeginNs = 100 * Second;

NetTickClockSettings Settings() noexcept {
    return {.tickNs = TickNs};
}

// 서버 하나와 클라이언트 하나다. 바꿀 수 있는 것은 공개 칸이고, 다음 사건부터 듣는다.
struct Bed {
    struct Up {
        uint64 arrivalNs = 0;
        NetTick first;
        NetTick newest;
    };

    struct Down {
        uint64 arrivalNs = 0;
        double margin = 0.0;
        NetTick tick;
    };

    Bed() noexcept : up(NetAllocator()), down(NetAllocator()) {
        timing.Start(NetTick(1'000));
    }

    // 클라이언트를 시작한다. 알고 있는 왕복 시간은 진짜와 같다고 본다.
    void Join() noexcept {
        // 지금 받은 서버 tick은 내려오는 동안 낡았다.
        const NetTick received(timing.LastRun().value - downNs / TickNs);
        position.tick = NetTickClock::FirstTick(Settings(), {.serverTick = received,
                                                             .arrivalNs = nowNs,
                                                             .roundTripNs = upNs + downNs,
                                                             .nowNs = nowNs});
        clientNs = nowNs;
        CHECK(game.SetPolicy({.fixedStepSeconds = static_cast<double>(TickNs) * 1.0e-9}));
    }

    void StepServer() noexcept {
        for (const Up& input : up) {
            if (input.arrivalNs <= nowNs && input.arrivalNs > drainedNs) {
                for (NetTick tick = input.first; tick <= input.newest; ++tick) {
                    tooEarly += timing.Arrive(tick, input.arrivalNs) == NetInputArrival::TooEarly;
                }
            }
        }

        drainedNs = nowNs;
        const NetTick tick = timing.LastRun() + 1;
        const bool had = timing.Run(tick, nowNs);
        missed += had ? 0 : 1;
        if (const auto* margin = timing.Smallest(nowNs); margin != nullptr) {
            CHECK(down.TryPushBack(
                {.arrivalNs = nowNs + downNs, .margin = margin->value, .tick = margin->tick}));
            last = *margin;
        }
    }

    void StepClient() noexcept {
        const uint64 elapsed = nowNs - clientNs;
        clientNs = nowNs;
        for (const Down& report : down) {
            if (report.arrivalNs <= nowNs && report.arrivalNs > readNs) {
                clock.OnReport(report.margin, report.tick, LocalNs());
            }
        }

        readNs = nowNs;
        auto plan = game.Advance(static_cast<double>(elapsed) * 1.0e-9 * clientRate);
        REQUIRE(plan);
        const NetTick before = position.tick;
        position.tick = position.tick + plan.Value().fixedSteps + jump;
        position.fraction = plan.Value().interpolationAlpha;
        jump = 0;
        CHECK(position.tick >= before);
        if (position.tick > before) {
            Send(before + 1);
        }

        const NetTickAdjustment next = clock.Update(position, LocalNs());
        CHECK(game.SetFixedAccumulationScale(next.scale));
        game.SetFixedAccumulationHeld(next.held);
        jump = next.jump;
        jumps += next.jump != 0 ? 1 : 0;
        jumped += next.jump;
        holds += next.held ? 1 : 0;
    }

    void Send(NetTick first) noexcept {
        clock.OnSent(first, position, LocalNs());
        uint64 delay = upNs;
        if (jitterNs != 0) {
            // 일정하지 않지만 언제나 같은 차례로 늦는다.
            delay += jitterNs * ((++sends * 7) % 10) / 10;
        }

        uint64 arrival = nowNs + delay;
        arrival = arrival > stalledUntilNs ? arrival : stalledUntilNs;
        ++packets;
        if (lossEvery == 0 || packets % lossEvery != 0) {
            // 앞의 둘을 겹쳐 싣는다.
            CHECK(up.TryPushBack({.arrivalNs = arrival,
                                  .first = first.value > 2 ? NetTick(first.value - 2) : first,
                                  .newest = position.tick}));
        }
    }

    // 클라이언트의 시계는 서버와 다른 데서 시작하고 조금 다르게 간다.
    uint64 LocalNs() const noexcept {
        return 7 * Second + static_cast<uint64>(static_cast<double>(nowNs - BeginNs) * clientRate);
    }

    void RunFor(uint64 lengthNs) noexcept {
        const uint64 end = nowNs + lengthNs;
        while (true) {
            const uint64 next = math::Min(nextServerNs, nextClientNs);
            if (next > end) {
                nowNs = end;
                return;
            }

            nowNs = next;
            if (next == nextServerNs) {
                nextServerNs += TickNs;
                StepServer();
            } else {
                nextClientNs += frameNs;
                StepClient();
            }
        }
    }

    // 지금부터의 것만 센다.
    void Forget() noexcept {
        missed = 0;
        tooEarly = 0;
        jumps = 0;
        jumped = 0;
        holds = 0;
    }

    uint64 nowNs = BeginNs;
    uint64 upNs = 25 * Ms;
    uint64 downNs = 25 * Ms;
    uint64 jitterNs = 0;
    uint64 stalledUntilNs = 0;
    uint64 frameNs = 7 * Ms;
    uint64 nextServerNs = BeginNs + TickNs;
    uint64 nextClientNs = BeginNs + 3 * Ms;
    uint64 drainedNs = 0;
    uint64 readNs = 0;
    uint64 clientNs = BeginNs;
    double clientRate = 1.0;
    uint32 lossEvery = 0;
    uint32 packets = 0;
    uint64 sends = 0;
    uint32 missed = 0;
    uint32 tooEarly = 0;
    uint32 jumps = 0;
    uint32 jumped = 0;
    uint32 holds = 0;
    uint32 jump = 0;
    NetTickPosition position;
    NetRecentMinimum::Entry last;
    GameClock game;
    NetTickClock clock{Settings()};
    NetInputTiming timing{TickNs, 250 * Ms};
    Array<Up> up;
    Array<Down> down;
};

} // namespace

TEST(NetTickClock_TheFirstInputReachesTheServerInTime) {
    const NetTickClockSettings settings{.tickNs = 10 * Ms, .margin = 1.0};
    const auto first = [&](uint64 arrival, uint64 trip, uint64 variation, uint64 now) noexcept {
        return NetTickClock::FirstTick(settings, {.serverTick = NetTick(100),
                                                  .arrivalNs = arrival,
                                                  .roundTripNs = trip,
                                                  .variationNs = variation,
                                                  .nowNs = now});
    };
    CHECK(first(0, 0, 0, 0) == NetTick(101));
    // 왕복의 절반이 아니라 전부다.
    CHECK(first(0, 50 * Ms, 0, 0) == NetTick(106));
    CHECK(first(5 * Ms, 50 * Ms, 0, 35 * Ms) == NetTick(109));
    CHECK(first(0, 51 * Ms, 0, 0) == NetTick(107));
    CHECK(first(0, 50 * Ms, 10 * Ms, 0) == NetTick(108));
    // 흔들림이 아주 커도 서버의 queue를 넘지 않는다.
    CHECK(first(0, 50 * Ms, Second, 0) == NetTick(112));
    CHECK(first(50 * Ms, 0, 0, 0) == NetTick(101));

    for (const uint64 delay : {uint64{0}, 25 * Ms, 75 * Ms, 150 * Ms}) {
        Bed bed;
        bed.upNs = delay;
        bed.downNs = delay;
        bed.Join();
        // 첫 입력이 닿기 전의 tick은 클라이언트가 시작하기 전의 것이다.
        bed.RunFor(2 * delay + 100 * Ms);
        bed.Forget();
        bed.RunFor(20 * Second);
        CHECK((bed.missed == 0 && bed.tooEarly == 0));
        CHECK((bed.jumps == 0 && bed.holds == 0));
    }
}

TEST(NetTickClock_HoldsTheMarginAtCommonFrameRates) {
    for (const uint64 frame : {4 * Ms, 7 * Ms, 16'666'667 * uint64{1}, 33 * Ms}) {
        Bed bed;
        bed.frameNs = frame;
        bed.Join();
        bed.RunFor(30 * Second);
        bed.Forget();
        for (uint32 second = 0; second < 30; ++second) {
            bed.RunFor(Second);
            CHECK((bed.last.value > 0.5 && bed.last.value < 2.0));
        }

        CHECK((bed.missed == 0 && bed.jumps == 0 && bed.holds == 0));
        // 서버가 잰 것과 클라이언트가 구한 것이 같은 것을 말한다.
        CHECK(math::Abs(bed.clock.ExpectedMargin() - bed.last.value) < 0.6);
    }
}

// 회선이 갑자기 늦어지면 몇 초 안에 따라잡고, 빨라지면 천천히 줄인다.
TEST(NetTickClock_FollowsAChangeOfDelay) {
    Bed bed;
    bed.Join();
    bed.RunFor(10 * Second);
    bed.upNs += 30 * Ms; // 1.8 tick
    bed.RunFor(3 * Second);
    bed.Forget();
    bed.RunFor(5 * Second);
    CHECK((bed.missed == 0 && bed.jumps == 0));
    CHECK(bed.last.value > 0.5);

    bed.upNs -= 30 * Ms;
    bed.RunFor(2 * Second);
    // 5초 동안은 줄이지 않는다.
    CHECK(bed.last.value > 2.2);
    bed.RunFor(20 * Second);
    CHECK((bed.last.value > 0.5 && bed.last.value < 2.0));
    CHECK((bed.missed == 0 && bed.holds == 0));
}

// 크게 늦어진 것은 창 둘을 본 뒤에 건너뛴다.
TEST(NetTickClock_JumpsWhenTheDelayStays) {
    Bed bed;
    bed.Join();
    bed.RunFor(10 * Second);
    bed.Forget();
    bed.upNs += 200 * Ms; // 12 tick
    bed.RunFor(500 * Ms);
    CHECK(bed.jumps == 0);
    bed.RunFor(1'500 * Ms);
    CHECK((bed.jumps >= 1 && bed.jumps <= 2 && bed.jumped >= 8));
    bed.RunFor(2 * Second);
    bed.Forget();
    bed.RunFor(5 * Second);
    CHECK((bed.missed == 0 && bed.jumps == 0 && bed.holds == 0));

    // 도로 빨라지면 queue가 차기 전에 멈춰 기다린다. tick은 뒤로 가지 않는다(Bed가 본다).
    bed.upNs -= 200 * Ms;
    bed.RunFor(2 * Second);
    CHECK(bed.holds > 0);
    bed.Forget();
    bed.RunFor(5 * Second);
    CHECK((bed.missed == 0 && bed.tooEarly == 0 && bed.holds == 0));
    CHECK(bed.last.value < 4.0);
}

// 회선이 잠깐 멈췄다 몰려오는 것에는 건너뛰지 않는다. 이미 늦은 입력은 건너뛰어도 살아나지 않는다.
TEST(NetTickClock_ASingleStallDoesNotMoveTheClockFar) {
    for (const uint64 stall : {100 * Ms, 300 * Ms}) {
        Bed bed;
        bed.Join();
        bed.RunFor(10 * Second);
        bed.Forget();
        bed.stalledUntilNs = bed.nowNs + stall;
        bed.RunFor(stall + 2 * Second);
        CHECK((bed.jumps == 0 && bed.tooEarly == 0));
        CHECK(bed.last.value < 4.0);
        bed.Forget();
        bed.RunFor(20 * Second);
        CHECK((bed.missed == 0 && bed.holds == 0));
        CHECK(bed.last.value < 2.0);
    }
}

TEST(NetTickClock_ASlowFrameDoesNotJump) {
    Bed bed;
    bed.Join();
    bed.RunFor(10 * Second);
    bed.Forget();
    for (uint32 round = 0; round < 3; ++round) {
        bed.nextClientNs += 100 * Ms;
        bed.RunFor(3 * Second);
    }

    CHECK((bed.jumps == 0 && bed.holds == 0 && bed.tooEarly == 0));
    CHECK(bed.last.value > 0.5);
}

TEST(NetTickClock_LivesWithJitterLossAndDrift) {
    Bed jitter;
    jitter.jitterNs = 20 * Ms;
    jitter.Join();
    jitter.RunFor(10 * Second);
    jitter.Forget();
    jitter.RunFor(20 * Second);
    CHECK((jitter.missed == 0 && jitter.jumps == 0 && jitter.holds == 0));

    // 겹쳐 보낸 것이 제때 오게 여유가 는다.
    Bed loss;
    loss.lossEvery = 20;
    loss.Join();
    loss.RunFor(10 * Second);
    loss.Forget();
    loss.RunFor(20 * Second);
    CHECK((loss.missed == 0 && loss.jumps == 0));

    for (const double rate : {0.9998, 1.0002}) {
        Bed drift;
        drift.clientRate = rate;
        drift.Join();
        drift.RunFor(10 * Second);
        drift.Forget();
        drift.RunFor(120 * Second);
        CHECK((drift.missed == 0 && drift.jumps == 0 && drift.holds == 0));
        CHECK((drift.last.value > 0.5 && drift.last.value < 2.0));
    }
}

// 서버가 tick을 버리면 클라이언트가 그만큼 앞선다. 입력이 모두 버려지는 데서 돌아와야 한다.
TEST(NetTickClock_RecoversWhenTheServerDropsTicks) {
    for (const uint64 dropped : {5u, 30u}) {
        Bed bed;
        bed.Join();
        bed.RunFor(10 * Second);
        bed.nextServerNs += dropped * TickNs;
        bed.RunFor(dropped * TickNs + 2 * Second);
        CHECK(dropped < 8 || bed.holds > 0);
        bed.Forget();
        bed.RunFor(20 * Second);
        CHECK((bed.missed == 0 && bed.tooEarly == 0 && bed.holds == 0));
        CHECK(bed.last.value < 2.0);
    }
}

// 한 번에 정하는 것을 손으로 만든 보고로 본다. tick의 길이는 10 ms다.
TEST(NetTickClock_DecidesFromTheNewestReport) {
    const NetTickClockSettings settings{.tickNs = 10 * Ms};
    const auto positionAt = [](uint64 ms, double fraction) noexcept {
        return NetTickPosition{.tick = NetTick(1'000 + ms / 10), .fraction = fraction};
    };
    const auto report = [&](NetTickClock& clock, uint64 ms, double fraction,
                            double margin) noexcept {
        const NetTickPosition position = positionAt(ms, fraction);
        clock.OnSent(position.tick, position, Second + ms * Ms);
        clock.OnReport(margin, position.tick, Second + ms * Ms);
        return clock.Update(position, Second + ms * Ms);
    };

    // 아무리 모자라도 한 번에 여덟이다.
    NetTickClock jumping(settings);
    for (uint64 ms = 0; ms < 500; ms += 10) {
        CHECK(report(jumping, ms, 0.0, -15.0).jump == 0);
    }

    // 새 보고 없이 시간만 지난 것으로는 건너뛰지 않는다.
    CHECK(jumping.Update(positionAt(500, 0.0), Second + 500 * Ms).jump == 0);
    CHECK(report(jumping, 500, 0.0, -15.0).jump == NetTickClock::MaxJumpTicks);
    // 건너뛴 뒤에는 처음부터 다시 본다.
    CHECK(report(jumping, 510, 0.0, -15.0).jump == 0);

    // 그보다 모자라면 다시 놓으라고 한다.
    NetTickClock lost(settings);
    for (uint64 ms = 0; ms < 500; ms += 10) {
        CHECK(!report(lost, ms, 0.0, -15.1).restart);
    }

    const NetTickAdjustment anew = report(lost, 500, 0.0, -15.1);
    CHECK((anew.restart && anew.jump == 0));

    // 스텝 사이의 자리는 여유가 아니다. 꼭 넷이 모자란 것은 건너뛰지 않는다.
    NetTickClock fraction(settings);
    for (uint64 ms = 0; ms <= 1'000; ms += 10) {
        CHECK(report(fraction, ms, 0.9, -2.5).jump == 0);
    }

    NetTickClock beyond(settings);
    uint32 jump = 0;
    for (uint64 ms = 0; ms <= 500; ms += 10) {
        jump = report(beyond, ms, 0.9, -3.5).jump;
    }

    CHECK(jump == 5);

    // 이른 것은 5초를 본 뒤에야 늦춘다.
    NetTickClock slowing(settings);
    for (uint64 ms = 0; ms < 5'000; ms += 10) {
        CHECK(report(slowing, ms, 0.0, 6.0).scale == 1.0);
    }

    CHECK(math::Abs(report(slowing, 5'000, 0.0, 6.0).scale - 0.99) < 1.0e-9);
}

TEST(NetTickClock_IgnoresWhatItCannotJudge) {
    NetTickClock clock(Settings());
    const NetTickPosition position{.tick = NetTick(500), .fraction = 0.25};
    CHECK(!clock.HasReport());
    clock.OnReport(-9.0, NetTick(500), Second);
    clock.OnReport(-9.0, NetTick{}, Second);
    CHECK(!clock.HasReport());
    const NetTickAdjustment none = clock.Update(position, Second);
    CHECK((none.scale == 1.0 && !none.held && none.jump == 0));

    // 256 tick보다 낡은 것은 보낸 때를 잊었다.
    clock.OnSent(NetTick(500), position, Second);
    clock.OnSent(NetTick(756), {.tick = NetTick(756)}, 2 * Second);
    clock.OnReport(-9.0, NetTick(500), 2 * Second);
    CHECK(!clock.HasReport());
    clock.OnReport(0.0, NetTick(756), 2 * Second);
    CHECK(clock.HasReport());
    CHECK(clock.Update({.tick = NetTick(756)}, 2 * Second).scale > 1.0);
    // 보고가 그치면 낡은 값으로 움직이지 않는다.
    CHECK(clock.Update({.tick = NetTick(780)}, 2 * Second + 400 * Ms).scale == 1.0);
    clock.Clear();
    CHECK(!clock.HasReport());

    // tick의 길이가 바뀌면 잰 것이 뜻을 잃는다. 다른 설정은 그대로 이어 간다.
    clock.OnSent(NetTick(800), {.tick = NetTick(800)}, 3 * Second);
    clock.OnReport(0.0, NetTick(800), 3 * Second);
    NetTickClockSettings changed = Settings();
    changed.margin = 3.0;
    clock.SetSettings(changed);
    CHECK(clock.HasReport());
    CHECK(math::Abs(clock.Update({.tick = NetTick(800)}, 3 * Second).scale - 1.05) < 1.0e-9);
    changed.tickNs *= 2;
    clock.SetSettings(changed);
    CHECK(!clock.HasReport());
}

} // namespace net_tick_clock_tests_file
} // namespace rocks::net::test
