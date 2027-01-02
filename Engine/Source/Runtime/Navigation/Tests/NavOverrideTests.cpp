// 올라온 레벨이 내비게이션 설정을 덮는 시험이다(Docs/Design/Navigation 12.9절 NV12b2): 정책, 시작할
// 때와 플레이 중의 적용, 저장한 데이터와 형상으로 켠 agent 채우기, byte 놓기, 갱신 방식, 편집
// World의 합집합, 네트워크 클라이언트.
#include "NavMapSettingsTestSupport.h"

#include <Base/InitializerList.h>

namespace rocks::test::nav_override_tests_file {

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

MapChoice BothAgents() noexcept {
    MapChoice choice = OnlyAgent("Walker");
    choice.agents[1] = "Runner";
    return choice;
}

MapChoice NoNavigation() noexcept {
    MapChoice choice;
    choice.enabled = false;
    return choice;
}

NavPathQuery AcrossQuery() noexcept {
    return PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0});
}

// name의 agent가 두 바닥 사이를 지나는지다.
bool CrossesAs(AttachFixture& fixture, StringView name) noexcept {
    const NavPathResult path = fixture.Navigation().FindPath(AcrossQuery(), Named(fixture, name));
    return path.result == NavQueryResult::Success && !path.partial;
}

// 기다리는 tile이 없을 때까지 Tick한다.
bool SettleNavigation(AttachFixture& fixture) noexcept {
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

// byte를 넘겨주며 편입한다(압축한 패키지처럼).
bool AdoptOwned(AttachFixture& fixture, Span<const uint8> graph, Span<const uint8> data) noexcept {
    Array<uint8> owned(NavigationAllocator());
    if (!owned.TryAppend(data)) {
        return false;
    }

    LevelAdoptOptions options;
    options.navigationData = LevelNavigationData::Own(Move(owned));
    return !fixture.AdoptGraph(graph, Move(options)).IsNull();
}

} // namespace

TEST(NavOverride_PoliciesCombineBeforePlay) {
    const struct {
        bool navigates;
        NavigationOverridePolicy policy;
        bool walker;
        bool runner;
    } cases[] = {
        {true, NavigationOverridePolicy::Override, false, true},
        {true, NavigationOverridePolicy::Append, true, true},
        {true, NavigationOverridePolicy::Skip, true, false},
        {false, NavigationOverridePolicy::Override, false, true},
        {false, NavigationOverridePolicy::Append, false, true},
        {false, NavigationOverridePolicy::Skip, false, true},
    };
    for (const auto& row : cases) {
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(SetMap(*fixture.world, row.navigates ? OnlyAgent("Walker") : NoNavigation()));
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Runner"), row.policy).IsNull());
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        CHECK(navigation.IsAgentEnabled(0) == row.walker);
        CHECK(navigation.IsAgentEnabled(1) == row.runner);
        CHECK(navigation.AgentNavMesh(0).IsValid() == row.walker);
        CHECK(navigation.AgentNavMesh(1).IsValid() == row.runner);
        // 시작할 때 있던 덮어쓰기는 짓기 전에 적용하므로 한 번만 짓는다.
        CHECK(navigation.BuildCount() == 1u);
        CHECK(Crosses(navigation));
    }
}

TEST(NavOverride_UnknownNamesAreReported) {
    CapturedWarnings warnings("is not a supported agent of the project");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    for (const bool append : {true, false}) {
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(fixture.world->BeginPlay());
        const uint32 before = warnings.Count();
        REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Ghost"),
                               append ? NavigationOverridePolicy::Append
                                      : NavigationOverridePolicy::Override)
                     .IsNull());
        REQUIRE(TickTimes(fixture, 3));
        CHECK(warnings.Count() == before + 1u);
        // 맞는 이름이 없는 설정으로 바꾸면 navigation이 없다(맵 설정과 같다).
        CHECK(fixture.Navigation().HasNavigation() == append);
    }
}

TEST(NavOverride_DefaultAgentFollowsThePolicy) {
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    MapChoice choice;
    choice.defaultAgent = "Runner";
    REQUIRE(!SpawnOverride(*fixture.world, choice, NavigationOverridePolicy::Append).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(navigation.CrowdAgent() == 1u);
    // 이미 있는 기본 agent는 바꾸지 않는다.
    choice.defaultAgent = "Walker";
    REQUIRE(!SpawnOverride(*fixture.world, choice, NavigationOverridePolicy::Append).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(navigation.CrowdAgent() == 1u);
    REQUIRE(!SpawnOverride(*fixture.world, choice, NavigationOverridePolicy::Override).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(navigation.CrowdAgent() == 0u);
    CHECK(navigation.BuildCount() == 1u);
}

TEST(NavOverride_AddedAgentUsesLevelData) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    CapturedWarnings warnings("avigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(SetMap(world, OnlyAgent("Walker")));
    // 같은 자리에 겹친 두 레벨이다.
    const ObjectHandle first = fixture.AdoptLevel(both.View());
    const ObjectHandle second = fixture.AdoptLevel(both.View());
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const uint64 serial = navigation.AgentNavMesh(0).BuildSerial();
    REQUIRE(serial != 0u);

    const ObjectHandle added =
        SpawnOverride(world, OnlyAgent("Runner"), NavigationOverridePolicy::Append);
    REQUIRE(!added.IsNull());
    CHECK(!navigation.IsAgentEnabled(1));
    REQUIRE(TickTimes(fixture, 3));
    CHECK(navigation.IsAgentEnabled(1));
    CHECK(CrossesAs(fixture, "Runner"));
    CHECK(navigation.AgentNavMesh(0).BuildSerial() == serial);
    CHECK(navigation.BuildCount() == 0u);
    CHECK(navigation.AttachedLevelCount() == 2u);
    CHECK(warnings.Count() == 0u);

    // 먼저 들어온 레벨이 내려가도 나중 레벨의 tile이 남고, 모두 내려가면 비어 있다.
    REQUIRE(world.DestroyLevel(first));
    REQUIRE(fixture.Tick());
    CHECK(CrossesAs(fixture, "Runner"));
    CHECK(CrossesAs(fixture, "Walker"));
    REQUIRE(world.DestroyLevel(second));
    REQUIRE(fixture.Tick());
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation.AgentNavMesh(1).TileCount() == 0u);

    // 덮어쓰기가 사라져도 되돌리지 않는다.
    REQUIRE(world.DestroyActor(added));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(navigation.IsAgentEnabled(1));
}

TEST(NavOverride_RemovedBeforeTheTickStillApplies) {
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    const ObjectHandle added =
        SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append);
    REQUIRE(!added.IsNull());
    REQUIRE(fixture.world->DestroyActor(added));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(fixture.Navigation().IsAgentEnabled(1));
    CHECK(CrossesAs(fixture, "Runner"));
}

TEST(NavOverride_AddedAgentIsBuiltOnce) {
    // 형상으로 지은 World에서는 켠 agent만 더 짓고, 다시 짓기가 되풀이되지 않는다.
    for (const char* layer : {WalkerRunnerLayer, DynamicWalkerRunnerLayer}) {
        const bool dynamic = layer == DynamicWalkerRunnerLayer;
        AttachFixture fixture{StringView(layer)};
        REQUIRE(fixture.ready);
        REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
        const ObjectHandle bridge = AddBridge(*fixture.world, WideBridge);
        REQUIRE(!bridge.IsNull());
        REQUIRE(fixture.AddFloors(NarrowBridge));
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        const uint64 serial = navigation.AgentNavMesh(0).BuildSerial();
        REQUIRE(
            !SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
        REQUIRE(TickTimes(fixture, 5));
        CHECK(CrossesAs(fixture, "Runner"));
        CHECK(navigation.AgentNavMesh(0).BuildSerial() == serial);
        CHECK(navigation.BuildCount() == 1u);

        // 켠 뒤의 바뀜은 갱신 방식대로 따라간다.
        REQUIRE(ResizeBridge(*fixture.world, bridge, NarrowBridge));
        REQUIRE(SettleNavigation(fixture));
        CHECK(CrossesAs(fixture, "Runner") == !dynamic);
        CHECK(CrossesAs(fixture, "Walker") == !dynamic);
    }
}

TEST(NavOverride_AddedAgentCoversGeometryAndData) {
    // 형상으로 지은 뒤 데이터 레벨이 얹힌 World에서 켜면 두 영역이 모두 있다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    REQUIRE(fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.BuildCount() == 1u);
    const ObjectHandle level = fixture.AdoptLevel(both.View());
    REQUIRE(!level.IsNull());
    REQUIRE(navigation.AttachedLevelCount() == 1u);
    REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
    REQUIRE(TickTimes(fixture, 5));
    CHECK(navigation.BuildCount() == 1u);
    const NavAgentProperties runner = Named(fixture, "Runner");
    CHECK(navigation.ProjectPoint(FarPoint, Vec3d(50.0, 50.0, 50.0), runner, nullptr));
    CHECK(CrossesAs(fixture, "Runner"));

    // 데이터를 떼면 형상으로 지은 tile이 돌아온다.
    REQUIRE(fixture.world->DestroyLevel(level));
    REQUIRE(fixture.Tick());
    CHECK(navigation.ProjectPoint(Vec3d::Zero(), Vec3d(50.0, 50.0, 50.0), runner, nullptr));
}

TEST(NavOverride_AddedAgentForgetsRemovedLevels) {
    // 데이터를 붙인 레벨의 형상은 형상으로 짓는 tile에 넣지 않는다. 레벨이 내려가면 바닥도 없다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    for (const char* layer : {WalkerRunnerLayer, WalkerRunnerModifiersLayer}) {
        AttachFixture fixture{StringView(layer)};
        REQUIRE(fixture.ready);
        REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
        REQUIRE(fixture.AddFloors(NarrowBridge));
        REQUIRE(fixture.world->BeginPlay());
        const ObjectHandle level = fixture.AdoptLevel(both.View());
        REQUIRE(!level.IsNull());
        REQUIRE(fixture.AddFloors(WideBridge, Vec3d::Zero(), level));
        // 좁은 다리 옆을 건너는 그 레벨의 link도 함께 없어져야 한다.
        auto proxy = fixture.world->SpawnActor<NavLinkProxy>(SpawnParams::At(
            Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(1.0, 1.0, 1.0)), level));
        NavLink link;
        link.left = Vec3d(-250.0, 200.0, 10.0);
        link.right = Vec3d(250.0, 200.0, 10.0);
        link.maxFallDownLength = 0.0;
        REQUIRE(proxy);
        REQUIRE(SetProxyLinks(fixture, proxy.Value(), Span<const NavLink>(&link, 1)));
        REQUIRE(SettleNavigation(fixture));
        REQUIRE(CrossesAs(fixture, "Walker"));
        REQUIRE(
            !SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
        REQUIRE(SettleNavigation(fixture));
        CHECK(CrossesAs(fixture, "Runner"));
        REQUIRE(fixture.world->DestroyLevel(level));
        REQUIRE(SettleNavigation(fixture));
        CHECK(fixture.Navigation().AgentNavMesh(1).TileCount() != 0u);
        CHECK(!CrossesAs(fixture, "Walker"));
        CHECK(!CrossesAs(fixture, "Runner"));
    }
}

TEST(NavOverride_AddedAgentUsesCurrentGeometry) {
    // DynamicModifiersOnly는 시작할 때의 바닥을 지키고, 나중에 켠 agent는 켠 때의 형상으로 짓는다
    // (14.5절).
    AttachFixture fixture{StringView(WalkerRunnerModifiersLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    const ObjectHandle bridge = AddBridge(*fixture.world, WideBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddFloors(NarrowBridge));
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(ResizeBridge(*fixture.world, bridge, NarrowBridge));
    REQUIRE(SettleNavigation(fixture));
    REQUIRE(CrossesAs(fixture, "Walker"));
    REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
    REQUIRE(SettleNavigation(fixture));
    CHECK(!CrossesAs(fixture, "Runner"));
    CHECK(CrossesAs(fixture, "Walker"));
}

TEST(NavOverride_FailedShareKeepsTheOthers) {
    // 켜진 Walker의 몫은 지문이 달라 버려도, 꺼진 Runner의 몫은 켤 때까지 남는다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    AttachFixture fixture{StringView(ChangedWalkerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(!CrossesAs(fixture, "Walker"));
    REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
    REQUIRE(TickTimes(fixture, 3));
    CHECK(CrossesAs(fixture, "Runner"));
    CHECK(!CrossesAs(fixture, "Walker"));
}

TEST(NavOverride_RestartedNavigationFollowsTheWorld) {
    // 꺼져 있던 동안 막힌 다리를 알고, 다시 켠 뒤의 바뀜도 따라간다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    for (const char* layer : {WalkerRunnerModifiersLayer, DynamicWalkerRunnerLayer}) {
        AttachFixture fixture{StringView(layer)};
        REQUIRE(fixture.ready);
        World& world = *fixture.world;
        REQUIRE(fixture.AddFloors(WideBridge));
        if (layer == WalkerRunnerModifiersLayer) {
            REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
        }

        REQUIRE(world.BeginPlay());
        REQUIRE(SettleNavigation(fixture));
        REQUIRE(CrossesAs(fixture, "Walker"));
        REQUIRE(!SpawnOverride(world, NoNavigation(), NavigationOverridePolicy::Override).IsNull());
        REQUIRE(TickTimes(fixture, 2));
        const ObjectHandle hole = fixture.AddHole(Vec3d::Zero());
        REQUIRE(!hole.IsNull());
        REQUIRE(TickTimes(fixture, 2));
        CHECK(!fixture.Navigation().HasNavigation());
        REQUIRE(!SpawnOverride(world, BothAgents(), NavigationOverridePolicy::Override).IsNull());
        REQUIRE(SettleNavigation(fixture));
        CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() != 0u);
        CHECK(!CrossesAs(fixture, "Walker"));
        CHECK(!CrossesAs(fixture, "Runner"));
        REQUIRE(world.DestroyActor(hole));
        REQUIRE(fixture.TickAfterDestroy());
        REQUIRE(SettleNavigation(fixture));
        CHECK(CrossesAs(fixture, "Walker"));
        CHECK(CrossesAs(fixture, "Runner"));
    }
}

TEST(NavOverride_StartsNavigationWhilePlaying) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    for (const bool data : {false, true}) {
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(SetMap(*fixture.world, NoNavigation()));
        if (data) {
            REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
        } else {
            REQUIRE(fixture.AddFloors(WideBridge));
        }

        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        REQUIRE(fixture.Tick());
        CHECK(!navigation.HasNavigation());
        REQUIRE(
            !SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
        REQUIRE(TickTimes(fixture, 3));
        CHECK(navigation.HasNavigation());
        CHECK(CrossesAs(fixture, "Runner"));
        CHECK(!navigation.AgentNavMesh(0).IsValid());
        CHECK(navigation.BuildCount() == (data ? 0u : 1u));
    }
}

TEST(NavOverride_ReleasedBytesAreReported) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    CapturedWarnings warnings("was released before it was needed again");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    for (const bool startsWithBoth : {false, true}) {
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        const Array<uint8> graph = SaveConfiguredMain(fixture, MapChoice{});
        REQUIRE(!graph.IsEmpty());
        REQUIRE(SetMap(*fixture.world, startsWithBoth ? BothAgents() : OnlyAgent("Walker")));
        REQUIRE(AdoptOwned(fixture, graph.View(), both.View()));
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        if (startsWithBoth) {
            // 모두 붙어 byte를 놓았다. 껐다 켜면 채울 데이터가 없다.
            REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Walker"),
                                   NavigationOverridePolicy::Override)
                         .IsNull());
            REQUIRE(fixture.Tick());
            CHECK(!navigation.AgentNavMesh(1).IsValid());
        }

        const uint32 before = warnings.Count();
        REQUIRE(
            !SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
        REQUIRE(TickTimes(fixture, 3));
        CHECK(navigation.IsAgentEnabled(1));
        // 꺼진 agent의 몫은 켤 때까지 쥐고 있다.
        CHECK((navigation.AgentNavMesh(1).TileCount() != 0u) == !startsWithBoth);
        CHECK(warnings.Count() == before + (startsWithBoth ? 1u : 0u));
        CHECK(navigation.BuildCount() == 0u);
        CHECK(CrossesAs(fixture, "Walker"));
    }
}

TEST(NavOverride_TurningEverythingOffAndOnKeepsTheData) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(!SpawnOverride(*fixture.world, NoNavigation(), NavigationOverridePolicy::Override)
                 .IsNull());
    REQUIRE(TickTimes(fixture, 2));
    CHECK(!navigation.HasNavigation());
    CHECK(!navigation.AgentNavMesh(0).IsValid());
    REQUIRE(
        !SpawnOverride(*fixture.world, BothAgents(), NavigationOverridePolicy::Override).IsNull());
    REQUIRE(TickTimes(fixture, 3));
    CHECK(CrossesAs(fixture, "Walker"));
    CHECK(CrossesAs(fixture, "Runner"));
    CHECK(navigation.BuildCount() == 0u);
}

TEST(NavOverride_AddedAgentSeesEarlierModifiers) {
    // 켜기 전에 다리를 막았으면, 저장한 tile이 붙어도 켠 agent는 지나지 못한다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    AttachFixture fixture{StringView(WalkerRunnerModifiersLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.Tick());
    REQUIRE(!fixture.AddHole(Vec3d::Zero()).IsNull());
    REQUIRE(SettleNavigation(fixture));
    CHECK(!CrossesAs(fixture, "Walker"));
    REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Append)
                 .IsNull());
    REQUIRE(SettleNavigation(fixture));
    CHECK(fixture.Navigation().AgentNavMesh(1).TileCount() != 0u);
    CHECK(!CrossesAs(fixture, "Runner"));
    CHECK(!CrossesAs(fixture, "Walker"));
}

TEST(NavOverride_GenerationOnlyStopsWhilePlaying) {
    // 플레이 중에는 갱신을 멈출 수만 있다. 지금 tile은 남는다.
    AttachFixture fixture{StringView(DynamicWalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    const ObjectHandle bridge = AddBridge(*fixture.world, WideBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddFloors(NarrowBridge));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    MapChoice fixed;
    fixed.strictlyStatic = true;
    REQUIRE(!SpawnOverride(*fixture.world, fixed, NavigationOverridePolicy::Override).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(navigation.RuntimeGeneration() == NavRuntimeGeneration::Static);
    CHECK(Crosses(navigation));
    REQUIRE(ResizeBridge(*fixture.world, bridge, NarrowBridge));
    REQUIRE(TickTimes(fixture, 3));
    CHECK(Crosses(navigation));
    CHECK(navigation.BuildCount() == 1u);

    // 다시 따라가게 할 수는 없다. agent는 받는다.
    CapturedWarnings warnings("wants navmesh updates that this world did not start with");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Walker"), NavigationOverridePolicy::Override)
                 .IsNull());
    REQUIRE(fixture.Tick());
    CHECK(warnings.Count() == 1u);
    CHECK(navigation.RuntimeGeneration() == NavRuntimeGeneration::Static);
    CHECK(!navigation.IsAgentEnabled(1));
    CHECK(CrossesAs(fixture, "Walker"));
}

TEST(NavOverride_StoppingKeepsEarlierChanges) {
    // 갱신을 멈추는 덮어쓰기와 같은 프레임에 온 바뀜도 navmesh에 담는다.
    MapChoice fixed;
    fixed.strictlyStatic = true;
    {
        AttachFixture fixture{StringView(DynamicWalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        const ObjectHandle bridge = AddBridge(*fixture.world, NarrowBridge);
        REQUIRE(!bridge.IsNull());
        REQUIRE(fixture.AddFloors(NarrowBridge));
        REQUIRE(fixture.world->BeginPlay());
        REQUIRE(SettleNavigation(fixture));
        CHECK(!CrossesAs(fixture, "Walker"));
        REQUIRE(ResizeBridge(*fixture.world, bridge, WideBridge));
        REQUIRE(!SpawnOverride(*fixture.world, fixed, NavigationOverridePolicy::Override).IsNull());
        REQUIRE(TickTimes(fixture, 2));
        CHECK(fixture.Navigation().RuntimeGeneration() == NavRuntimeGeneration::Static);
        CHECK(CrossesAs(fixture, "Walker"));
        CHECK(CrossesAs(fixture, "Runner"));
    }

    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    AttachFixture fixture{StringView(WalkerRunnerModifiersLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(SettleNavigation(fixture));
    CHECK(CrossesAs(fixture, "Walker"));
    REQUIRE(!fixture.AddHole(Vec3d::Zero()).IsNull());
    REQUIRE(!SpawnOverride(*fixture.world, fixed, NavigationOverridePolicy::Override).IsNull());
    REQUIRE(TickTimes(fixture, 2));
    CHECK(fixture.Navigation().RuntimeGeneration() == NavRuntimeGeneration::Static);
    CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() != 0u);
    CHECK(!CrossesAs(fixture, "Walker"));
    CHECK(!CrossesAs(fixture, "Runner"));
    CHECK(fixture.Navigation().BuildCount() == 0u);
}

TEST(NavOverride_StoppedWorldCanBeRebuilt) {
    // 저장한 데이터가 있는 레벨도 Dynamic World에서는 형상으로 지었다. 멈춘 뒤에도 형상 World다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    AttachFixture fixture{StringView(DynamicWalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(SettleNavigation(fixture));
    MapChoice fixed;
    fixed.strictlyStatic = true;
    REQUIRE(!SpawnOverride(*fixture.world, fixed, NavigationOverridePolicy::Override).IsNull());
    REQUIRE(TickTimes(fixture, 2));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.RuntimeGeneration() == NavRuntimeGeneration::Static);
    CHECK(navigation.AttachedLevelCount() == 0u);
    CHECK(CrossesAs(fixture, "Walker"));
    CHECK(navigation.Rebuild());
    CHECK(navigation.BuildCount() == 2u);
    CHECK(CrossesAs(fixture, "Runner"));
}

TEST(NavOverride_AgentWithoutDataIsBuilt) {
    // 데이터를 쓰던 agent를 끄고, 어느 레벨에도 데이터가 없는 agent를 켜면 형상으로 짓는다.
    const Array<uint8> walker = BridgeData(WideBridge, StringView(WalkerLayer), "Walker");
    REQUIRE(!walker.IsEmpty());
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(!fixture.AdoptLevel(walker.View()).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.BuildCount() == 0u);
    REQUIRE(!SpawnOverride(*fixture.world, OnlyAgent("Runner"), NavigationOverridePolicy::Override)
                 .IsNull());
    REQUIRE(TickTimes(fixture, 3));
    CHECK(!navigation.AgentNavMesh(0).IsValid());
    CHECK(CrossesAs(fixture, "Runner"));
    CHECK(navigation.BuildCount() == 1u);
}

TEST(NavOverride_StoppingInvokerTilesBuildsEverything) {
    AttachFixture fixture{StringView(InvokerModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.UsesActiveTiles());
    REQUIRE(TickTimes(fixture, 2));
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    MapChoice fixed;
    fixed.strictlyStatic = true;
    REQUIRE(!SpawnOverride(*fixture.world, fixed, NavigationOverridePolicy::Override).IsNull());
    REQUIRE(TickTimes(fixture, 2));
    CHECK(!navigation.UsesActiveTiles());
    CHECK(Crosses(navigation));
}

TEST(NavOverride_EditorOnlyAddsAgents) {
    AttachFixture fixture{StringView(WalkerRunnerLayer), WorldKind::Editor};
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(SetMap(world, OnlyAgent("Walker")));
    REQUIRE(fixture.AddFloors(WideBridge));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.Rebuild());

    // navigation을 끄는 덮어쓰기는 저장할 데이터를 줄이지 않는다.
    const ObjectHandle off =
        SpawnOverride(world, NoNavigation(), NavigationOverridePolicy::Override);
    REQUIRE(!off.IsNull());
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 2));
    CHECK(navigation.IsAgentEnabled(0));
    CHECK(navigation.BuildCount() == 1u);

    // 켜는 agent는 기다린 뒤 더해지고, 지우면 빠진다.
    const ObjectHandle runner =
        SpawnOverride(world, OnlyAgent("Runner"), NavigationOverridePolicy::Override);
    REQUIRE(!runner.IsNull());
    REQUIRE(fixture.Tick());
    CHECK(!navigation.IsAgentEnabled(1));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 2));
    CHECK(navigation.IsAgentEnabled(0));
    CHECK(navigation.IsAgentEnabled(1));
    REQUIRE(FinishEditorBuild(navigation));
    CHECK(navigation.AgentNavMesh(0).IsValid());
    CHECK(navigation.AgentNavMesh(1).IsValid());
    CHECK(navigation.BuildCount() == 2u);

    // 필드를 고치면 따라간다.
    auto edit = [&](StringView agent) noexcept {
        NamePool& names = *world.Objects().Names();
        auto edited = world.With<NavigationSettingsOverride>(
            runner, [&](NavigationSettingsOverride& value) noexcept {
                return FillSettings(names, value.settings, OnlyAgent(agent));
            });
        return edited && edited.Value();
    };
    REQUIRE(edit("Walker"));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 3));
    CHECK(!navigation.IsAgentEnabled(1));
    REQUIRE(edit("Runner"));
    // 같은 프레임에 짓고 저장해도 고친 값이다.
    Array<uint8> bytes(NavigationAllocator());
    REQUIRE(FinishEditorBuild(navigation));
    REQUIRE(navigation.ExportLevelData(world.PersistentLevel(), {}, bytes));
    CHECK(navigation.IsAgentEnabled(1));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 3));
    CHECK(navigation.IsAgentEnabled(1));
    REQUIRE(world.DestroyActor(runner));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 3));
    CHECK(navigation.IsAgentEnabled(0));
    CHECK(!navigation.IsAgentEnabled(1));
}

TEST(NavOverride_ClientsNeedThePermission) {
    const struct {
        StringView layer;
        bool loadOnClient;
        bool applies;
    } cases[] = {
        {StringView(), true, false},
        {StringView(), false, false},
        {StringView(ClientNavigationLayer), true, true},
        {StringView(ClientNavigationLayer), false, false},
    };
    for (const auto& row : cases) {
        AttachFixture fixture(row.layer);
        REQUIRE(fixture.ready);
        fixture.world->SetHasAuthority(false);
        REQUIRE(SetMap(*fixture.world, NoNavigation()));
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(!SpawnOverride(*fixture.world, MapChoice{}, NavigationOverridePolicy::Override,
                               row.loadOnClient)
                     .IsNull());
        REQUIRE(fixture.world->BeginPlay());
        CHECK(fixture.Navigation().HasNavigation() == row.applies);
        CHECK(Crosses(fixture.Navigation()) == row.applies);
    }
}

} // namespace rocks::test::nav_override_tests_file
