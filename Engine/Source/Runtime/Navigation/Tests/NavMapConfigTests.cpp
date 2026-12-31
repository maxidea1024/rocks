// 맵별 내비게이션 설정 시험이다(Docs/Design/Navigation 12.9절 NV12a): 맵이 고른 agent만 짓고
// 저장하기, navigation이 없는 World, 게임 중 고정, 기본 agent, 네트워크 클라이언트, 편집 중 바꾸기,
// 주 Level이 가져온 설정으로 레벨 데이터 붙이기, crowd의 agent.
#include "NavCrowdWorldTestSupport.h"
#include "NavLevelAttachFixture.h"

#include <Base/InitializerList.h>
#include <World/Navigation/WorldNavigationSettings.generated.h>
#include <World/Navigation/WorldNavigationSettings.h>

namespace rocks::test::nav_map_config_tests_file {

using namespace nav_level_attach_fixture;
namespace crowd_test = nav_crowd_world_test_support;

namespace {

// 편집 World가 맵 설정 바뀜을 적용하기까지(0.5초)보다 긴 Tick 수다.
constexpr int SettingsDelayTicks = 32;
// 경계 상자 안에 드는 작은 경계 volume 배율이다(기본 반 크기 100 → 200 × 200 × 200).
const Vec3d InnerVolumeScale(1.0, 1.0, 1.0);
constexpr const char* ClientNavigationLayer =
    R"({ "Navigation": { "allowClientSideNavigation": true } })";
constexpr const char* WalkerRunnerModifiersLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly",
                  "supportedAgents": [ { "name": "Walker" },
                                       { "name": "Runner", "agent": { "radius": 60 } } ] }
})";
// 넓은 바닥 전체를 덮는 구멍 배율이다.
const Vec3d WideHoleScale(32.0, 32.0, 3.0);
constexpr AssetId ConfiguredMap{Guid{LevelAssetHigh, 200}};

// 맵 WorldSettings::navigation에 쓸 값이다. 빈 agent 이름은 쓰지 않는다.
struct MapChoice {
    bool enabled = true;
    StringView agents[2];
    StringView defaultAgent;
    bool strictlyStatic = false;
    bool createOnClient = true;
};

MapChoice OnlyAgent(StringView name) noexcept {
    MapChoice choice;
    choice.agents[0] = name;
    return choice;
}

bool WriteChoice(World& world, ObjectHandle settings, const MapChoice& choice) noexcept {
    NamePool& names = *world.Objects().Names();
    auto written = world.With<WorldSettings>(settings, [&](WorldSettings& value) noexcept {
        WorldNavigationSettings& navigation = value.navigation;
        navigation.enabled = choice.enabled;
        navigation.strictlyStatic = choice.strictlyStatic;
        navigation.createOnClient = choice.createOnClient;
        navigation.supportedAgents.Clear();
        navigation.defaultAgent = Name();
        for (const StringView& agent : choice.agents) {
            if (agent.IsEmpty()) {
                continue;
            }

            auto name = names.TryIntern(agent);
            if (!name || !navigation.supportedAgents.TryPushBack(name.Value())) {
                return false;
            }
        }

        if (!choice.defaultAgent.IsEmpty()) {
            auto name = names.TryIntern(choice.defaultAgent);
            if (!name) {
                return false;
            }

            navigation.defaultAgent = name.Value();
        }

        return true;
    });
    return written && written.Value();
}

// 영구 Level의 WorldSettings다. 없으면 만든다.
ObjectHandle MapSettingsOf(World& world) noexcept {
    const ObjectHandle found = world.LevelWorldSettings(world.PersistentLevel());
    if (!found.IsNull()) {
        return found;
    }

    auto spawned = world.SpawnActor<WorldSettings>();
    return spawned ? spawned.Value() : ObjectHandle{};
}

bool SetMap(World& world, const MapChoice& choice) noexcept {
    const ObjectHandle settings = MapSettingsOf(world);
    return !settings.IsNull() && WriteChoice(world, settings, choice);
}

NavAgentProperties Sized(float radius, float height) noexcept {
    NavAgentProperties properties;
    properties.radius = radius;
    properties.height = height;
    return properties;
}

NavAgentProperties Named(AttachFixture& fixture, StringView name) noexcept {
    NavAgentProperties properties = Sized(10.0f, 90.0f);
    if (auto interned = fixture.settings.names.TryIntern(name)) {
        properties.preferredAgent = interned.Value();
    }

    return properties;
}

// 바닥 사이 다리로 쓸 상자다. 크기를 바꿀 수 있게 component를 돌려준다.
ObjectHandle AddBridge(World& world, double halfY) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return {};
    }

    auto box = world.AddComponent<BoxComponent>(actor.Value());
    if (!box) {
        return {};
    }

    auto placed = world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, -SlabHalfZ)).IsOk() &&
               value.SetBoxExtent(Vec3d(BridgeHalfX, halfY, SlabHalfZ)).IsOk();
    });
    return placed && placed.Value() ? box.Value() : ObjectHandle{};
}

bool ResizeBridge(World& world, ObjectHandle bridge, double halfY) noexcept {
    auto resized = world.With<BoxComponent>(bridge, [&](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(BridgeHalfX, halfY, SlabHalfZ)).IsOk();
    });
    return resized && resized.Value();
}

bool TickTimes(AttachFixture& fixture, int count) noexcept {
    for (int i = 0; i < count; ++i) {
        if (!fixture.Tick()) {
            return false;
        }
    }

    return true;
}

// 데이터에 든 agent 이름이 정확히 expected 하나인지다.
bool HoldsOnly(Span<const uint8> data, StringView expected) noexcept {
    Result<NavLevelData> opened = NavLevelData::Open(data);
    if (!opened || opened.Value().Agents().Size() != 1u) {
        return false;
    }

    const StringView name = opened.Value().Agents()[0].name;
    return name.ByteCount() == expected.ByteCount() &&
           memcmp(name.Data(), expected.Data(), expected.ByteCount()) == 0;
}

// Walker와 Runner의 tile이 모두 든 다리 장면의 레벨 데이터다. 실패하면 비어 있다.
Array<uint8> BothAgentsData() noexcept {
    Array<uint8> none(NavigationAllocator());
    AttachFixture source{StringView(WalkerRunnerLayer)};
    if (!source.ready || !source.AddFloors(WideBridge) || !source.world->BeginPlay()) {
        return none;
    }

    NavLevelDataWriter writer;
    const Box<double> boxes[] = {FloorsBox};
    NamePool* const names = source.world->Objects().Names();
    if (!writer.AddAgent(source.Navigation().AgentNavMesh(0), "Walker", boxes, names) ||
        !writer.AddAgent(source.Navigation().AgentNavMesh(1), "Runner", boxes, names)) {
        return none;
    }

    Result<Array<uint8>> bytes = writer.Finish();
    return bytes ? Move(bytes.Value()) : Move(none);
}

// 맵 설정 choice를 든 Level을 저장한 byte다. 실패하면 비어 있다.
Array<uint8> SaveConfiguredMain(AttachFixture& fixture, const MapChoice& choice) noexcept {
    Array<uint8> none(NavigationAllocator());
    World& world = *fixture.world;
    auto created = world.CreateLevel("NavConfiguredMain");
    if (!created) {
        return none;
    }

    SpawnParams params;
    params.level = created.Value();
    auto settings = world.SpawnActor<WorldSettings>(params);
    if (!settings || !WriteChoice(world, settings.Value(), choice)) {
        return none;
    }

    auto graph =
        SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), created.Value());
    if (!graph || !world.DestroyLevel(created.Value()) || !world.Settle() ||
        !none.TryAppend(graph.Value().View())) {
        return Array<uint8>(NavigationAllocator());
    }

    return none;
}

LevelAdoptOptions ConfiguredMainOptions(Span<const uint8> data) noexcept {
    LevelAdoptOptions options;
    options.levelAsset = ConfiguredMap;
    options.navigationData = LevelNavigationData::Borrow(data);
    options.main = true;
    return options;
}

// 맵 설정 choice를 든 주 Level을 data와 함께 편입한다(레벨 로더처럼, 미리 알리는 예약 없이).
ObjectHandle AdoptConfiguredMain(AttachFixture& fixture, const MapChoice& choice,
                                 Span<const uint8> data) noexcept {
    const Array<uint8> graph = SaveConfiguredMain(fixture, choice);
    return graph.IsEmpty() ? ObjectHandle{}
                           : fixture.AdoptGraph(graph.View(), ConfiguredMainOptions(data));
}

// 받은 비동기 경로 결과 하나다.
struct PathReceiver {
    void OnDone(NavPathRequestId, NavPathResult& result) noexcept {
        ++count;
        last = result.result;
        agent = result.path.agentIndex;
    }

    uint32 count = 0;
    NavQueryResult last = NavQueryResult::Invalid;
    uint32 agent = 0;
};

// at에 중심이 가장 가까운 tile이 다시 짓기를 기다리는지다.
bool IsNearestTilePending(NavigationWorldSubsystem& navigation, const Vec3d& at) noexcept {
    const NavMesh& navMesh = navigation.AgentNavMesh(0);
    Result<NavTileBuildContext> context = NavMeshBuilder::CaptureTileContext(navMesh);
    Array<NavTileCoord> coords(NavigationAllocator());
    if (!context || !NavMeshBuilder::AppendBoundsTiles(navMesh, coords) || coords.IsEmpty()) {
        CHECK(false);
        return false;
    }

    NavTileCoord nearest = coords[0];
    double best = NumericLimits<double>::Max();
    for (const NavTileCoord& coord : coords) {
        const Vec3d center = context.Value().TileCenter(coord);
        const double dx = center.x - at.x;
        const double dy = center.y - at.y;
        if (dx * dx + dy * dy < best) {
            best = dx * dx + dy * dy;
            nearest = coord;
        }
    }

    return navigation.IsTilePending(0, nearest);
}

} // namespace

TEST(NavMapConfig_BuildsOnlyNamedAgents) {
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Runner")));
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.AgentCount() == 2u);
    CHECK(navigation.HasNavigation());
    CHECK(!navigation.IsAgentEnabled(0));
    CHECK(navigation.IsAgentEnabled(1));
    CHECK(!navigation.IsAgentEnabled(2));
    CHECK(!navigation.AgentNavMesh(0).IsValid());
    CHECK(navigation.AgentNavMesh(1).IsValid());

    // 꺼진 agent의 이름과 크기로 물어도 켜진 agent가 답한다.
    CHECK(navigation.SelectAgent(Sized(10.0f, 90.0f)) == 1u);
    CHECK(navigation.SelectAgent(Named(fixture, "Walker")) == 1u);
    CHECK(navigation.HasNavMesh(Named(fixture, "Walker")));
    CHECK(Crosses(navigation));
    CHECK(navigation.CrowdAgent() == 1u);
}

TEST(NavMapConfig_SavesOnlyUsedAgents) {
    AttachFixture fixture{StringView(WalkerRunnerLayer), WorldKind::Editor};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Runner")));
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.Navigation().Rebuild());
    CapturedWarnings warnings("avigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    Array<uint8> bytes(NavigationAllocator());
    REQUIRE(fixture.Navigation().ExportLevelData(fixture.world->PersistentLevel(), {}, bytes));
    CHECK(HoldsOnly(bytes.View(), "Runner"));
    CHECK(warnings.Count() == 0u);
}

TEST(NavMapConfig_UnknownAgentsAreNotReplaced) {
    CapturedWarnings warnings("is not a supported agent of the project");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    {
        // 맞는 이름이 하나도 없으면 모든 agent로 넓히지 않는다.
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(SetMap(*fixture.world, OnlyAgent("Ghost")));
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        CHECK(!navigation.HasNavigation());
        CHECK(!navigation.AgentNavMesh(0).IsValid());
        CHECK(!navigation.AgentNavMesh(1).IsValid());
        CHECK(warnings.Count() == 1u);
    }

    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    MapChoice choice = OnlyAgent("Ghost");
    choice.agents[1] = "Walker";
    REQUIRE(SetMap(*fixture.world, choice));
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    CHECK(fixture.Navigation().IsAgentEnabled(0));
    CHECK(!fixture.Navigation().IsAgentEnabled(1));
    CHECK(Crosses(fixture.Navigation()));
    CHECK(warnings.Count() == 2u);
}

TEST(NavMapConfig_DisabledMapHasNoNavigation) {
    const Array<uint8> data = BridgeData(WideBridge);
    REQUIRE(!data.IsEmpty());
    for (const StringView layer : {StringView(), StringView(DynamicLayer)}) {
        CapturedWarnings warnings("avigation data");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture(layer);
        REQUIRE(fixture.ready);
        MapChoice off;
        off.enabled = false;
        REQUIRE(SetMap(*fixture.world, off));
        REQUIRE(fixture.AddFloors(NarrowBridge));
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        CHECK(fixture.world->GetNavigationSystem() == &navigation);
        CHECK(!navigation.HasNavigation());
        CHECK(!navigation.HasNavMesh());
        CHECK(!navigation.AgentNavMesh(0).IsValid());
        CHECK(!Crosses(navigation));
        CHECK(navigation.ProjectPoint(Vec3d(-PathEndX, 0.0, 0.0)).Error() == ErrorCode::NotReady);
        CHECK(navigation.BuildCount() == 0u);
        CHECK(navigation.Rebuild());
        CHECK(navigation.BuildCount() == 0u);

        // 플레이 중 컴포넌트가 생기고 바뀌고 사라져도 할 일이 쌓이지 않는다.
        const ObjectHandle bridge = AddBridge(*fixture.world, WideBridge);
        REQUIRE(!bridge.IsNull());
        const ObjectHandle hole = fixture.AddHole(Vec3d::Zero());
        REQUIRE(!hole.IsNull());
        REQUIRE(fixture.Tick());
        REQUIRE(ResizeBridge(*fixture.world, bridge, NarrowBridge));
        REQUIRE(fixture.world->DestroyActor(hole));
        REQUIRE(fixture.TickAfterDestroy());
        CHECK(navigation.PendingTileCount() == 0u);
        CHECK(navigation.TileRebuildCount() == 0u);
        CHECK(!navigation.AgentNavMesh(0).IsValid());

        // 데이터가 있거나 없는 레벨도 알릴 것이 없다.
        REQUIRE(!fixture.AdoptLevel(data.View(), AssetId{Guid{LevelAssetHigh, 1}}).IsNull());
        REQUIRE(!fixture.AdoptLevel({}, AssetId{Guid{LevelAssetHigh, 2}}).IsNull());
        CHECK(navigation.AttachedLevelCount() == 0u);
        REQUIRE(fixture.Tick());
        CHECK(warnings.Count() == 0u);
        CHECK(fixture.world->Shutdown());
    }
}

TEST(NavMapConfig_StrictlyStaticKeepsTheNavmesh) {
    for (const bool strictlyStatic : {false, true}) {
        AttachFixture fixture{StringView(DynamicLayer)};
        REQUIRE(fixture.ready);
        MapChoice choice;
        choice.strictlyStatic = strictlyStatic;
        REQUIRE(SetMap(*fixture.world, choice));
        const ObjectHandle bridge = AddBridge(*fixture.world, WideBridge);
        REQUIRE(!bridge.IsNull());
        REQUIRE(fixture.AddFloors(NarrowBridge));
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        CHECK(navigation.RuntimeGeneration() ==
              (strictlyStatic ? NavRuntimeGeneration::Static : NavRuntimeGeneration::Dynamic));
        CHECK(Crosses(navigation));
        REQUIRE(ResizeBridge(*fixture.world, bridge, NarrowBridge));
        REQUIRE(TickTimes(fixture, 2));
        CHECK(Crosses(navigation) == strictlyStatic);
        CHECK((navigation.TileRebuildCount() == 0u) == strictlyStatic);
        CHECK(navigation.BuildCount() == 1u);
    }
}

TEST(NavMapConfig_DefaultAgentAnswersUnsizedQueries) {
    CapturedWarnings warnings("is the default agent but");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    {
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        MapChoice choice;
        choice.defaultAgent = "Runner";
        REQUIRE(SetMap(*fixture.world, choice));
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        const NavAgentSelection unsized = navigation.FindAgent(NavAgentProperties{});
        CHECK(unsized.index == 1u);
        CHECK(!unsized.unknownSize);
        CHECK(navigation.SelectAgent(Sized(10.0f, 90.0f)) == 0u);
        CHECK(navigation.SelectAgent(Named(fixture, "Walker")) == 0u);
        CHECK(navigation.CrowdAgent() == 1u);
        CHECK(warnings.Count() == 0u);
    }

    // 맵이 끈 agent와 프로젝트에 없는 agent는 기본이 될 수 없다.
    for (const StringView name : {StringView("Runner"), StringView("Ghost")}) {
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        MapChoice choice = OnlyAgent("Walker");
        choice.defaultAgent = name;
        REQUIRE(SetMap(*fixture.world, choice));
        REQUIRE(fixture.world->BeginPlay());
        CHECK(fixture.Navigation().FindAgent(NavAgentProperties{}).index == 0u);
        CHECK(fixture.Navigation().CrowdAgent() == 0u);
    }

    CHECK(warnings.Count() == 2u);
}

TEST(NavMapConfig_ClientsNeedThePermission) {
    const struct {
        StringView layer;
        bool authority;
        bool createOnClient;
        bool navigates;
    } cases[] = {
        {StringView(), true, false, true},
        {StringView(), false, true, false},
        {StringView(ClientNavigationLayer), false, true, true},
        {StringView(ClientNavigationLayer), false, false, false},
        {StringView(ClientNavigationLayer), true, false, true},
    };
    for (const auto& row : cases) {
        AttachFixture fixture(row.layer);
        REQUIRE(fixture.ready);
        fixture.world->SetHasAuthority(row.authority);
        MapChoice choice;
        choice.createOnClient = row.createOnClient;
        REQUIRE(SetMap(*fixture.world, choice));
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(fixture.world->BeginPlay());
        CHECK(fixture.Navigation().HasNavigation() == row.navigates);
        CHECK(Crosses(fixture.Navigation()) == row.navigates);
    }
}

TEST(NavMapConfig_EditorFollowsTheMap) {
    AttachFixture fixture{StringView(WalkerRunnerLayer), WorldKind::Editor};
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(fixture.AddFloors(WideBridge));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.Rebuild());
    CHECK(navigation.AgentNavMesh(0).IsValid());
    CHECK(navigation.AgentNavMesh(1).IsValid());

    // 고치는 동안에는 기다리고, 멈추면 한 번 다시 짓는다.
    REQUIRE(SetMap(world, OnlyAgent("Runner")));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(navigation.BuildCount() == 1u);
    CHECK(navigation.AgentNavMesh(0).IsValid());
    REQUIRE(TickTimes(fixture, SettingsDelayTicks));
    CHECK(navigation.BuildCount() == 2u);
    CHECK(!navigation.AgentNavMesh(0).IsValid());
    CHECK(navigation.AgentNavMesh(1).IsValid());

    // 지은 범위 안의 경계 바뀜은 꺼진 agent가 있어도 tile만 다시 짓는다.
    const uint64 tiles = navigation.TileRebuildCount();
    REQUIRE(world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), InnerVolumeScale))));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks));
    CHECK(navigation.BuildCount() == 2u);
    CHECK(navigation.TileRebuildCount() > tiles);

    REQUIRE(SetMap(world, MapChoice{}));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 2));
    CHECK(navigation.BuildCount() == 3u);
    CHECK(navigation.AgentNavMesh(0).IsValid());

    // 막 더한 빈 칸은 뜻이 같으므로 다시 짓지 않는다.
    REQUIRE(world.With<WorldSettings>(MapSettingsOf(world), [](WorldSettings& value) noexcept {
        CHECK(value.navigation.supportedAgents.TryPushBack(Name()));
    }));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 2));
    CHECK(navigation.BuildCount() == 3u);
    CHECK(navigation.IsAgentEnabled(0));
    CHECK(navigation.IsAgentEnabled(1));
}

TEST(NavMapConfig_EditorTurnsNavigationOffAndOn) {
    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(fixture.AddFloors(NarrowBridge));
    const ObjectHandle bridge = AddBridge(world, WideBridge);
    REQUIRE(!bridge.IsNull());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.Rebuild());
    CHECK(Crosses(navigation));

    MapChoice off;
    off.enabled = false;
    REQUIRE(SetMap(world, off));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 2));
    CHECK(!navigation.HasNavigation());
    CHECK(!navigation.AgentNavMesh(0).IsValid());
    // 꺼진 동안의 바뀜은 다시 켤 때 담는다.
    REQUIRE(ResizeBridge(world, bridge, NarrowBridge));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(navigation.PendingTileCount() == 0u);

    REQUIRE(SetMap(world, MapChoice{}));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks + 2));
    CHECK(navigation.HasNavigation());
    CHECK(navigation.AgentNavMesh(0).IsValid());
    CHECK(!Crosses(navigation));

    // 다시 켠 뒤에도 편집을 따라간다.
    const uint64 builds = navigation.BuildCount();
    REQUIRE(ResizeBridge(world, bridge, WideBridge));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(navigation.BuildCount() == builds);
    CHECK(Crosses(navigation));
}

TEST(NavMapConfig_SavingUsesSettingsWaitingToApply) {
    AttachFixture fixture{StringView(WalkerRunnerLayer), WorldKind::Editor};
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(fixture.AddFloors(WideBridge));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.Rebuild());
    REQUIRE(SetMap(world, OnlyAgent("Runner")));
    REQUIRE(fixture.Tick());
    Array<uint8> bytes(NavigationAllocator());
    REQUIRE(navigation.ExportLevelData(world.PersistentLevel(), {}, bytes));
    CHECK(HoldsOnly(bytes.View(), "Runner"));

    // 다시 켠 agent도 짓고 나서 저장한다.
    REQUIRE(SetMap(world, OnlyAgent("Walker")));
    REQUIRE(navigation.ExportLevelData(world.PersistentLevel(), {}, bytes));
    CHECK(HoldsOnly(bytes.View(), "Walker"));

    // navigation을 끈 맵은 데이터를 지운다.
    MapChoice off;
    off.enabled = false;
    REQUIRE(SetMap(world, off));
    Result<uint32> exported = navigation.ExportLevelData(world.PersistentLevel(), {}, bytes);
    REQUIRE(exported);
    CHECK(exported.Value() == 0u);
    CHECK(bytes.IsEmpty());
}

TEST(NavMapConfig_PlayingWorldKeepsItsSettings) {
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Runner")));
    REQUIRE(TickTimes(fixture, SettingsDelayTicks));
    CHECK(navigation.IsAgentEnabled(0));
    CHECK(navigation.IsAgentEnabled(1));
    CHECK(navigation.AgentNavMesh(0).IsValid());
    CHECK(navigation.BuildCount() == 1u);
}

TEST(NavMapConfig_MainLevelBringsItsSettings) {
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    CapturedWarnings warnings("avigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    {
        // 데이터가 유효 WorldSettings의 알림보다 먼저 와도 꺼진 agent의 tile은 붙지 않는다.
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(!AdoptConfiguredMain(fixture, OnlyAgent("Walker"), both.View()).IsNull());
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        CHECK(navigation.AttachedLevelCount() == 1u);
        CHECK(navigation.AgentNavMesh(0).TileCount() != 0u);
        CHECK(navigation.AgentNavMesh(1).TileCount() == 0u);
        CHECK(Crosses(navigation));
        CHECK(navigation.BuildCount() == 0u);
    }

    // 프로젝트는 Dynamic이어도 strictlyStatic 맵은 저장한 데이터를 쓴다.
    const Array<uint8> data = BridgeData(WideBridge);
    REQUIRE(!data.IsEmpty());
    for (const bool strictlyStatic : {false, true}) {
        AttachFixture fixture{StringView(DynamicLayer)};
        REQUIRE(fixture.ready);
        MapChoice choice;
        choice.strictlyStatic = strictlyStatic;
        REQUIRE(!AdoptConfiguredMain(fixture, choice, data.View()).IsNull());
        REQUIRE(fixture.world->BeginPlay());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        CHECK(navigation.AttachedLevelCount() == (strictlyStatic ? 1u : 0u));
        CHECK(Crosses(navigation) == strictlyStatic);
    }

    CHECK(warnings.Count() == 0u);
}

TEST(NavMapConfig_SwitchRemembersEarlierLevels) {
    {
        // 주 Level의 설정이 agent를 꺼도 먼저 편입한 레벨의 나머지 데이터는 그대로 쓴다.
        const Array<uint8> both = BothAgentsData();
        REQUIRE(!both.IsEmpty());
        CapturedWarnings warnings("has no usable navigation data");
        REQUIRE(warnings.ready);
        LogInstallScope installed(warnings.logs);
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
        CHECK(fixture.Navigation().AttachedLevelCount() == 1u);
        CHECK(warnings.Count() == 0u);
        REQUIRE(!AdoptConfiguredMain(fixture, OnlyAgent("Walker"), both.View()).IsNull());
        CHECK(fixture.Navigation().AttachedLevelCount() == 2u);
        CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() != 0u);
        CHECK(fixture.Navigation().AgentNavMesh(1).TileCount() == 0u);
        CHECK(warnings.Count() == 0u);
    }

    // 갱신 방식만 바뀌어도 데이터 없이 들어온 레벨을 기억하고, 내려가는 레벨은 세지 않는다.
    const Array<uint8> data = BridgeData(WideBridge);
    REQUIRE(!data.IsEmpty());
    CapturedWarnings warnings("has no usable navigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    MapChoice choice;
    choice.strictlyStatic = true;
    const Array<uint8> main = SaveConfiguredMain(fixture, choice);
    REQUIRE(!main.IsEmpty());
    const ObjectHandle leaving = fixture.AdoptLevel({}, AssetId{Guid{LevelAssetHigh, 1}});
    REQUIRE(!leaving.IsNull());
    // Actor가 있는 레벨은 다음 정리까지 World에 남는다.
    REQUIRE(fixture.AddBox(Vec3d::Zero(), Vec3d(SlabHalfZ, SlabHalfZ, SlabHalfZ), leaving));
    REQUIRE(!fixture.AdoptLevel({}, AssetId{Guid{LevelAssetHigh, 2}}).IsNull());
    REQUIRE(fixture.world->DestroyLevel(leaving));
    REQUIRE(!fixture.AdoptGraph(main.View(), ConfiguredMainOptions(data.View())).IsNull());
    Result<bool> pending = fixture.world->IsLevelPendingDestroy(leaving);
    REQUIRE(pending);
    CHECK(pending.Value());
    CHECK(fixture.Navigation().RuntimeGeneration() == NavRuntimeGeneration::Static);
    CHECK(fixture.Navigation().AttachedLevelCount() == 1u);
    CHECK(warnings.Count() == 1u);
}

TEST(NavMapConfig_AgentTurnedOnUsesEarlierData) {
    // 주 Level보다 먼저 들어온 레벨의 데이터도, 주 Level의 설정이 켠 agent에 붙는다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    CapturedWarnings warnings("avigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.IsAgentEnabled(0));
    CHECK(!navigation.IsAgentEnabled(1));
    CHECK(navigation.AgentNavMesh(0).TileCount() != 0u);
    CHECK(navigation.AgentNavMesh(1).TileCount() == 0u);

    // Walker를 끄고 Runner만 켠다. 데이터가 없는 주 Level은 자기 영역만 비어 있다.
    REQUIRE(!AdoptConfiguredMain(fixture, OnlyAgent("Runner"), {}).IsNull());
    CHECK(navigation.AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation.AgentNavMesh(1).TileCount() != 0u);
    CHECK(navigation.AttachedLevelCount() == 1u);
    REQUIRE(fixture.world->BeginPlay());
    CHECK(navigation.BuildCount() == 0u);
    CHECK(Crosses(navigation));
    // 데이터 없는 주 Level 하나만 알린다.
    CHECK(warnings.Count() == 1u);
}

TEST(NavMapConfig_NavigationTurnedOnUsesEarlierData) {
    // navigation이 없는 동안 들어온 레벨의 데이터도 켜면 붙는다. 넘겨준 byte는 World가 쥔다.
    const Array<uint8> data = BridgeData(WideBridge);
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture;
    REQUIRE(fixture.ready);
    MapChoice off;
    off.enabled = false;
    REQUIRE(SetMap(*fixture.world, off));
    const Array<uint8> graph = SaveConfiguredMain(fixture, MapChoice{});
    REQUIRE(!graph.IsEmpty());
    {
        Array<uint8> owned(NavigationAllocator());
        REQUIRE(owned.TryAppend(data.View()));
        LevelAdoptOptions options;
        options.navigationData = LevelNavigationData::Own(Move(owned));
        REQUIRE(!fixture.AdoptGraph(graph.View(), Move(options)).IsNull());
    }

    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(!navigation.HasNavigation());
    CHECK(navigation.AttachedLevelCount() == 0u);
    REQUIRE(!AdoptConfiguredMain(fixture, MapChoice{}, {}).IsNull());
    CHECK(navigation.HasNavigation());
    CHECK(navigation.AttachedLevelCount() == 1u);
    REQUIRE(fixture.world->BeginPlay());
    CHECK(navigation.BuildCount() == 0u);
    CHECK(Crosses(navigation));
}

TEST(NavMapConfig_StrictlyStaticUsesEarlierData) {
    // 프로젝트는 Dynamic이라 먼저 들어온 레벨의 데이터를 쓰지 않았어도, 정적인 맵이면 붙인다.
    const Array<uint8> data = BridgeData(WideBridge);
    REQUIRE(!data.IsEmpty());
    AttachFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AdoptLevel(data.View()).IsNull());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.AttachedLevelCount() == 0u);
    MapChoice choice;
    choice.strictlyStatic = true;
    REQUIRE(!AdoptConfiguredMain(fixture, choice, {}).IsNull());
    CHECK(navigation.AttachedLevelCount() == 1u);
    REQUIRE(fixture.world->BeginPlay());
    CHECK(navigation.BuildCount() == 0u);
    CHECK(Crosses(navigation));
}

TEST(NavMapConfig_DataOfUnusedAgentsWaits) {
    // 꺼진 agent의 데이터만 있는 레벨은 시작할 때까지 알리지 않는다. 켠 agent의 데이터가 하나도
    // 없으므로 형상으로 짓는다.
    const Array<uint8> walker = BridgeData(WideBridge, StringView(WalkerLayer), "Walker");
    REQUIRE(!walker.IsEmpty());
    CapturedWarnings warnings("has no usable navigation data");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    {
        AttachFixture fixture{StringView(WalkerRunnerLayer)};
        REQUIRE(fixture.ready);
        REQUIRE(SetMap(*fixture.world, OnlyAgent("Runner")));
        REQUIRE(fixture.AddFloors(WideBridge));
        REQUIRE(!fixture.AdoptLevel(walker.View()).IsNull());
        NavigationWorldSubsystem& navigation = fixture.Navigation();
        CHECK(navigation.AttachedLevelCount() == 0u);
        REQUIRE(fixture.world->BeginPlay());
        CHECK(navigation.BuildCount() == 1u);
        CHECK(navigation.AgentNavMesh(1).TileCount() != 0u);
        CHECK(warnings.Count() == 0u);

        // 플레이 중에 들어오면 다음 Tick에 한 번 알린다.
        REQUIRE(!fixture.AdoptLevel(walker.View()).IsNull());
        CHECK(warnings.Count() == 0u);
        REQUIRE(TickTimes(fixture, 3));
        CHECK(warnings.Count() == 1u);
    }

    // 다른 레벨의 데이터를 쓰는 World에서는 시작할 때 알린다.
    const Array<uint8> both = BothAgentsData();
    REQUIRE(!both.IsEmpty());
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Runner")));
    REQUIRE(!fixture.AdoptLevel(walker.View()).IsNull());
    REQUIRE(!fixture.AdoptLevel(both.View()).IsNull());
    CHECK(warnings.Count() == 1u);
    REQUIRE(fixture.world->BeginPlay());
    CHECK(fixture.Navigation().BuildCount() == 0u);
    CHECK(warnings.Count() == 2u);
}

TEST(NavMapConfig_AgentTurnedOnJoinsEarlierBuild) {
    // 시작 전에 형상으로 지은 World에서 agent를 켜면 그 agent만 더 짓는다.
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Walker")));
    REQUIRE(fixture.AddFloors(WideBridge));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.Rebuild());
    REQUIRE(navigation.BuildCount() == 1u);
    const uint64 serial = navigation.AgentNavMesh(0).BuildSerial();
    MapChoice choice = OnlyAgent("Walker");
    choice.agents[1] = "Runner";
    REQUIRE(!AdoptConfiguredMain(fixture, choice, {}).IsNull());
    CHECK(navigation.BuildCount() == 1u);
    CHECK(navigation.AgentNavMesh(0).BuildSerial() == serial);
    CHECK(navigation.AgentNavMesh(1).TileCount() != 0u);
}

TEST(NavMapConfig_SwitchKeepsSeeds) {
    AttachFixture fixture{StringView(WalkerRunnerModifiersLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddWideFloor());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.SetNavigationSeedLocations(Span<const Vec3d>(&FarPoint, 1)));
    REQUIRE(!AdoptConfiguredMain(fixture, OnlyAgent("Walker"), {}).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(navigation.AgentNavMesh(0).IsValid());

    // 편입 창을 닫는다.
    REQUIRE(fixture.Tick());
    REQUIRE(navigation.PendingTileCount() == 0u);

    // seed에 가까운 tile부터 짓는다. seed를 잃으면 가운데부터 짓는다.
    REQUIRE(!fixture.AddHole(Vec3d::Zero(), {}, WideHoleScale).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(navigation.PendingTileCount() > 0u);
    CHECK(!IsNearestTilePending(navigation, FarPoint));
    CHECK(IsNearestTilePending(navigation, Vec3d::Zero()));
}

TEST(NavMapConfig_QueuedPathsFollowTheMap) {
    // agent를 끄기 전에 넣은 요청도 켜진 agent가 답한다.
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    PathReceiver receiver;
    REQUIRE(navigation.FindPathAsync(
                PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0}),
                NavPathRequestDelegate::CreateRaw(&receiver, &PathReceiver::OnDone),
                Named(fixture, "Walker")) != InvalidNavPathRequestId);
    REQUIRE(SetMap(*fixture.world, OnlyAgent("Runner")));
    REQUIRE(fixture.AddFloors(WideBridge));
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(TickTimes(fixture, 2));
    REQUIRE(receiver.count == 1u);
    CHECK(receiver.last == NavQueryResult::Success);
    CHECK(receiver.agent == 1u);
}

TEST(NavMapConfig_StrictlyStaticReportsInvokers) {
    CapturedWarnings warnings("Navigation invokers are registered");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(InvokerModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddFloors(WideBridge));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.UsesActiveTiles());
    const ObjectHandle invoker = fixture.AddHole(Vec3d::Zero());
    REQUIRE(!invoker.IsNull());
    REQUIRE(navigation.RegisterNavigationInvoker(invoker, NavInvokerSettings{}));
    CHECK(warnings.Count() == 0u);
    MapChoice choice;
    choice.strictlyStatic = true;
    REQUIRE(SetMap(*fixture.world, choice));
    REQUIRE(fixture.world->BeginPlay());
    CHECK(!navigation.UsesActiveTiles());
    CHECK(warnings.Count() == 1u);
}

TEST(NavMapConfig_ReservedMainLevelReportsOnce) {
    CapturedWarnings warnings("The new main level has different map navigation settings");
    REQUIRE(warnings.ready);
    LogInstallScope installed(warnings.logs);
    AttachFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    REQUIRE(fixture.AddFloors(WideBridge));
    const Array<uint8> main = SaveConfiguredMain(fixture, OnlyAgent("Runner"));
    REQUIRE(!main.IsEmpty());
    REQUIRE(world.BeginPlay());
    {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions loadOptions;
        loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
        auto loaded = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types,
                                      world.Access(), main.View(), loadOptions);
        REQUIRE(loaded);
        REQUIRE(world.ReserveMainLevel(loaded.Value().Handle()));
        CHECK(warnings.Count() == 1u);
        REQUIRE(world.AdoptLevel(Move(loaded.Value()), ConfiguredMainOptions({})));
    }

    CHECK(warnings.Count() == 1u);
    CHECK(fixture.Navigation().IsAgentEnabled(0));
}

TEST(NavMapConfig_CrowdUsesAnEnabledAgent) {
    crowd_test::CrowdFixture fixture{StringView(WalkerRunnerLayer)};
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(SetMap(world, OnlyAgent("Runner")));
    REQUIRE(fixture.AddFloorAndVolume());
    REQUIRE(world.BeginPlay());
    NavCrowd* const crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    CHECK(crowd->AgentIndex() == 1u);
    crowd_test::TestAgent agent(crowd_test::At(crowd_test::SpotA));
    agent.moves = true;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(id));
    const Vec3d target = crowd_test::At(crowd_test::SpotC);
    REQUIRE(crowd->SetAgentMoveTarget(id, target));
    CHECK(crowd_test::TickUntilArrived(fixture, agent, target));
    CHECK(crowd->UnregisterAgent(id));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::nav_map_config_tests_file
