#include <NetPrediction/NetInputTiming.h>
#include <TestSupport/Test.h>

// 서버가 입력의 여유를 재는 것의 시험이다(Docs/Design/GameNetworking 9.18절).
namespace rocks::net::test {
namespace net_input_timing_tests_file {

namespace {

constexpr uint64 TickNs = 10'000'000;
constexpr uint64 WindowNs = 250'000'000;
constexpr uint64 Base = 5'000'000'000;

bool Near(double actual, double expected) noexcept {
    return actual - expected < 1.0e-6 && expected - actual < 1.0e-6;
}

// 지금 창의 여유가 이 tick의 이 값인지다.
bool IsSmallest(const NetInputTiming& timing, uint64 nowNs, double margin, uint64 tick) noexcept {
    const NetRecentMinimum::Entry* found = timing.Smallest(nowNs);
    return found != nullptr && Near(found->value, margin) && found->tick == NetTick(tick);
}

} // namespace

TEST(NetRecentMinimum_ForgetsWhatIsOlderThanTheWindow) {
    NetRecentMinimum recent(800);
    CHECK(recent.Find(0) == nullptr);
    recent.Add(3.0, NetTick(1), 1'000);
    recent.Add(5.0, NetTick(2), 1'050);
    recent.Add(4.0, NetTick(3), 1'300);
    REQUIRE(recent.Find(1'300) != nullptr);
    CHECK((recent.Find(1'300)->value == 3.0 && recent.Find(1'300)->tick == NetTick(1)));
    // 1,000–1,099의 칸은 여덟 칸 뒤에 나간다.
    CHECK(recent.Find(1'799)->value == 3.0);
    CHECK((recent.Find(1'800)->value == 4.0 && recent.Find(1'800)->tick == NetTick(3)));
    CHECK(recent.Find(2'100) == nullptr);
    // 같은 자리를 다시 쓰면 옛 값과 견주지 않는다.
    recent.Add(9.0, NetTick(4), 2'150);
    CHECK(recent.Find(2'150)->value == 9.0);
    recent.Clear();
    CHECK(recent.Find(2'150) == nullptr);

    NetRecentMinimum smallest(0);
    smallest.Add(1.0, NetTick(1), 7);
    CHECK((smallest.Find(7) != nullptr && smallest.Find(15) == nullptr));
}

TEST(NetInputTiming_MeasuresUntilTheTickReallyRuns) {
    NetInputTiming timing(TickNs, WindowNs);
    timing.Start(NetTick(100));
    CHECK((timing.LastRun() == NetTick(100) && timing.Smallest(Base) == nullptr));
    CHECK(timing.Arrive(NetTick(102), Base) == NetInputArrival::Waiting);
    CHECK(timing.Arrive(NetTick(101), Base) == NetInputArrival::Waiting);
    // 기다리는 동안은 아직 모른다.
    CHECK(timing.Smallest(Base) == nullptr);
    CHECK(timing.Run(NetTick(101), Base + TickNs / 2));
    CHECK(IsSmallest(timing, Base + TickNs / 2, 0.5, 101));
    // 서버가 밀려 늦게 돌면 여유도 그만큼 길다.
    CHECK(timing.Run(NetTick(102), Base + 4 * TickNs));
    CHECK(IsSmallest(timing, Base + 4 * TickNs, 0.5, 101));
    timing.ClearMargins();
    CHECK(timing.Smallest(Base + 4 * TickNs) == nullptr);

    // 수신을 시작한 뒤의 시각을 가져도 같은 frame이면 늦지 않았다.
    CHECK(timing.Arrive(NetTick(103), Base + 5 * TickNs + TickNs / 2) == NetInputArrival::Waiting);
    CHECK(timing.Run(NetTick(103), Base + 5 * TickNs));
    CHECK(IsSmallest(timing, Base + 5 * TickNs, 0.0, 103));
    CHECK(timing.GapCount() == 0);
}

TEST(NetInputTiming_LateInputsAreNegativeOnce) {
    NetInputTiming timing(TickNs, WindowNs);
    timing.Start(NetTick(100));
    CHECK(!timing.Run(NetTick(101), Base));
    CHECK(!timing.Run(NetTick(102), Base + TickNs));
    CHECK(timing.Smallest(Base + TickNs) == nullptr);
    CHECK(timing.Arrive(NetTick(101), Base + 3 * TickNs) == NetInputArrival::Late);
    CHECK(IsSmallest(timing, Base + 3 * TickNs, -3.0, 101));
    timing.ClearMargins();
    // 겹쳐 온 사본은 재지 않는다.
    CHECK(timing.Arrive(NetTick(101), Base + 9 * TickNs) == NetInputArrival::Duplicate);
    CHECK(timing.Smallest(Base + 9 * TickNs) == nullptr);

    // 제때 쓴 것의 사본도 마찬가지다.
    CHECK(timing.Arrive(NetTick(103), Base + 9 * TickNs) == NetInputArrival::Waiting);
    CHECK(timing.Arrive(NetTick(103), Base + 9 * TickNs + 1) == NetInputArrival::Duplicate);
    CHECK(timing.Run(NetTick(103), Base + 10 * TickNs));
    CHECK(timing.Arrive(NetTick(103), Base + 11 * TickNs) == NetInputArrival::Duplicate);
    CHECK(IsSmallest(timing, Base + 11 * TickNs, 1.0, 103));

    // 시작하기 전의 tick은 돌린 시각을 몰라 수로 센다.
    timing.Start(NetTick(200));
    CHECK(timing.Arrive(NetTick(195), Base) == NetInputArrival::Late);
    CHECK(IsSmallest(timing, Base, -5.0, 195));
    CHECK(timing.Arrive(NetTick(200), Base) == NetInputArrival::Late);

    // 적어 둔 것보다 낡았다.
    timing.Start(NetTick(200));
    CHECK(timing.Arrive(NetTick(137), Base) == NetInputArrival::Late);
    CHECK(IsSmallest(timing, Base, -63.0, 137));
    CHECK(timing.Arrive(NetTick(136), Base) == NetInputArrival::TooLate);
    CHECK(IsSmallest(timing, Base, -64.0, 136));
    timing.Start(NetTick(200));
    CHECK(timing.Arrive(NetTick(1), Base) == NetInputArrival::TooLate);
    CHECK(IsSmallest(timing, Base, -64.0, 1));
}

// 버리는 것도 알려야 클라이언트가 늦춘다.
TEST(NetInputTiming_ReportsInputsItCannotKeep) {
    NetInputTiming timing(TickNs, WindowNs);
    timing.Start(NetTick(100));
    CHECK(timing.Arrive(NetTick(116), Base) == NetInputArrival::Waiting);
    CHECK(timing.Arrive(NetTick(117), Base) == NetInputArrival::TooEarly);
    CHECK(IsSmallest(timing, Base, 16.0, 117));
    CHECK(timing.Arrive(NetTick(100'000), Base + WindowNs * 2) == NetInputArrival::TooEarly);
    CHECK(IsSmallest(timing, Base + WindowNs * 2, 64.0, 100'000));
    // 너무 이르던 것이 다시 오면 그때는 받는다.
    CHECK(!timing.Run(NetTick(101), Base));
    CHECK(timing.Arrive(NetTick(117), Base) == NetInputArrival::Waiting);
}

TEST(NetInputTiming_CountsGapsOnlyBehindANewerInput) {
    NetInputTiming timing(TickNs, WindowNs);
    timing.Start(NetTick(100));
    CHECK(timing.Arrive(NetTick(101), Base) == NetInputArrival::Waiting);
    CHECK(timing.Arrive(NetTick(103), Base) == NetInputArrival::Waiting);
    CHECK(timing.Run(NetTick(101), Base));
    CHECK(!timing.Run(NetTick(102), Base));
    CHECK(timing.GapCount() == 1);
    CHECK(timing.Run(NetTick(103), Base));
    // 통째로 늦은 것은 시계의 몫이다.
    CHECK(!timing.Run(NetTick(104), Base));
    CHECK(timing.GapCount() == 1);
    timing.Start(NetTick(104));
    CHECK(timing.GapCount() == 0);
}

// 아주 늦은 것이 기다리는 입력의 칸을 지우지 않는다.
TEST(NetInputTiming_StaleInputsDoNotEraseWaitingOnes) {
    NetInputTiming timing(TickNs, WindowNs);
    timing.Start(NetTick(200));
    for (uint64 tick = 201; tick <= 216; ++tick) {
        CHECK(timing.Arrive(NetTick(tick), Base) == NetInputArrival::Waiting);
    }

    for (uint64 tick = 1; tick <= 200; ++tick) {
        CHECK(timing.Arrive(NetTick(tick), Base) ==
              (tick <= 136 ? NetInputArrival::TooLate : NetInputArrival::Late));
    }

    for (uint64 tick = 201; tick <= 216; ++tick) {
        CHECK(timing.Run(NetTick(tick), Base));
    }

    CHECK(timing.GapCount() == 0);
}

// 칸을 돌려 쓴다.
TEST(NetInputTiming_ReusesItsEntries) {
    NetInputTiming timing(TickNs, WindowNs);
    timing.Start(NetTick(100));
    for (uint64 tick = 101; tick < 400; ++tick) {
        const uint64 now = Base + tick * TickNs;
        CHECK(timing.Arrive(NetTick(tick), now - TickNs * 2) == NetInputArrival::Waiting);
        CHECK(timing.Run(NetTick(tick), now));
        REQUIRE(timing.Smallest(now) != nullptr);
        CHECK(Near(timing.Smallest(now)->value, 2.0));
    }

    CHECK(timing.GapCount() == 0);
    timing.SetTickNs(TickNs * 2);
    timing.ClearMargins();
    CHECK(timing.Arrive(NetTick(400), Base) == NetInputArrival::Waiting);
    CHECK(timing.Run(NetTick(400), Base + TickNs * 2));
    CHECK(IsSmallest(timing, Base + TickNs * 2, 1.0, 400));
}

} // namespace net_input_timing_tests_file
} // namespace rocks::net::test
