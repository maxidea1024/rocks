#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetLoad/NetLoadSummary.h>
#include <NetSocket/NetSimulation.h>
#include <TestSupport/Test.h>

// 부하 장면의 시험이다(Docs/Design/GameNetworking 7.34절). 작은 장면으로 돌린다.
using namespace rocks;
using namespace rocks::net;

namespace net_load_tests_file {

NetLoadDesc SmallLoad(NetLoadScene scene) noexcept {
    NetLoadDesc desc;
    desc.scene = scene;
    desc.connections = 4;
    desc.actors = 200;
    desc.movers = 40;
    desc.neighbors = 20;
    desc.burstActors = 50;
    desc.burstLevelActors = 30;
    desc.crowdActors = 60;
    desc.crowdMovers = 20;
    desc.warmTicks = 30;
    desc.ticks = scene == NetLoadScene::Burst ? 330 : 60;
    return desc;
}

Result<void> Run(const NetLoadDesc& desc, NetLoadReport& report) noexcept {
    return RunNetLoad(rocks::test::ProcessModules(), desc, report);
}

// 장면 하나를 두 번 돌린다. 같은 seed면 같은 평문이다. 뒤의 것을 report에 남긴다.
void RunTwice(const NetLoadDesc& desc, NetLoadReport& report) {
    REQUIRE(Run(desc, report));
    const NetLoadTotals first = report.totals;
    REQUIRE(Run(desc, report));
    const NetLoadTotals& second = report.totals;
    CHECK(first.plaintextHash == second.plaintextHash);
    CHECK(first.sentDatagrams == second.sentDatagrams && first.sentBytes == second.sentBytes);
    CHECK(second.connections == desc.connections && report.ticks.Size() == desc.ticks);
    CHECK(second.storeBytes > 0 && second.connectionBytes > 0 && second.objectBytes > 0);
    CHECK(second.totalBytes > second.storeBytes + second.connectionBytes + second.objectBytes);
}

// 접속자마다 둘레의 것을 받는다. 안정된 뒤에는 서버가 할당하지 않는다.
TEST(NetLoad_SteadyFillsTheSurroundings) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    NetLoadDesc desc = SmallLoad(NetLoadScene::Steady);
    desc.warmTicks = 120;
    RunTwice(desc, report);
    const uint64 hash = report.totals.plaintextHash;
    // 가장자리에서 먼 접속자의 둘레에는 걷는 것 20개와 선 것 80개가 있다. 가장자리에서는 적다.
    CHECK(report.totals.meanScope > 45.0 && report.totals.meanScope < 130.0);
    CHECK(report.totals.objectsAtEnd == report.totals.objectsAtStart);
    CHECK(report.totals.connectionTicks == uint64{desc.connections} * desc.ticks);
    CHECK(report.totals.rpcsEnqueued == 0 && report.totals.droppedDatagrams == 0);
    uint64 allocations = 0;
    for (const NetLoadTick& tick : report.ticks) {
        allocations += tick.network.allocations;
    }

    CHECK(allocations == 0);

    // 맵을 두 배로 넓히면 받는 것이 줄고, seed가 다르면 다른 것을 받는다.
    const double scope = report.totals.meanScope;
    desc.mapSide = report.totals.mapSide * 2.0;
    REQUIRE(Run(desc, report));
    CHECK(report.totals.meanScope < scope * 0.6);
    desc.mapSide = 0.0;
    desc.seed = 2;
    REQUIRE(Run(desc, report));
    CHECK(report.totals.plaintextHash != hash);
}

// 많이 만들고 없애는 동안 나머지 절반이 들어오고, 레벨 하나가 올랐다 내려간다.
TEST(NetLoad_BurstSpawnsJoinsAndDestroys) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    const NetLoadDesc desc = SmallLoad(NetLoadScene::Burst);
    RunTwice(desc, report);
    const NetLoadTotals& totals = report.totals;
    CHECK(totals.mostObjects >= totals.objectsAtStart + desc.burstActors + desc.burstLevelActors);
    CHECK(totals.levelsOpened == desc.connections && totals.levelsClosed == desc.connections);
    // 들어온 둘의 Pawn 따위만 남는다.
    CHECK(totals.objectsAtEnd > totals.objectsAtStart);
    CHECK(totals.objectsAtEnd < totals.objectsAtStart + desc.burstActors);
    CHECK(totals.connectionTicks < uint64{desc.connections} * desc.ticks);
    CHECK(totals.connectionTicks > uint64{desc.connections} * desc.ticks / 2);
    CHECK(totals.deferredJudgements == 0);
}

TEST(NetLoad_CrowdGathersEveryone) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    const NetLoadDesc desc = SmallLoad(NetLoadScene::Crowd);
    RunTwice(desc, report);
    CHECK(report.totals.meanScope >= desc.crowdActors);
    CHECK(report.totals.objectsAtStart >= desc.actors + desc.crowdActors);

    // 모인 것은 모두 tick마다 바뀐다. 그것이 없는 장면보다 많이 보낸다.
    const uint64 sent = report.totals.sentBytes;
    REQUIRE(Run(SmallLoad(NetLoadScene::Steady), report));
    CHECK(sent > report.totals.sentBytes);
}

// 속도, 붙은 것, 도는 component가 있다. 그 자리와 속도가 모두 간다.
TEST(NetLoad_MixedMovesPartsAndRiders) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    const NetLoadDesc desc = SmallLoad(NetLoadScene::Mixed);
    RunTwice(desc, report);
    const NetLoadTotals mixed = report.totals;
    CHECK(mixed.objectsAtEnd == mixed.objectsAtStart);
    REQUIRE(Run(SmallLoad(NetLoadScene::Steady), report));
    // 포탑은 탈것의 부분이라 객체의 수는 같다.
    CHECK(mixed.objectsAtStart == report.totals.objectsAtStart);
    CHECK(mixed.sentBytes > report.totals.sentBytes);
    // tick마다 탈것은 자리와 포탑, 걷는 것은 자리와 속도, 도는 것은 자리와 속도가 바뀐다. 가만히
    // 있는 것은 바뀌지 않는다. 모두 worker가 담을 수 있다.
    const uint64 groups = desc.movers / 4;
    CHECK(mixed.fieldsQuantized >= groups * 6 * desc.ticks);
    CHECK(mixed.fieldsShared == mixed.fieldsQuantized);
}

// 접속자마다 서버를 초당 스무 번 부르고, 서버는 그것을 모두 돌린다. tick이 느려도 그렇다.
TEST(NetLoad_UpstreamCallsTheServer) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    NetLoadDesc desc = SmallLoad(NetLoadScene::Upstream);
    for (const uint32 rate : {60U, 10U}) {
        desc.tickRate = rate;
        desc.warmTicks = rate * 2;
        desc.ticks = rate * 4;
        RunTwice(desc, report);
        const NetLoadTotals& totals = report.totals;
        CHECK(totals.rpcsReceived == uint64{desc.connections} * 20 * 4);
        CHECK(totals.rpcsExecuted == totals.rpcsReceived && totals.rpcsEnqueued == 0);
        uint64 allocations = 0;
        for (const NetLoadTick& tick : report.ticks) {
            allocations += tick.network.allocations;
        }

        // 받은 것마다 부를 때까지 둘 기록 하나와 그 인자다.
        CHECK(allocations > 0 && allocations <= totals.rpcsReceived * 2);
    }

    // 부르지 않는 장면의 서버는 받지 않는다.
    REQUIRE(Run(SmallLoad(NetLoadScene::Steady), report));
    CHECK(report.totals.rpcsReceived == 0 && report.totals.rpcsExecuted == 0);
}

#if ROCKS_WITH_NET_SIMULATION
// 접속자마다 초당 RPC가 스무 번이고 절반은 신뢰다. tick이 느려도 그렇다.
TEST(NetLoad_BusyCallsRpcsAndLosesPackets) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    NetLoadDesc desc = SmallLoad(NetLoadScene::Busy);
    for (const uint32 rate : {60U, 10U}) {
        desc.tickRate = rate;
        desc.warmTicks = rate;
        desc.ticks = rate * 4;
        RunTwice(desc, report);
        const uint64 calls = uint64{desc.connections} * 20 * 4;
        const NetLoadTotals& totals = report.totals;
        CHECK(totals.rpcsEnqueued == calls);
        // 앞뒤로 가는 중이던 것만큼 어긋난다.
        const uint64 late = uint64{desc.connections} * 10;
        CHECK(totals.rpcsConfirmed + late >= calls / 2 && totals.rpcsConfirmed <= calls / 2 + late);
        CHECK(totals.rpcsUnreliableSent + late >= calls / 2 &&
              totals.rpcsUnreliableSent <= calls / 2 + late);
        CHECK(totals.droppedDatagrams > 0);
    }

    // 하나라도 정하면 장면의 손실은 쓰지 않는다.
    desc.roundTripMs = 50;
    REQUIRE(Run(desc, report));
    CHECK(report.totals.droppedDatagrams == 0);
}

// 어느 장면에나 망의 조건을 준다. 늦게 확정될수록 더 바뀐 것을 싣는다.
TEST(NetLoad_ConditionsApplyToEveryScene) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    NetLoadDesc desc = SmallLoad(NetLoadScene::Mixed);
    RunTwice(desc, report);
    const NetLoadTotals near = report.totals;
    CHECK(near.droppedDatagrams == 0 && near.recordsSent > 0);
    // 배치의 단위는 일곱이다. 걷는 것과 도는 것은 자리와 회전이 함께 바뀌어 다섯만 빠진다.
    CHECK(near.deltaPartial > 0 && near.deltaUnitsSkipped > near.deltaPartial * 5);
    CHECK(near.deltaUnitsSkipped < near.deltaPartial * 6);
    desc.roundTripMs = 200;
    RunTwice(desc, report);
    CHECK(report.totals.droppedDatagrams == 0);
    CHECK(report.totals.plaintextHash != near.plaintextHash);
    desc.lossPercent = 10;
    RunTwice(desc, report);
    CHECK(report.totals.droppedDatagrams > 0);

    // 끄면 모두 통째로 간다.
    const NetLoadSetting settings[] = {{"net.delta.enabled", "false"}};
    desc.settings = settings;
    RunTwice(desc, report);
    CHECK(report.totals.deltaPartial == 0 && report.totals.deltaUnitsSkipped == 0);
    CHECK(report.totals.deltaWhole > 0);
}
#endif

// 재는 것이 보내는 것을 바꾸지 않는다.
TEST(NetLoad_MeasuringLessSendsTheSamePlaintext) {
    SystemAllocator allocator;
    NetLoadDesc desc = SmallLoad(NetLoadScene::Steady);
    NetLoadReport measured(allocator);
    REQUIRE(Run(desc, measured));
    const NetLoadSetting settings[] = {{"net.stats.detail", "0"}};
    desc.settings = settings;
    NetLoadReport bare(allocator);
    REQUIRE(Run(desc, bare));
    CHECK(measured.totals.plaintextHash == bare.totals.plaintextHash);

    // 단계의 합은 언제나 있고, 연결마다의 시각은 단계를 낮추면 없다.
    for (const NetLoadTick& tick : measured.ticks) {
        const NetStageTimes& times = tick.network;
        CHECK(times.TotalNs() > 0 && tick.frameNs >= times.TotalNs());
        CHECK(times.longestConnectionNs > 0);
        CHECK(times.longestConnectionNs <= times.ElapsedNs(NetStage::SendWrite));
    }

    for (const NetLoadTick& tick : bare.ticks) {
        CHECK(tick.network.longestConnectionNs == 0 && tick.network.allocations == 0);
    }

    auto detailed = TrySummarize(desc, measured);
    auto plain = TrySummarize(desc, bare);
    REQUIRE(detailed && plain);
    CHECK(detailed.Value().isDetailed && !plain.Value().isDetailed);
}

TEST(NetLoad_RefusesWrongValues) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    const auto isRefused = [&](const NetLoadDesc& desc) noexcept {
        auto ran = Run(desc, report);
        return !ran && ran.Error() == ErrorCode::InvalidArgument;
    };
    NetLoadDesc desc = SmallLoad(NetLoadScene::Steady);
    desc.connections = 0;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Steady);
    desc.movers = desc.actors + 1;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Steady);
    desc.neighbors = 0;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Steady);
    desc.mapSide = -1.0;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Steady);
    desc.tickRate = 1;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Steady);
    desc.roundTripMs = 2001;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Steady);
    desc.lossPercent = 91;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Crowd);
    desc.crowdMovers = desc.crowdActors + 1;
    CHECK(isRefused(desc));
    desc = SmallLoad(NetLoadScene::Burst);
    desc.ticks = 300;
    CHECK(isRefused(desc));
}

TEST(NetLoad_SpreadOfValues) {
    CHECK(SpreadOf({}).most == 0.0 && SpreadOf({}).mean == 0.0);
    double one[] = {7.0};
    const NetLoadSpread single = SpreadOf(one);
    CHECK(single.mean == 7.0 && single.median == 7.0 && single.p99 == 7.0 && single.most == 7.0);

    // 뒤섞은 1–200이다.
    double values[200];
    for (usize index = 0; index < 200; ++index) {
        values[index] = static_cast<double>((index * 77) % 200 + 1);
    }

    const NetLoadSpread spread = SpreadOf(values);
    CHECK(spread.mean == 100.5 && spread.median == 101.0);
    CHECK(spread.p99 == 198.0 && spread.most == 200.0);
}

// 시간은 ms로, 있으면 안 되는 것은 센다.
TEST(NetLoad_SummaryCountsTheFaults) {
    SystemAllocator allocator;
    NetLoadReport report(allocator);
    NetLoadDesc desc;
    desc.tickRate = 50; // 한 tick이 20 ms다
    for (uint32 index = 0; index < 4; ++index) {
        NetLoadTick tick;
        tick.network.elapsedNs[static_cast<usize>(NetStage::SendWrite)] = (index + 1) * 1'000'000;
        tick.network.elapsedNs[static_cast<usize>(NetStage::SendJudge)] = 1'000'000;
        tick.network.longestConnectionNs = 500'000;
        tick.network.allocations = index == 1 ? 3 : 0;
        tick.frameNs = index == 3 ? 20'000'001 : 20'000'000;
        REQUIRE(report.ticks.TryPushBack(tick));
    }

    report.ticks[2].network.elapsedNs[static_cast<usize>(NetStage::ReceiveSocket)] = 30'000'000;
    report.totals.sentBytes = 1'000;
    report.totals.connectionTicks = 100; // 연결 하나로 2초다
    report.totals.totalBytes = 3 << 20;
    report.totals.mostStarved = 2;
    auto made = TrySummarize(desc, report);
    REQUIRE(made);
    const NetLoadSummary& summary = made.Value();
    CHECK(summary.network.most == 34.0 && summary.network.median == 5.0);
    CHECK(summary.stages[static_cast<usize>(NetStage::SendWrite)].mean == 2.5);
    CHECK(summary.longest.most == 0.5 && summary.isDetailed);
    CHECK(summary.faults.allocations == 3.0 && summary.faults.starved == 2.0);
    CHECK(summary.faults.networkOverruns == 1.0 && summary.faults.frameOverruns == 1.0);
    CHECK(summary.bytesPerSecond == 500.0 && summary.totalMiB == 3.0);
}

// 값은 가운데 것이지만, 있으면 안 되는 것은 한 번만 있어도 남는다.
TEST(NetLoad_OneBadRunFailsTheGoal) {
    NetLoadSummary runs[3];
    const double p99[] = {3.0, 9.0, 2.0};
    for (usize run = 0; run < 3; ++run) {
        runs[run].network.p99 = p99[run];
        runs[run].totalMiB = 100.0 + static_cast<double>(run);
        runs[run].isDetailed = true;
    }

    NetLoadSummary all = CombineRuns(runs);
    CHECK(all.network.p99 == 3.0 && all.totalMiB == 101.0 && all.isDetailed);
    CHECK(JudgeSteady(all) == NetLoadGoal::Met);

    constexpr double NetLoadFaults::* Faults[] = {
        &NetLoadFaults::allocations,
        &NetLoadFaults::networkOverruns,
        &NetLoadFaults::frameOverruns,
        &NetLoadFaults::starved,
    };
    for (double NetLoadFaults::* fault : Faults) {
        runs[2].faults.*fault = 1.0;
        CHECK(JudgeSteady(CombineRuns(runs)) == NetLoadGoal::NotMet);
        runs[2].faults.*fault = 0.0;
    }

    all.network.p99 = NetLoadGoalMs + 0.1;
    CHECK(JudgeSteady(all) == NetLoadGoal::NotMet);
    all.network.p99 = NetLoadGoalMs;
    all.totalMiB = NetLoadGoalMiB + 0.1;
    CHECK(JudgeSteady(all) == NetLoadGoal::NotMet);
    runs[1].isDetailed = false;
    CHECK(JudgeSteady(CombineRuns(runs)) == NetLoadGoal::NotMeasured);
}

} // namespace net_load_tests_file
