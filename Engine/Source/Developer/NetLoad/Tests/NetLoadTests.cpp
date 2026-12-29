#include <NetLoad/NetLoadRun.h>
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
    desc.crowdActors = 60;
    desc.crowdMovers = 20;
    desc.warmTicks = 30;
    desc.ticks = scene == NetLoadScene::Burst ? 330 : 60;
    return desc;
}

// 네 장면이 모두 돌고, 같은 seed의 두 실행은 같은 평문을 보낸다.
TEST(NetLoad_SameSeedSendsTheSamePlaintext) {
    for (usize index = 0; index < NetLoadSceneCount; ++index) {
        const auto scene = static_cast<NetLoadScene>(index);
#if !ROCKS_WITH_NET_SIMULATION
        if (scene == NetLoadScene::Busy) {
            continue;
        }
#endif

        const NetLoadDesc desc = SmallLoad(scene);
        NetLoadReport first;
        NetLoadReport second;
        REQUIRE(RunNetLoad(rocks::test::ProcessModules(), desc, first));
        REQUIRE(RunNetLoad(rocks::test::ProcessModules(), desc, second));
        CHECK(first.plaintextHash == second.plaintextHash);
        CHECK(first.sentDatagrams == second.sentDatagrams);
        CHECK(first.connections == desc.connections && first.ticks.Size() == desc.ticks);
        CHECK(first.meanScope > 0.0 && first.sentBytes > 0);
        CHECK(first.storeBytes > 0 && first.connectionBytes > 0);
        CHECK(first.totalBytes > first.storeBytes + first.connectionBytes);
    }

    NetLoadDesc other = SmallLoad(NetLoadScene::Steady);
    NetLoadReport first;
    NetLoadReport second;
    REQUIRE(RunNetLoad(rocks::test::ProcessModules(), other, first));
    other.seed = 2;
    REQUIRE(RunNetLoad(rocks::test::ProcessModules(), other, second));
    CHECK(first.plaintextHash != second.plaintextHash);
}

// 재는 것이 보내는 것을 바꾸지 않는다.
TEST(NetLoad_MeasuringLessSendsTheSamePlaintext) {
    NetLoadDesc desc = SmallLoad(NetLoadScene::Steady);
    NetLoadReport measured;
    REQUIRE(RunNetLoad(rocks::test::ProcessModules(), desc, measured));
    const NetLoadSetting settings[] = {{"net.stats.detail", "0"}};
    desc.settings = settings;
    NetLoadReport bare;
    REQUIRE(RunNetLoad(rocks::test::ProcessModules(), desc, bare));
    CHECK(measured.plaintextHash == bare.plaintextHash);

    // 단계의 합은 언제나 있고, 연결마다의 시각은 단계를 낮추면 없다.
    uint64 longest = 0;
    for (const NetLoadTick& tick : measured.ticks) {
        CHECK(tick.network.TotalNs() > 0 && tick.frameNs >= tick.network.TotalNs());
        longest += tick.network.longestConnectionNs;
    }

    CHECK(longest > 0);
    for (const NetLoadTick& tick : bare.ticks) {
        CHECK(tick.network.longestConnectionNs == 0 && tick.network.allocations == 0);
    }
}

TEST(NetLoad_RefusesWrongValues) {
    NetLoadReport report;
    const auto isRefused = [&](const NetLoadDesc& desc) noexcept {
        auto ran = RunNetLoad(rocks::test::ProcessModules(), desc, report);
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
    desc.tickRate = 1;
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

} // namespace net_load_tests_file
