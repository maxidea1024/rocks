#include <TestSupport/Test.h>
#include <NetPrediction/NetPredictionPlan.h>

// 어느 tick을 견주고 얼마나 다시 돌릴지의 시험이다(Docs/Design/GameNetworking 9.22·9.24절).
namespace rocks::net::test {
namespace net_prediction_plan_tests_file {

constexpr uint8 Version = 3;

NetControlReport Report(uint64 tick, bool isComplete = true, uint8 version = Version) noexcept {
    return {.tick = NetTick(tick), .version = version, .isComplete = isComplete};
}

bool Compares(NetPredictionPlan& plan, uint64 tick, uint64 predicted = 0) noexcept {
    return plan.ShouldCompare(Report(tick), Version, NetTick(predicted));
}

TEST(NetPredictionPlan_ComparesEachReportOnce) {
    NetPredictionPlan plan;
    CHECK(!Compares(plan, 10)); // 아직 돌린 것이 없다
    CHECK((plan.Begin(NetTick(10)) == 0 && plan.Begin(NetTick(11)) == 0));
    CHECK((plan.Begin(NetTick(12)) == 0 && plan.Newest() == NetTick(12)));
    CHECK(!plan.ShouldCompare({}, 0, {}));
    CHECK(!Compares(plan, 9)); // 이쪽이 시작하기 앞이다
    CHECK(Compares(plan, 10));
    CHECK(Compares(plan, 10)); // 답을 말할 때까지 그대로다
    plan.NoteMatched(NetTick(10));
    CHECK((!Compares(plan, 10) && Compares(plan, 11)));
    CHECK(plan.Counts().matched == 1);
    CHECK((plan.Counts().incomplete == 0 && plan.Counts().corrections == 0));
}

// 덜 온 상태와 더 나중의 상태는 버린다. 구성이 아직 맞지 않은 것은 기다린다.
TEST(NetPredictionPlan_PassesOverWhatCannotBeCompared) {
    NetPredictionPlan plan;
    (void)plan.Begin(NetTick(10));
    (void)plan.Begin(NetTick(11));
    (void)plan.Begin(NetTick(12));
    CHECK(!plan.ShouldCompare(Report(10, false), Version, {}));
    CHECK((!Compares(plan, 10) && plan.Counts().incomplete == 1));
    CHECK((!Compares(plan, 11, 12) && plan.Counts().incomplete == 2));
    CHECK(!plan.ShouldCompare(Report(12, true, Version + 1), Version, {}));
    CHECK((Compares(plan, 12, 12) && plan.Counts().incomplete == 2));
}

TEST(NetPredictionPlan_ChoosesHowFarToRunAgain) {
    NetPredictionPlan plan;
    plan.SetSettings({.maxResimTicks = 5});
    for (uint64 tick = 10; tick <= 30; ++tick) {
        (void)plan.Begin(NetTick(tick));
    }

    CHECK(plan.RepairFor(NetTick(31)) == NetPredictionRepair::Place);
    CHECK(plan.RepairFor(NetTick(30)) == NetPredictionRepair::Place);
    CHECK(plan.RepairFor(NetTick(29)) == NetPredictionRepair::Rerun);
    CHECK(plan.RepairFor(NetTick(25)) == NetPredictionRepair::Rerun);
    CHECK(plan.RepairFor(NetTick(24)) == NetPredictionRepair::Snap);
    plan.NoteRepaired(NetTick(25), NetPredictionRepair::Rerun, 5);
    CHECK((plan.Counts().corrections == 1 && plan.Counts().resimTicks == 5));
    CHECK((plan.Counts().snaps == 0 && Compares(plan, 26)));

    // 그대로 두고 이어 가면 그 앞에 예측한 것은 쓸모없다.
    plan.NoteRepaired(NetTick(26), NetPredictionRepair::Snap, 0);
    CHECK((plan.Counts().corrections == 2 && plan.Counts().snaps == 1));
    CHECK(!Compares(plan, 30));
    (void)plan.Begin(NetTick(31));
    CHECK(Compares(plan, 31));

    plan.SetSettings({.maxResimTicks = 100'000});
    CHECK(plan.RepairFor(NetTick(1)) == NetPredictionRepair::Rerun);
    for (uint64 tick = 32; tick <= 200; ++tick) {
        (void)plan.Begin(NetTick(tick));
    }

    CHECK(plan.RepairFor(NetTick(200 - NetPredictionPlan::MostResimTicks)) ==
          NetPredictionRepair::Rerun);
    CHECK(plan.RepairFor(NetTick(199 - NetPredictionPlan::MostResimTicks)) ==
          NetPredictionRepair::Snap);
}

TEST(NetPredictionPlan_FillsTheTicksTheClockPassedOver) {
    NetPredictionPlan plan;
    plan.SetSettings({.maxResimTicks = 5});
    CHECK(plan.Begin(NetTick(100)) == 0);
    CHECK((plan.Begin(NetTick(104)) == 3 && plan.Counts().filledTicks == 3));
    CHECK(Compares(plan, 101));
    CHECK((plan.Begin(NetTick(110)) == 5 && plan.Counts().snaps == 0));
    // 너무 많이 벌어지면 잇지 않는다.
    CHECK((plan.Begin(NetTick(117)) == 0 && plan.Counts().snaps == 1));
    CHECK(plan.Counts().filledTicks == 8);
    CHECK((!Compares(plan, 116) && Compares(plan, 117)));
    plan.NoteMatched(NetTick(117));
    // 시계가 뒤로 가면 거기서 다시 시작한다.
    CHECK((plan.Begin(NetTick(50)) == 0 && plan.Newest() == NetTick(50)));
    CHECK(plan.Begin(NetTick(51)) == 0);
}

TEST(NetPredictionPlan_SkipsWhenItTookTooLong) {
    constexpr uint64 Ms = 1'000'000;
    NetPredictionPlan plan;
    plan.SetSettings({.budgetMs = 4});
    for (uint64 tick = 1; tick <= 40; ++tick) {
        (void)plan.Begin(NetTick(tick));
    }

    auto countSkips = [&, tick = uint64{1}](uint64 elapsedNs) mutable noexcept {
        plan.NoteCost(elapsedNs);
        const uint64 before = plan.Counts().skipped;
        while (!Compares(plan, tick)) {
            ++tick;
        }

        plan.NoteMatched(NetTick(tick++));
        return plan.Counts().skipped - before;
    };
    CHECK(countSkips(4 * Ms) == 0);
    CHECK(countSkips(4 * Ms + 1) == 1);
    CHECK(countSkips(8 * Ms) == 1);
    CHECK(countSkips(8 * Ms + 1) == 2);
    CHECK(countSkips(1'000 * Ms) == NetPredictionPlan::MostSkips);
    CHECK(countSkips(Ms) == 0);
    plan.SetSettings({.budgetMs = 0});
    CHECK(countSkips(1'000 * Ms) == 0);
}

} // namespace net_prediction_plan_tests_file
} // namespace rocks::net::test
