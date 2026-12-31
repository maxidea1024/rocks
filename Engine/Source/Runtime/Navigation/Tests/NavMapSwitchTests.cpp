// 플레이 중에 같은 World에서 주 맵을 바꾸는 시험이다(Docs/Design/Navigation 12.7.7·12.9절 NV12b3):
// 새 맵의 설정 받기, 앞 맵의 tile 비우기, 갱신 방식 바꾸기, 앞 맵과 함께 사라지는 덮어쓰기.
#include "NavMapSettingsTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::nav_map_switch_tests_file {

using namespace nav_map_settings_test_support;

namespace {

constexpr const char* DynamicWalkerRunnerLayer = R"({
  "Navigation": { "runtimeGeneration": "Dynamic",
                  "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";
// 저장한 데이터의 Walker와 반경이 달라 Runner의 몫만 맞는 프로젝트다.
constexpr const char* ChangedWalkerLayer = R"({
  "Navigation": { "supportedAgents": [ { "name": "Walker", "agent": { "radius": 50 } },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";
const Vec3d FloorExtent(50.0, 50.0, 50.0);

// 첫 맵을 편입하고 게임을 시작한 World다. 두 맵의 Level은 시작하기 전에 저장해 둔다.
struct TwoMaps {
    TwoMaps(const char* layer, const MapChoice& first, const MapChoice& second) noexcept
        : fixture(StringView(layer)) {
        if (!fixture.ready) {
            return;
        }

        firstGraph = SaveConfiguredMain(fixture, first);
        secondGraph = SaveConfiguredMain(fixture, second);
        ready = !firstGraph.IsEmpty() && !secondGraph.IsEmpty();
    }

    bool AdoptFirst(Span<const uint8> data) noexcept {
        main = fixture.AdoptGraph(firstGraph.View(), ConfiguredMainOptions(data));
        return !main.IsNull();
    }

    // 앞 맵을 내린다.
    bool Leave() noexcept {
        return fixture.world->DestroyLevel(main).IsOk() && fixture.TickAfterDestroy();
    }

    bool AdoptSecond(Span<const uint8> data) noexcept {
        main = fixture.AdoptGraph(secondGraph.View(), ConfiguredMainOptions(data));
        return !main.IsNull();
    }

    bool Settle() noexcept {
        for (int i = 0; i < 200; ++i) {
            if (!fixture.Tick()) {
                return false;
            }

            if (i > 1 && fixture.Navigation().PendingTileCount() == 0u) {
                return true;
            }
        }

        return false;
    }

    // name의 agent가 두 바닥 사이를 지나는지다.
    bool CrossesAs(StringView name) noexcept {
        const NavPathResult path = fixture.Navigation().FindPath(
            PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0}), Named(fixture, name));
        return path.result == NavQueryResult::Success && !path.partial;
    }

    // ShiftedLevel에 놓은 바닥에 name의 navmesh가 있는지다.
    bool HasShiftedFloor(StringView name) noexcept {
        return fixture.Navigation()
            .ProjectPoint(ShiftedLevel + Vec3d(FloorCenterX, 0.0, 0.0), FloorExtent,
                          Named(fixture, name), nullptr)
            .IsOk();
    }

    AttachFixture fixture;
    Array<uint8> firstGraph{NavigationAllocator()};
    Array<uint8> secondGraph{NavigationAllocator()};
    ObjectHandle main;
    bool ready = false;
};

} // namespace

TEST(NavMapSwitch_TakesTheNewSettings) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    TwoMaps maps(WalkerRunnerLayer, OnlyAgent("Walker"), OnlyAgent("Runner"));
    REQUIRE(maps.ready);
    REQUIRE(maps.AdoptFirst(both.View()));
    REQUIRE(maps.fixture.world->BeginPlay());
    CHECK(maps.CrossesAs("Walker"));
    NavigationWorldSubsystem& navigation = maps.fixture.Navigation();

    // 앞 맵이 내려간 것만으로는 바꾸지 않는다.
    REQUIRE(maps.Leave());
    CHECK(navigation.IsAgentEnabled(0));
    CHECK(!navigation.IsAgentEnabled(1));
    REQUIRE(maps.AdoptSecond(both.View()));
    CHECK(!navigation.IsAgentEnabled(0));
    CHECK(navigation.IsAgentEnabled(1));
    REQUIRE(TickTimes(maps.fixture, 3));
    CHECK(!navigation.AgentNavMesh(0).IsValid());
    CHECK(maps.CrossesAs("Runner"));
    CHECK(navigation.AttachedLevelCount() == 1u);
    CHECK(navigation.BuildCount() == 0u);
}

TEST(NavMapSwitch_GeometryIsBuiltForTheNewMap) {
    // 데이터가 없는 새 맵은 자기 Actor가 등록된 다음 Tick에 한 번 짓는다. 앞 맵의 바닥은 없다.
    for (const char* layer :
         {WalkerRunnerLayer, WalkerRunnerModifiersLayer, DynamicWalkerRunnerLayer}) {
        TwoMaps maps(layer, MapChoice{}, MapChoice{});
        REQUIRE(maps.ready);
        REQUIRE(maps.AdoptFirst({}));
        REQUIRE(maps.fixture.AddFloors(WideBridge, ShiftedLevel, maps.main));
        REQUIRE(maps.fixture.world->BeginPlay());
        REQUIRE(maps.Settle());
        CHECK(maps.HasShiftedFloor("Walker"));
        NavigationWorldSubsystem& navigation = maps.fixture.Navigation();
        REQUIRE(maps.Leave());
        const uint64 builds = navigation.BuildCount();
        REQUIRE(maps.AdoptSecond({}));
        REQUIRE(maps.fixture.AddFloors(WideBridge, Vec3d::Zero(), maps.main));
        CHECK(navigation.BuildCount() == builds);
        REQUIRE(maps.Settle());
        CHECK(navigation.BuildCount() == builds + 1u);
        CHECK(maps.CrossesAs("Walker"));
        CHECK(maps.CrossesAs("Runner"));
        CHECK(!maps.HasShiftedFloor("Walker"));
        CHECK(!maps.HasShiftedFloor("Runner"));
    }
}

TEST(NavMapSwitch_DataReplacesTheEarlierBuild) {
    // 형상으로 지은 맵에서 데이터가 있는 맵으로 바꾸면 앞 맵의 tile은 비고, 남는 레벨의 형상은
    // 그대로 바닥이 된다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    for (const char* layer : {WalkerRunnerLayer, WalkerRunnerModifiersLayer}) {
        TwoMaps maps(layer, MapChoice{}, MapChoice{});
        REQUIRE(maps.ready);
        REQUIRE(maps.AdoptFirst({}));
        REQUIRE(maps.fixture.AddFloors(WideBridge, ShiftedLevel, maps.main));
        REQUIRE(maps.fixture.world->BeginPlay());
        REQUIRE(maps.Settle());
        REQUIRE(maps.HasShiftedFloor("Walker"));
        REQUIRE(maps.Leave());
        REQUIRE(maps.AdoptSecond(both.View()));
        REQUIRE(maps.Settle());
        CHECK(maps.CrossesAs("Walker"));
        CHECK(maps.CrossesAs("Runner"));
        CHECK(!maps.HasShiftedFloor("Walker"));
        CHECK(maps.fixture.Navigation().BuildCount() == 1u);
    }
}

TEST(NavMapSwitch_GenerationFollowsTheMap) {
    // Dynamic 프로젝트에서 정적인 맵과 실행 중 갱신하는 맵을 오간다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    MapChoice fixed;
    fixed.strictlyStatic = true;
    {
        TwoMaps maps(DynamicWalkerRunnerLayer, fixed, MapChoice{});
        REQUIRE(maps.ready);
        REQUIRE(maps.AdoptFirst(both.View()));
        REQUIRE(maps.fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = maps.fixture.Navigation();
        CHECK(navigation.RuntimeGeneration() == NavRuntimeGeneration::Static);
        CHECK(maps.CrossesAs("Walker"));
        REQUIRE(maps.Leave());
        REQUIRE(maps.AdoptSecond({}));
        REQUIRE(maps.fixture.AddFloors(NarrowBridge, Vec3d::Zero(), maps.main));
        const ObjectHandle bridge = AddBridge(*maps.fixture.world, WideBridge);
        REQUIRE(!bridge.IsNull());
        REQUIRE(maps.Settle());
        CHECK(navigation.RuntimeGeneration() == NavRuntimeGeneration::Dynamic);
        CHECK(navigation.BuildCount() == 1u);
        CHECK(maps.CrossesAs("Walker"));
        // 새 맵의 방식대로 바뀜을 따라간다.
        REQUIRE(ResizeBridge(*maps.fixture.world, bridge, NarrowBridge));
        REQUIRE(maps.Settle());
        CHECK(!maps.CrossesAs("Walker"));
    }

    TwoMaps maps(DynamicWalkerRunnerLayer, MapChoice{}, fixed);
    REQUIRE(maps.ready);
    REQUIRE(maps.AdoptFirst({}));
    REQUIRE(maps.fixture.AddFloors(WideBridge, ShiftedLevel, maps.main));
    REQUIRE(maps.fixture.world->BeginPlay());
    REQUIRE(maps.Settle());
    CHECK(maps.HasShiftedFloor("Walker"));
    REQUIRE(maps.Leave());
    REQUIRE(maps.AdoptSecond(both.View()));
    NavigationWorldSubsystem& navigation = maps.fixture.Navigation();
    CHECK(navigation.RuntimeGeneration() == NavRuntimeGeneration::Static);
    REQUIRE(TickTimes(maps.fixture, 3));
    CHECK(maps.CrossesAs("Walker"));
    CHECK(maps.CrossesAs("Runner"));
    CHECK(!maps.HasShiftedFloor("Walker"));
    CHECK(navigation.BuildCount() == 1u);
}

TEST(NavMapSwitch_OverridesLeaveWithTheirMap) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    // 앞 맵의 덮어쓰기는 사라지고, 남는 레벨(영구 Level)의 덮어쓰기는 새 맵에도 적용한다.
    for (const bool remains : {false, true}) {
        TwoMaps maps(WalkerRunnerLayer, OnlyAgent("Walker"), OnlyAgent("Walker"));
        REQUIRE(maps.ready);
        REQUIRE(maps.AdoptFirst(both.View()));
        REQUIRE(maps.fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = maps.fixture.Navigation();
        REQUIRE(!SpawnOverride(*maps.fixture.world, OnlyAgent("Runner"),
                               NavigationOverridePolicy::Append, false,
                               remains ? ObjectHandle{} : maps.main)
                     .IsNull());
        REQUIRE(TickTimes(maps.fixture, 2));
        CHECK(navigation.IsAgentEnabled(1));
        REQUIRE(maps.Leave());
        CHECK(navigation.IsAgentEnabled(1));
        REQUIRE(maps.AdoptSecond(both.View()));
        REQUIRE(TickTimes(maps.fixture, 3));
        CHECK(navigation.IsAgentEnabled(0));
        CHECK(navigation.IsAgentEnabled(1) == remains);
        CHECK(maps.CrossesAs("Walker"));
        CHECK(navigation.AgentNavMesh(1).IsValid() == remains);
    }
}

TEST(NavMapSwitch_OverrideBetweenMapsIsKept) {
    // 앞 맵이 내려간 뒤, 적용되기 전에 새 맵이 와도 남는 레벨의 덮어쓰기는 잃지 않는다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    TwoMaps maps(WalkerRunnerLayer, OnlyAgent("Walker"), OnlyAgent("Walker"));
    REQUIRE(maps.ready);
    REQUIRE(maps.AdoptFirst(both.View()));
    REQUIRE(maps.fixture.world->BeginPlay());
    REQUIRE(maps.Leave());
    REQUIRE(
        !SpawnOverride(*maps.fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
             .IsNull());
    REQUIRE(maps.AdoptSecond(both.View()));
    REQUIRE(TickTimes(maps.fixture, 3));
    CHECK(maps.CrossesAs("Walker"));
    CHECK(maps.CrossesAs("Runner"));
}

TEST(NavMapSwitch_NewMapTurnsItsDataOnLater) {
    // 새 맵이 고른 Walker의 데이터는 쓸 수 없고, 새 맵에 든 덮어쓰기가 Runner를 켠다. 형상으로 짓지
    // 않고 저장한 데이터를 쓰며, Walker에게 데이터가 없다고 알린다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    CapturedWarnings warnings("has no data for supported agent 'Walker'");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    TwoMaps maps(ChangedWalkerLayer, OnlyAgent("Walker"), OnlyAgent("Walker"));
    REQUIRE(maps.ready);
    REQUIRE(maps.AdoptFirst({}));
    REQUIRE(maps.fixture.AddFloors(WideBridge, ShiftedLevel, maps.main));
    REQUIRE(maps.fixture.world->BeginPlay());
    CHECK(maps.HasShiftedFloor("Walker"));
    REQUIRE(maps.Leave());
    REQUIRE(maps.AdoptSecond(both.View()));
    REQUIRE(!SpawnOverride(*maps.fixture.world, OnlyAgent("Runner"),
                           NavigationOverridePolicy::Append, false, maps.main)
                 .IsNull());
    REQUIRE(TickTimes(maps.fixture, 3));
    NavigationWorldSubsystem& navigation = maps.fixture.Navigation();
    CHECK(maps.CrossesAs("Runner"));
    CHECK(!maps.HasShiftedFloor("Walker"));
    CHECK(navigation.BuildCount() == 1u);
    CHECK(warnings.Count() == 1u);
}

TEST(NavMapSwitch_TurnsNavigationOffAndOn) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    MapChoice none;
    none.enabled = false;
    {
        TwoMaps maps(WalkerRunnerLayer, none, MapChoice{});
        REQUIRE(maps.ready);
        REQUIRE(maps.AdoptFirst(both.View()));
        REQUIRE(maps.fixture.world->BeginPlay());
        REQUIRE(!maps.fixture.Navigation().HasNavigation());
        REQUIRE(maps.Leave());
        REQUIRE(maps.AdoptSecond(both.View()));
        REQUIRE(TickTimes(maps.fixture, 3));
        CHECK(maps.CrossesAs("Walker"));
        CHECK(maps.CrossesAs("Runner"));
        CHECK(maps.fixture.Navigation().BuildCount() == 0u);
    }

    TwoMaps maps(WalkerRunnerLayer, MapChoice{}, none);
    REQUIRE(maps.ready);
    REQUIRE(maps.AdoptFirst(both.View()));
    REQUIRE(maps.fixture.world->BeginPlay());
    REQUIRE(maps.Leave());
    REQUIRE(maps.AdoptSecond(both.View()));
    REQUIRE(TickTimes(maps.fixture, 3));
    CHECK(!maps.fixture.Navigation().HasNavigation());
    CHECK(!maps.fixture.Navigation().AgentNavMesh(0).IsValid());
}

} // namespace rocks::test::nav_map_switch_tests_file
