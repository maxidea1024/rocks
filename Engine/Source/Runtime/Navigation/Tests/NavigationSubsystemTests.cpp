// World 내비게이션 시스템 시험이다(Docs/Design/Navigation 4.6절 NV2e·4.7절): BeginPlay 빌드와 질의,
// 경계 volume 없음, 형상 바뀜의 다음 Tick 재빌드, agent 둘의 다른 navmesh, agent 고르기 규칙(UE
// GetNavDataForProps), 설정 검사, 설정 area 표와 이름 pool(4.8절 NV3c), worker tile job과 대기
// 정렬(4.10절 NV4b).
#include "../Private/NavDebugConfig.h"
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavigationInvokerComponent.generated.h>
#include <Navigation/NavigationInvokerComponent.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/Atomics.h>
#include <Platform/PlatformMath.h>
#include <Platform/Sync.h>
#include <Task/WorkerScheduler.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/Navigation/NavFilterArea.generated.h>
#include <World/Navigation/NavQueryFilter.generated.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/World.h>
#include <string.h>

namespace rocks::test::navigation_subsystem_tests_file {

using nav_test_geometry::PathQuery;
using nav_tile_job_gate::GateOpener;
using nav_tile_job_gate::TestGate;
using nav_tile_job_gate::TileJobHooksScope;
using nav_tile_job_gate::TileWorkers;

namespace {

constexpr double FloorHalfX = 450.0;        // cm(양쪽 바닥 반 길이)
constexpr double FloorHalfY = 500.0;        // cm
constexpr double FloorCenterX = 600.0;      // cm(바닥 사이 틈 300)
constexpr double SlabHalfZ = 10.0;          // cm(윗면 z = 0)
constexpr double BridgeHalfX = 200.0;       // cm
constexpr double NarrowBridge = 5.0;        // cm(반 폭 — 어떤 agent도 못 지난다)
constexpr double WideBridge = 150.0;        // cm(반 폭 — 기본 agent가 지난다)
constexpr double MiddleBridge = 100.0;      // cm(반 폭 — 작은 agent만 지난다)
constexpr double SunkenBridgeDepth = 400.0; // cm(다리를 bounds 아래로 내리는 깊이)
constexpr double BoundsLiftHeight = 1000.0; // cm(경계 volume을 바닥 위로 올리는 높이)
constexpr double PathEndX = 800.0;          // cm
// 원 안 투영 임의 점 시험의 seed·반경이다(6.6절 NV6d).
constexpr uint64 NavigableSeed = 77;
constexpr double NavigableRadius = 300.0;     // cm
const Vec3d VolumeScale(15.0, 10.0, 3.0);     // 기본 반 크기 100 → 1500 × 1000 × 300
const Vec3d ObstacleHalf(60.0, 60.0, 50.0);   // cm(왼쪽 바닥 위 장애물)
const Vec3d RoadVolumeScale(2.5, 2.0, 0.5);   // 다리와 바닥 끝을 덮는 500 × 400 × 100
constexpr double WideFloorHalf = 3000.0;      // cm(넓은 바닥 반 크기 — tile 여럿)
const Vec3d WideVolumeScale(35.0, 35.0, 3.0); // 넓은 바닥을 덮는 7000 × 7000 × 600
constexpr double CornerBoundsOffset = 3250.0; // cm(넓은 경계 모서리 안쪽 경계 중심)
const Vec3d CornerBoundsScale(2.5, 2.5, 3.0); // 넓은 경계 모서리를 채우는 500 × 500 × 600
// subsystem이 agent마다 Tick당 다시 짓는 tile 수다(NavMaxSyncTileRebuildsPerTick).
constexpr usize MaxTileRebuildsPerTick = 8;
// 시험 Tick 길이(초)와 경계 지연 전체 다시 짓기(NavBoundsRebuildDelay 0.5초)의 Tick 수다.
constexpr double TickSeconds = 1.0 / 60.0;
constexpr int BoundsDelayTicks = 30;
// 대기 tile이 빌 때까지 기다리는 Tick 상한이다.
constexpr int MaxSettleTicks = 64;
// 바깥 경계 둘(바닥마다 — 합 상자를 정한다)과 다리 위 가운데 경계다(기본 반 크기 100 배율).
constexpr double SideBoundsX = 600.0;
const Vec3d SideBoundsScale(4.6, 5.2, 3.0);   // 920 × 1040 × 600
const Vec3d MiddleBoundsScale(2.5, 2.0, 3.0); // 500 × 400 × 600
constexpr double MiddleShiftY = 300.0;        // cm(합 상자 안에서 옮김)
// 큰 dirty 영역 Warning 문턱(cm)과 그보다 큰 상자 반 크기다.
constexpr double LargeAreaThreshold = 1000.0;
const Vec3d LargeBoxHalf(700.0, 100.0, 10.0);

// 작은·큰 agent 둘의 설정이다(이름 Small·Large).
constexpr const char* TwoAgentsLayer = R"({
  "Navigation": {
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Large", "agent": { "radius": 120, "height": 200, "maxStepHeight": 45 } }
    ]
  }
})";

// 큰 agent의 빌드가 실패하는 설정이다(검사는 통과 — tile heightfield 한 변이 Recast 한도를 넘는다).
constexpr const char* LargeFailsLayer = R"({
  "Navigation": {
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Large", "agent": { "radius": 120, "height": 200 },
        "generation": { "cellSize": 1, "tileSize": 20000 } }
    ]
  }
})";

// 이름이 겹친 설정이다(층을 얹을 때 Validate 훅이 거부한다 — 문맥은 기본값, 기본 agent 하나로
// 짓는다).
constexpr const char* DuplicateAgentsLayer = R"({
  "Navigation": {
    "supportedAgents": [
      { "name": "Same", "agent": { "radius": 20 } },
      { "name": "Same", "agent": { "radius": 60 } }
    ]
  }
})";

// project area Road 하나의 설정이다.
// 실행 중 갱신 방식 층이다(2.5절 — 기본 Static은 Game World에서 바뀜을 받지 않는다).
constexpr const char* DynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";
constexpr const char* ModifiersOnlyLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly" } })";

constexpr const char* LargeAreaLayer = R"({
  "Navigation": { "runtimeGeneration": "Dynamic", "dirtyAreaWarningSizeThreshold": 1000 }
})";

constexpr const char* RoadAreaLayer = R"({
  "Navigation": {
    "areas": [ { "name": "Road", "defaultCost": 0.5 } ]
  }
})";

Allocator& DataAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

class NavSubsystemActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavSubsystemActor, Actor, 0x6e61767375627379ull, 0x2c9e71d04b8a5f36ull)

public:
    explicit NavSubsystemActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct SubsystemFixture {
    // layer가 비어 있지 않으면 NavigationSettings를 등록하고 그 층을 얹은 설정 문맥을 World에 준다.
    // World registry 이름 pool은 worldNames(없으면 설정 문맥 pool)다. scheduler가 있으면 World
    // scheduler(WorldDesc::gcScheduler — tile job, 4.10절 NV4b)다(fixture보다 오래 산다).
    explicit SubsystemFixture(StringView layer = {}, WorldKind kind = WorldKind::Game,
                              NamePool* worldNames = nullptr,
                              WorkerScheduler* scheduler = nullptr) noexcept
        : types(allocator), modules(types, allocator) {
        if (RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk()) {
            auto token = RegisterNativeClass<NavSubsystemActor>(types);
            registered = token.IsOk();
            if (token) {
                actorToken = token.Value();
            }
        }

        if (!layer.IsEmpty()) {
            rocks::config::ConfigContext& context = settings.Context();
            registered = registered && RegisterWorldTypes(settings.registration).IsOk() &&
                         RegisterNavigationTypes(settings.registration).IsOk() &&
                         context.RegisterSettings<NavigationSettings>().IsOk() &&
                         navigation::RegisterNavDebugConfig(context).IsOk();
            layered = registered && context
                                        .AddLayerText(rocks::config::ConfigLayer::Engine,
                                                      "Engine.json5", "Engine", "<engine>", layer)
                                        .IsOk();
            synced = context.Sync().IsOk();
        }

        subsystemTypes[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavigationSubsystem";
        desc.context = {0x4e415653ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = layer.IsEmpty() ? nullptr : &settings.Context();
        desc.objects.names = worldNames != nullptr ? worldNames : &settings.names;
        desc.gcScheduler = scheduler;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SubsystemFixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    NavigationWorldSubsystem* Navigation() noexcept {
        return world->GetSubsystem<NavigationWorldSubsystem>();
    }

    // location에 반 크기 half인 이동 가능 상자를 둔다.
    ObjectHandle AddBox(const Vec3d& location, const Vec3d& half) noexcept {
        auto actor = world->SpawnActor<NavSubsystemActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<BoxComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto placed = world->With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
            return box.SetBoxExtent(half).IsOk() && box.SetRelativeLocation(location).IsOk();
        });
        return placed && placed.Value() ? added.Value() : ObjectHandle{};
    }

    // 왼쪽·오른쪽 바닥과 반 폭 bridgeHalfY인 다리다. 다리 component를 돌려준다.
    ObjectHandle AddFloors(double bridgeHalfY) noexcept {
        const Vec3d floorHalf(FloorHalfX, FloorHalfY, SlabHalfZ);
        if (AddBox(Vec3d(-FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull() ||
            AddBox(Vec3d(FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull()) {
            return {};
        }

        return AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(BridgeHalfX, bridgeHalfY, SlabHalfZ));
    }

    bool AddVolume() noexcept {
        auto volume = world->SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)));
        return volume.IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    bool layered = false;
    bool synced = false;
    rocks::test::config::ConfigFixture settings;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
};

// agent 0 navmesh의 tile byte가 같은 World를 지금 전체로 지은 것과 같은지다(4.10절 NV4a3a 완료
// 조건 — 증분 tile = 전체 빌드 tile). 경계가 없으면 둘 다 비어야 한다.
bool MatchesFullBuild(World& world, NavigationWorldSubsystem& subsystem) noexcept {
    Array<Box<double>> bounds(DataAllocator());
    NavGeometry geometry;
    if (!CollectNavBounds(world, bounds) ||
        !CollectNavGeometry(world, PhysicsSettings{}, subsystem.Areas(), geometry)) {
        return false;
    }

    NavMesh& current = subsystem.AgentNavMesh(0);
    if (bounds.IsEmpty()) {
        return !current.IsValid();
    }

    const NavAgentConfig& agent = subsystem.AgentConfig(0);
    Result<NavMesh> full = NavMeshBuilder::Build(geometry, bounds.View(), agent.agent,
                                                 agent.generation, subsystem.Areas());
    Array<uint8> expected(DataAllocator());
    Array<uint8> actual(DataAllocator());
    if (!full || !navigation::AppendTileBytes(full.Value(), expected) ||
        !navigation::AppendTileBytes(current, actual) || expected.Size() != actual.Size()) {
        return false;
    }

    return memcmp(expected.Data(), actual.Data(), expected.Size()) == 0;
}

// 지난 확인 뒤 tile을 다시 지었는지다(TileRebuildCount가 늘었는지).
struct TileRebuilds {
    bool Advanced(const NavigationWorldSubsystem& navigation) noexcept {
        const uint64 now = navigation.TileRebuildCount();
        const bool advanced = now > last;
        last = now;
        return advanced;
    }

    uint64 last = 0;
};

// 왼쪽 바닥에서 오른쪽 바닥까지의 경로가 다리를 건너 끝까지 가는지다.
bool Crosses(NavigationSystem& navigation, const NavAgentProperties& agent = {}) noexcept {
    const NavPathResult path =
        navigation.FindPath(PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0}), agent);
    return path.result == NavQueryResult::Success && !path.partial;
}

NavAgentProperties Sized(float radius, float height) noexcept {
    NavAgentProperties properties;
    properties.radius = radius;
    properties.height = height;
    return properties;
}

NavAgentConfig Agent(Name name, float radius, float height) noexcept {
    NavAgentConfig config;
    config.name = name;
    config.agent.radius = radius;
    config.agent.height = height;
    return config;
}

bool Contains(StringView text, const char* needle) noexcept {
    const usize needleBytes = strlen(needle);
    for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
        if (memcmp(text.Data() + start, needle, needleBytes) == 0) {
            return true;
        }
    }

    return false;
}

// 이름 pool이 달라 이름을 옮긴 로그 수다.
class AreaLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (Contains(event.message, "different name pool")) {
            ++mismatches;
        }

        return Result<void>::Success();
    }

    uint32 mismatches = 0;
};

// 따라가지 않는 바뀜을 버린 Info 수다(needle은 갱신 방식 문구).
class IgnoredChangeCounter final : public RuntimeLogSink {
public:
    explicit IgnoredChangeCounter(const char* needle) noexcept : needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Info && Contains(event.message, needle_)) {
            ++notices;
        }

        return Result<void>::Success();
    }

    uint32 notices = 0;

private:
    const char* needle_;
};

// 이 문구가 든 Warning 수다.
class WarningCounter final : public RuntimeLogSink {
public:
    explicit WarningCounter(const char* needle) noexcept : needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && Contains(event.message, needle_)) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;

private:
    const char* needle_;
};

struct AgentNames {
    AgentNames() noexcept : pool(DataAllocator()) {
        ready = pool.Initialize().IsOk();
        small = Intern("Small");
        large = Intern("Large");
        other = Intern("Other");
    }

    ~AgentNames() {
        CHECK(pool.Shutdown());
    }

    Name Intern(StringView text) noexcept {
        auto interned = pool.TryIntern(text);
        ready = ready && interned.IsOk();
        return interned ? interned.Value() : Name();
    }

    NamePool pool;
    bool ready = false;
    Name small;
    Name large;
    Name other;
};

} // namespace

TEST(NavSubsystem_BuildsAtBeginPlay) {
    SubsystemFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(world.GetNavigationSystem() == navigation);
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());

    // BeginPlay 전에는 navmesh가 없다(빈 navmesh 결과).
    CHECK(navigation->FindPath(PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0})).result ==
          NavQueryResult::Error);
    REQUIRE(world.BeginPlay());
    REQUIRE(navigation->AgentCount() == 1u);
    CHECK(navigation->AgentNavMesh(0).IsValid());
    CHECK(Crosses(*world.GetNavigationSystem()));
    Result<NavLocation> projected = navigation->ProjectPoint({-PathEndX, 0.0, 50.0});
    REQUIRE(projected);
    CHECK(math::Abs(projected.Value().location.z) <= 15.0);
}

TEST(NavSubsystem_NoBoundsVolume) {
    SubsystemFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(!navigation->AgentNavMesh(0).IsValid());
    CHECK(navigation->FindPath(PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0})).result ==
          NavQueryResult::Error);
    CHECK(navigation->ProjectPoint({0.0, 0.0, 0.0}).Error() == ErrorCode::NotReady);

    // crowd 따라가기 조회도 navmesh 없음이다(7.6절 NV7b1 — agent 0은 있다).
    constexpr NavPolyRef anyPoly = 1;
    CHECK(navigation->PolyCenter(0, anyPoly).Error() == ErrorCode::NotReady);
    CHECK(navigation->ClosestPointOnPoly(0, anyPoly, Vec3d::Zero()).Error() == ErrorCode::NotReady);
    Vec3d start;
    Vec3d end;
    CHECK(!navigation->LinkEndPoints(0, anyPoly, start, end));
    // crowd 관리자는 Game World에 있다(NV7b2 — navmesh가 없으면 Detour crowd만 없다).
    CHECK(navigation->Crowd() != nullptr);
}

TEST(NavSubsystem_EditorWorldBuildsOnRequest) {
    SubsystemFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    const ObjectHandle bridge = fixture.AddFloors(WideBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddVolume());

    // 처음에는 통지가 있어도 Tick이 짓지 않는다.
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->BuildCount() == 0u);
    CHECK(!navigation->AgentNavMesh(0).IsValid());
    REQUIRE(navigation->Rebuild());
    CHECK(navigation->BuildCount() == 1u);
    CHECK(Crosses(*navigation));

    // 한 번 지은 뒤에는(색인을 채운 뒤) 통지가 다음 Tick에 바뀐 tile을 다시 짓는다(Editor World는
    // 늘 Dynamic — 4.10절 NV4a3a).
    REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(BridgeHalfX, NarrowBridge, SlabHalfZ)).IsOk();
    }));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(navigation->TileRebuildCount() > 0u);
    CHECK(!Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_PreviewWorldHasNone) {
    SubsystemFixture fixture({}, WorldKind::Preview);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.Navigation() == nullptr);
    CHECK(fixture.world->GetNavigationSystem() == nullptr);
}

TEST(NavSubsystem_GeometryChangeRebuildsOnTick) {
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle bridge = fixture.AddFloors(NarrowBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(!Crosses(*navigation));

    // 상자를 놓을 때(BeginPlay 전)의 통지는 BeginPlay 빌드가 담는다 — Tick이 다시 짓지 않는다.
    CHECK(navigation->BuildCount() == 1u);
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->BuildCount() == 1u);

    // 다리를 넓히면 통지가 오고 다음 Tick에 바뀐 tile만 다시 짓는다(그 전에는 옛 navmesh — 판도
    // 그대로).
    const uint64 version = navigation->AgentNavMesh(0).Version();
    REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(BridgeHalfX, WideBridge, SlabHalfZ)).IsOk();
    }));
    CHECK(!Crosses(*navigation));
    CHECK(navigation->AgentNavMesh(0).Version() == version);
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(navigation->TileRebuildCount() > 0u);
    CHECK(navigation->PendingTileCount() == 0u);
    CHECK(navigation->AgentNavMesh(0).Version() == version + 1u);
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_TwoAgentsBuildDifferently) {
    SubsystemFixture fixture{StringView(TwoAgentsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.layered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(MiddleBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentCount() == 2u);
    CHECK(navigation->AgentNavMesh(0).IsValid());
    CHECK(navigation->AgentNavMesh(1).IsValid());

    // 작은 agent는 다리를 건너고 큰 agent는 못 건넌다.
    CHECK(navigation->SelectAgent(Sized(10.0f, 90.0f)) == 0u);
    CHECK(navigation->SelectAgent(Sized(100.0f, 150.0f)) == 1u);
    CHECK(Crosses(*navigation, Sized(10.0f, 90.0f)));
    CHECK(!Crosses(*navigation, Sized(100.0f, 150.0f)));

    // 넘어갈 수 있는 높이도 고른 agent의 설정이다(기본 35).
    const Result<float> smallStep = navigation->AgentStepHeight(Sized(10.0f, 90.0f));
    const Result<float> largeStep = navigation->AgentStepHeight(Sized(100.0f, 150.0f));
    REQUIRE(smallStep && largeStep);
    CHECK(smallStep.Value() == DefaultNavAgentMaxStepHeight);
    CHECK(largeStep.Value() == 45.0f);

    // 이름으로 고르면 크기를 보지 않는다.
    auto large = fixture.settings.names.TryIntern("Large");
    REQUIRE(large);
    NavAgentProperties named = Sized(10.0f, 90.0f);
    named.preferredAgent = large.Value();
    CHECK(navigation->SelectAgent(named) == 1u);
    CHECK(!Crosses(*navigation, named));

    // 진단용 이름은 World의 pool로 읽는다.
    NamePool* const worldNames = world.Objects().Names();
    REQUIRE(worldNames != nullptr);
    CHECK(navigation->AgentNameFor(Sized(10.0f, 90.0f)) == worldNames->TryIntern("Small").Value());
    CHECK(navigation->AgentNameFor(named) == worldNames->TryIntern("Large").Value());

    // 원 안 투영 임의 점(6.6절 NV6d)은 고른 agent navmesh의 결과와 같다.
    RandomStream viaSystem(NavigableSeed);
    RandomStream direct(NavigableSeed);
    const Vec3d spot(-PathEndX, 0.0, 0.0);
    Result<NavLocation> system = navigation->RandomPointInNavigableRadius(
        spot, NavigableRadius, viaSystem, Sized(100.0f, 150.0f));
    Result<NavLocation> mesh =
        navigation->AgentNavMesh(1).RandomPointInNavigableRadius(spot, NavigableRadius, direct);
    REQUIRE(system && mesh);
    CHECK(system.Value().location == mesh.Value().location);
    CHECK(system.Value().polyRef == mesh.Value().polyRef);
}

TEST(NavSubsystem_OneAgentBuildFails) {
    SubsystemFixture fixture{StringView(LargeFailsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.layered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentCount() == 2u);

    // 작은 agent는 지어지고 큰 agent는 비어 있다.
    CHECK(navigation->AgentNavMesh(0).IsValid());
    CHECK(!navigation->AgentNavMesh(1).IsValid());
    CHECK(Crosses(*navigation, Sized(10.0f, 90.0f)));

    // 큰 Pawn은 작은 agent navmesh로 대신 가지 않는다(UE — 고른 navmesh가 비면 빈 결과).
    CHECK(navigation->SelectAgent(Sized(100.0f, 150.0f)) == 1u);
    CHECK(navigation
              ->FindPath(PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0}),
                         Sized(100.0f, 150.0f))
              .result == NavQueryResult::Error);
    CHECK(navigation->AgentStepHeight(Sized(10.0f, 90.0f)));
    CHECK(navigation->AgentStepHeight(Sized(100.0f, 150.0f)).Error() == ErrorCode::NotReady);
}

TEST(NavSubsystem_QueriesAfterDeinitialize) {
    SubsystemFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->Rebuild());
    REQUIRE(Crosses(*navigation));

    // 떼면(World가 접점을 받는 Initialized 상태 — 보통은 정리 단계) World에서 빠지고, 직접 쥔
    // subsystem의 질의는 빈 navmesh 결과다.
    navigation->Deinitialize(world);
    CHECK(world.GetNavigationSystem() == nullptr);
    CHECK(navigation->AgentCount() == 0u);
    CHECK(navigation->FindPath(PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0})).result ==
          NavQueryResult::Error);
    CHECK(navigation->ProjectPoint({0.0, 0.0, 0.0}).Error() == ErrorCode::NotReady);
    CHECK(navigation->Rebuild().Error() == ErrorCode::NotReady);
    CHECK(navigation->AgentStepHeight().Error() == ErrorCode::NotReady);

    // crowd 따라가기 조회도 agent가 없어 NotReady다(7.6절 NV7b1 — 범위 밖 InvalidArgument가
    // 아니다).
    constexpr NavPolyRef anyPoly = 1;
    CHECK(navigation->PolyCenter(0, anyPoly).Error() == ErrorCode::NotReady);
    CHECK(navigation->ClosestPointOnPoly(0, anyPoly, Vec3d::Zero()).Error() == ErrorCode::NotReady);
    Vec3d start;
    Vec3d end;
    CHECK(!navigation->LinkEndPoints(0, anyPoly, start, end));
}

TEST(NavSubsystem_RejectedSettingsUseDefaultAgent) {
    SubsystemFixture fixture{StringView(DuplicateAgentsLayer)};
    REQUIRE(fixture.registered);
    CHECK(!fixture.layered);
    REQUIRE(fixture.synced);
    CHECK(fixture.settings.Context().Get<NavigationSettings>().supportedAgents.IsEmpty());
    REQUIRE(fixture.world->Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentCount() == 1u);
    CHECK(navigation->AgentConfig(0).name.IsNone());
    CHECK(navigation->AgentConfig(0).agent.radius == DefaultNavAgentRadius);
}

TEST(NavSubsystem_SelectNavAgentRules) {
    AgentNames names;
    REQUIRE(names.ready);
    const auto pick = [](Span<const NavAgentConfig> agents, const NavAgentProperties& properties,
                         bool skipHeightCheck = false) noexcept {
        return SelectNavAgent(agents, properties, skipHeightCheck).index;
    };

    // agent 하나 이하면 항상 0이다(표지도 없다).
    const NavAgentConfig single[] = {Agent(names.small, 20.0f, 100.0f)};
    const NavAgentSelection lone =
        SelectNavAgent(Span<const NavAgentConfig>(single), NavAgentProperties{}, false);
    CHECK(lone.index == 0u);
    CHECK(!lone.unknownSize);
    CHECK(pick(Span<const NavAgentConfig>(), Sized(10.0f, 10.0f)) == 0u);

    const NavAgentConfig agents[] = {Agent(names.small, 20.0f, 100.0f),
                                     Agent(names.large, 120.0f, 200.0f)};
    const Span<const NavAgentConfig> view(agents);

    // 크기: 초과분 0이 먼저, 다음 양수 가장 작은 것(반경 먼저).
    CHECK(pick(view, Sized(20.0f, 100.0f)) == 0u);
    CHECK(pick(view, Sized(10.0f, 90.0f)) == 0u);
    CHECK(pick(view, Sized(30.0f, 90.0f)) == 1u);
    CHECK(pick(view, Sized(120.0f, 300.0f)) == 1u);
    CHECK(pick(view, Sized(500.0f, 500.0f)) == 1u);
    // 높이 검사를 건너뛰면 반경만 본다.
    CHECK(pick(view, Sized(10.0f, 300.0f), true) == 0u);
    // 모르는 크기(−1)는 표지와 함께 가장 작은 agent다.
    const NavAgentSelection unsized = SelectNavAgent(view, NavAgentProperties{}, false);
    CHECK(unsized.index == 0u);
    CHECK(unsized.unknownSize);
    CHECK(!unsized.unknownName);

    // 같은 크기 agent 둘이면 뒤의 것이다(UE map 순서).
    const NavAgentConfig twins[] = {Agent(names.small, 50.0f, 100.0f),
                                    Agent(names.large, 50.0f, 100.0f)};
    CHECK(pick(Span<const NavAgentConfig>(twins), Sized(50.0f, 100.0f)) == 1u);
    CHECK(pick(Span<const NavAgentConfig>(twins), Sized(10.0f, 10.0f)) == 1u);

    // 이름: 맞으면 크기와 관계없이 그것, 모르는 이름은 표지와 함께 크기로 고른다.
    NavAgentProperties named = Sized(10.0f, 90.0f);
    named.preferredAgent = names.large;
    const NavAgentSelection byName = SelectNavAgent(view, named, false);
    CHECK(byName.index == 1u);
    CHECK(!byName.unknownName);
    NavAgentProperties unknown = Sized(100.0f, 150.0f);
    unknown.preferredAgent = names.other;
    const NavAgentSelection fallback = SelectNavAgent(view, unknown, false);
    CHECK(fallback.index == 1u);
    CHECK(fallback.unknownName);
}

// 맵이 끈 agent는 후보가 아니다(12.3절).
TEST(NavSubsystem_SelectNavAgentSkipsDisabledAgents) {
    AgentNames names;
    REQUIRE(names.ready);
    const NavAgentConfig agents[] = {Agent(names.small, 20.0f, 100.0f),
                                     Agent(names.other, 60.0f, 150.0f),
                                     Agent(names.large, 120.0f, 200.0f)};
    const Span<const NavAgentConfig> view(agents);
    NavAgentProperties named = Sized(10.0f, 90.0f);
    named.preferredAgent = names.small;
    constexpr uint32 onlyLarge = 0b100;
    constexpr uint32 withoutSmall = 0b110;
    constexpr usize large = 2;

    // 켜진 agent가 없으면 고르지 못한다.
    const NavAgentSelection nothing = SelectNavAgent(view, named, false, 0);
    CHECK(nothing.none);
    CHECK(nothing.index == 0u);
    CHECK(SelectNavAgent({}, named, false).none);

    // 하나만 켜졌으면 무엇을 물어도 그것이고 표지가 없다.
    const NavAgentSelection lone = SelectNavAgent(view, named, false, onlyLarge);
    CHECK(lone.index == large);
    CHECK(!lone.none);
    CHECK(!lone.unknownName);
    CHECK(!lone.unknownSize);

    // 꺼진 agent의 이름은 모르는 이름이고, 켜진 것 가운데 크기로 고른다.
    const NavAgentSelection disabledName = SelectNavAgent(view, named, false, withoutSmall);
    CHECK(disabledName.index == 1u);
    CHECK(disabledName.unknownName);
    named.preferredAgent = names.large;
    CHECK(SelectNavAgent(view, named, false, withoutSmall).index == large);

    // 기본 agent는 크기도 이름도 모르는 질의에만 답한다.
    const NavAgentSelection unsized =
        SelectNavAgent(view, NavAgentProperties{}, false, withoutSmall, large);
    CHECK(unsized.index == large);
    CHECK(!unsized.unknownSize);
    CHECK(SelectNavAgent(view, Sized(10.0f, 90.0f), false, withoutSmall, large).index == 1u);
    NavAgentProperties unknown;
    unknown.preferredAgent = names.small;
    const NavAgentSelection unknownPair = SelectNavAgent(view, unknown, false, withoutSmall, large);
    CHECK(unknownPair.index == 1u);
    CHECK(unknownPair.unknownName);
    CHECK(unknownPair.unknownSize);

    // 꺼진 기본 agent는 없는 것과 같다.
    const NavAgentSelection disabledDefault =
        SelectNavAgent(view, NavAgentProperties{}, false, withoutSmall, 0);
    CHECK(disabledDefault.index == 1u);
    CHECK(disabledDefault.unknownSize);

    // 비유한 크기는 켜진 첫 agent로 간다.
    const float notANumber = platform::PlatformMath::QuietNaN<float>();
    CHECK(SelectNavAgent(view, Sized(notANumber, notANumber), false, withoutSmall).index == 1u);

    // 모두 켠 마스크는 마스크를 주지 않은 것과 같다.
    for (const float radius : {-1.0f, 10.0f, 60.0f, 90.0f, 500.0f}) {
        const NavAgentProperties sized = Sized(radius, radius);
        CHECK(SelectNavAgent(view, sized, false, 0b111).index ==
              SelectNavAgent(view, sized, false).index);
    }
}

TEST(NavSubsystem_SettingsValidate) {
    AgentNames names;
    REQUIRE(names.ready);
    NavigationSettings settings(DataAllocator());
    CHECK(NavigationSettings::Validate(settings));

    // agent 하나는 이름 없이 된다.
    REQUIRE(settings.supportedAgents.TryPushBack(Agent(Name(), 20.0f, 100.0f)));
    CHECK(NavigationSettings::Validate(settings));

    // 둘 이상이면 이름이 있어야 한다.
    REQUIRE(settings.supportedAgents.TryPushBack(Agent(names.large, 120.0f, 200.0f)));
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    settings.supportedAgents[0].name = names.large;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    settings.supportedAgents[0].name = names.small;
    CHECK(NavigationSettings::Validate(settings));

    // agent 칸 검사 실패도 거부한다.
    settings.supportedAgents[1].agent.radius = -1.0f;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    settings.supportedAgents[1].agent.radius = 120.0f;
    CHECK(NavigationSettings::Validate(settings));

    // 큰 영역 Warning 문턱은 0(끔) 이상이다(4.10절 NV4a3b).
    settings.dirtyAreaWarningSizeThreshold = LargeAreaThreshold;
    CHECK(NavigationSettings::Validate(settings));
    settings.dirtyAreaWarningSizeThreshold = -1.0;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    settings.dirtyAreaWarningSizeThreshold = LargeAreaThreshold;

    // worker tile job 상한은 1 이상이다(4.10절 NV4b).
    settings.maxSimultaneousTileJobs = 1;
    CHECK(NavigationSettings::Validate(settings));
    settings.maxSimultaneousTileJobs = 0;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    settings.maxSimultaneousTileJobs = 1;

    // 셀 tile 수는 0(한 번에) 이상이다(8.6.1절 NV9e).
    CHECK(settings.maxStreamedTilesPerTick == NavDefaultMaxStreamedTilesPerTick);
    settings.maxStreamedTilesPerTick = 0;
    CHECK(NavigationSettings::Validate(settings));
    settings.maxStreamedTilesPerTick = -1;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    settings.maxStreamedTilesPerTick = 0;

    // 편집기가 형상을 모으는 시간은 0(프레임마다 tile 하나) 이상이고 유한하다(15.5절).
    CHECK(settings.editorTileCollectMilliseconds == NavDefaultEditorTileCollectMilliseconds);
    settings.editorTileCollectMilliseconds = 0.0;
    CHECK(NavigationSettings::Validate(settings));
    double infinite = NumericLimits<double>::Max();
    infinite *= 2.0;
    for (const double wrong : {-1.0, infinite}) {
        settings.editorTileCollectMilliseconds = wrong;
        CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    }
}

namespace {

bool SameAvoidance(const NavCrowdAvoidanceConfig& a, const NavCrowdAvoidanceConfig& b) noexcept {
    return a.velocityBias == b.velocityBias && a.desiredVelocityWeight == b.desiredVelocityWeight &&
           a.currentVelocityWeight == b.currentVelocityWeight &&
           a.sideBiasWeight == b.sideBiasWeight && a.impactTimeWeight == b.impactTimeWeight &&
           a.impactTimeRange == b.impactTimeRange && a.sideBiasThreshold == b.sideBiasThreshold &&
           a.rightSideBias == b.rightSideBias && a.customPatternIndex == b.customPatternIndex &&
           a.adaptiveDivisions == b.adaptiveDivisions && a.adaptiveRings == b.adaptiveRings &&
           a.adaptiveDepth == b.adaptiveDepth;
}

// 표본 count개(각도 0, 반경 1)의 패턴이다.
NavCrowdSamplingPattern Pattern(usize count) noexcept {
    NavCrowdSamplingPattern pattern(DataAllocator());
    for (usize i = 0; i < count; ++i) {
        (void)pattern.angles.TryPushBack(0.0f);
        (void)pattern.radii.TryPushBack(1.0f);
    }

    return pattern;
}

// crowd 칸 하나를 바꾸고 Validate가 거부하는지 본 뒤 되돌린다.
template <typename Change>
bool CrowdRejects(NavigationSettings& settings, Change change) noexcept {
    const NavCrowdSettings& crowd = settings.crowd;
    const int32 maxAgents = crowd.maxAgents;
    const float radius = crowd.maxAgentRadius;
    const int32 avoidedAgents = crowd.maxAvoidedAgents;
    const int32 avoidedWalls = crowd.maxAvoidedWalls;
    const float check = crowd.navmeshCheckInterval;
    const float optimize = crowd.pathOptimizationInterval;
    const float clamp = crowd.separationDirClamp;
    const float offset = crowd.pathOffsetRadiusMultiplier;
    change(settings.crowd);
    const bool rejected =
        NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument;
    settings.crowd.maxAgents = maxAgents;
    settings.crowd.maxAgentRadius = radius;
    settings.crowd.maxAvoidedAgents = avoidedAgents;
    settings.crowd.maxAvoidedWalls = avoidedWalls;
    settings.crowd.navmeshCheckInterval = check;
    settings.crowd.pathOptimizationInterval = optimize;
    settings.crowd.separationDirClamp = clamp;
    settings.crowd.pathOffsetRadiusMultiplier = offset;
    return rejected;
}

// 칸 기본 회피 설정 하나를 바꿔 번호 0에 두고 Validate가 거부하는지 본 뒤 뺀다.
template <typename Change>
bool AvoidanceRejects(NavigationSettings& settings, Change change) noexcept {
    NavCrowdAvoidanceConfig config;
    change(config);
    if (!settings.crowd.avoidanceConfigs.TryPushBack(config)) {
        return false;
    }

    const bool rejected =
        NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument;
    (void)settings.crowd.avoidanceConfigs.TryPopBack();
    return rejected;
}

// 사용자 패턴 하나·회피 설정 두 칸·간격 0을 주는 층이다(원소의 빠진 멤버는 칸 기본).
constexpr const char* CrowdLayer = R"({
  "Navigation": {
    "crowd": {
      "maxAgents": 200,
      "navmeshCheckInterval": 0,
      "resolveCollisions": true,
      "samplingPatterns": [ { "angles": [0, 1.5], "radii": [1, 0.5] } ],
      "avoidanceConfigs": [
        { "velocityBias": 0.5, "adaptiveDivisions": 5, "adaptiveRings": 2, "adaptiveDepth": 1 },
        { "customPatternIndex": 0, "sideBiasWeight": 1 }
      ]
    }
  }
})";

// 회피 설정이 아홉 칸인 층이다(Validate가 거부한다).
constexpr const char* TooManyAvoidanceLayer = R"({
  "Navigation": {
    "crowd": { "maxAgents": 300, "avoidanceConfigs": [ {}, {}, {}, {}, {}, {}, {}, {}, {} ] }
  }
})";

} // namespace

TEST(NavSubsystem_CrowdSettingsValidate) {
    // 기본(UE 생성자 값)은 통과한다(7.6절 NV7b1). 회피 설정 배열은 비었고 번호 0–3은 UE 품질 기본,
    // 4–7은 칸 기본이다.
    NavigationSettings settings(DataAllocator());
    const NavCrowdSettings& crowd = settings.crowd;
    CHECK(crowd.enabled);
    CHECK(crowd.maxAgents == 50);
    CHECK(crowd.maxAgentRadius == 100.0f);
    CHECK(crowd.maxAvoidedAgents == 6);
    CHECK(crowd.maxAvoidedWalls == 8);
    CHECK(crowd.navmeshCheckInterval == 1.0f);
    CHECK(crowd.pathOptimizationInterval == 0.5f);
    CHECK(crowd.separationDirClamp == -1.0f);
    CHECK(crowd.pathOffsetRadiusMultiplier == 1.0f);
    CHECK(crowd.singleAreaVisibilityOptimization);
    CHECK(!crowd.pruneStartedOffmeshConnections);
    CHECK(!crowd.earlyReachTestOptimization);
    CHECK(crowd.allowPathReplan);
    CHECK(!crowd.resolveCollisions);
    const NavCrowdAvoidanceConfig qualities[] = {NavCrowdAvoidanceLow, NavCrowdAvoidanceMedium,
                                                 NavCrowdAvoidanceGood, NavCrowdAvoidanceHigh};
    CHECK(crowd.avoidanceConfigs.IsEmpty());
    for (uint32 i = 0; i < NavCrowdMaxAvoidanceConfigs; ++i) {
        const NavCrowdAvoidanceConfig expected =
            i < sizeof(qualities) / sizeof(qualities[0]) ? qualities[i] : NavCrowdAvoidanceConfig{};
        CHECK(SameAvoidance(crowd.AvoidanceConfigAt(i), expected));
        CHECK(SameAvoidance(NavCrowdDefaultAvoidanceConfig(i), expected));
    }

    CHECK(crowd.samplingPatterns.IsEmpty());
    REQUIRE(NavigationSettings::Validate(settings));

    // 수 칸: maxAgents 1–16383, 이웃·벽 수 0 이상(0은 된다).
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAgents = 0; }));
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAgents = NavCrowdMaxAgents + 1; }));
    CHECK(!CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAgents = NavCrowdMaxAgents; }));
    CHECK(!CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAgents = 1; }));
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAvoidedAgents = -1; }));
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAvoidedWalls = -1; }));
    CHECK(!CrowdRejects(settings, [](NavCrowdSettings& c) {
        c.maxAvoidedAgents = 0;
        c.maxAvoidedWalls = 0;
    }));

    // 반경은 유한 양수(이웃 격자 칸 크기)다.
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float infinity = platform::PlatformMath::Infinity<float>();
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAgentRadius = 0.0f; }));
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.maxAgentRadius = -10.0f; }));
    CHECK(CrowdRejects(settings, [&](NavCrowdSettings& c) { c.maxAgentRadius = nan; }));
    CHECK(CrowdRejects(settings, [&](NavCrowdSettings& c) { c.maxAgentRadius = infinity; }));

    // 두 간격은 유한 0 이상이다(0은 매 Tick — UE와 같다).
    CHECK(!CrowdRejects(settings, [](NavCrowdSettings& c) {
        c.navmeshCheckInterval = 0.0f;
        c.pathOptimizationInterval = 0.0f;
    }));
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.navmeshCheckInterval = -0.1f; }));
    CHECK(CrowdRejects(settings, [](NavCrowdSettings& c) { c.pathOptimizationInterval = -0.1f; }));
    CHECK(CrowdRejects(settings, [&](NavCrowdSettings& c) { c.navmeshCheckInterval = infinity; }));
    CHECK(CrowdRejects(settings, [&](NavCrowdSettings& c) { c.pathOptimizationInterval = nan; }));

    // 분리 거름은 유한, 띄우기 배수는 유한 0 이상이다.
    CHECK(CrowdRejects(settings, [&](NavCrowdSettings& c) { c.separationDirClamp = nan; }));
    CHECK(CrowdRejects(settings, [&](NavCrowdSettings& c) { c.separationDirClamp = infinity; }));
    CHECK(!CrowdRejects(settings, [](NavCrowdSettings& c) { c.separationDirClamp = 5.0f; }));
    CHECK(
        CrowdRejects(settings, [](NavCrowdSettings& c) { c.pathOffsetRadiusMultiplier = -0.5f; }));
    CHECK(CrowdRejects(settings, [&](NavCrowdSettings& c) { c.pathOffsetRadiusMultiplier = nan; }));
    CHECK(CrowdRejects(settings,
                       [&](NavCrowdSettings& c) { c.pathOffsetRadiusMultiplier = infinity; }));
    CHECK(
        !CrowdRejects(settings, [](NavCrowdSettings& c) { c.pathOffsetRadiusMultiplier = 0.0f; }));

    // 회피 설정: 가중치·비율 유한, 부딪힘 시간 범위 유한 양수, 비킴 임계값 0.001–1, 오른쪽 벌점 0
    // 이상.
    using Config = NavCrowdAvoidanceConfig;
    CHECK(!AvoidanceRejects(settings, [](Config&) {}));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.velocityBias = nan; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.desiredVelocityWeight = infinity; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.currentVelocityWeight = nan; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.sideBiasWeight = infinity; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.impactTimeWeight = nan; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.impactTimeRange = 0.0f; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.impactTimeRange = -1.0f; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.impactTimeRange = nan; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.impactTimeRange = infinity; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.sideBiasThreshold = 0.0f; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.sideBiasThreshold = 1.5f; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.sideBiasThreshold = nan; }));
    CHECK(!AvoidanceRejects(settings,
                            [](Config& c) { c.sideBiasThreshold = NavCrowdMinSideBiasThreshold; }));
    CHECK(!AvoidanceRejects(settings,
                            [](Config& c) { c.sideBiasThreshold = NavCrowdMaxSideBiasThreshold; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.rightSideBias = -0.1f; }));
    CHECK(AvoidanceRejects(settings, [&](Config& c) { c.rightSideBias = infinity; }));
    CHECK(!AvoidanceRejects(settings, [](Config& c) { c.rightSideBias = 0.5f; }));

    // 적응 표본: 방향 1–32, 고리 1–4, 깊이 1 이상(Detour는 조용히 자르거나 표본이 없다).
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.adaptiveDivisions = 0; }));
    CHECK(AvoidanceRejects(
        settings, [](Config& c) { c.adaptiveDivisions = NavCrowdMaxAdaptiveDivisions + 1; }));
    CHECK(!AvoidanceRejects(settings,
                            [](Config& c) { c.adaptiveDivisions = NavCrowdMaxAdaptiveDivisions; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.adaptiveRings = 0; }));
    CHECK(AvoidanceRejects(settings,
                           [](Config& c) { c.adaptiveRings = NavCrowdMaxAdaptiveRings + 1; }));
    CHECK(
        !AvoidanceRejects(settings, [](Config& c) { c.adaptiveRings = NavCrowdMaxAdaptiveRings; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.adaptiveDepth = 0; }));
    CHECK(!AvoidanceRejects(settings, [](Config& c) { c.adaptiveDepth = 1; }));

    // 회피 설정은 8개까지다.
    for (usize i = 0; i < NavCrowdMaxAvoidanceConfigs; ++i) {
        REQUIRE(settings.crowd.avoidanceConfigs.TryPushBack(NavCrowdAvoidanceConfig{}));
    }

    CHECK(NavigationSettings::Validate(settings));
    REQUIRE(settings.crowd.avoidanceConfigs.TryPushBack(NavCrowdAvoidanceConfig{}));
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    REQUIRE(settings.crowd.avoidanceConfigs.TryResize(0));

    // 패턴 번호는 0xff 또는 있는 패턴이다.
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.customPatternIndex = 0; }));
    REQUIRE(settings.crowd.samplingPatterns.TryPushBack(Pattern(NavCrowdMaxPatternSamples)));
    CHECK(!AvoidanceRejects(settings, [](Config& c) { c.customPatternIndex = 0; }));
    CHECK(AvoidanceRejects(settings, [](Config& c) { c.customPatternIndex = 1; }));

    // 패턴: 표본 1–16개, 두 배열 길이 같음, 유한, 반경 0–1.
    CHECK(NavigationSettings::Validate(settings));
    NavCrowdSamplingPattern& pattern = settings.crowd.samplingPatterns[0];
    REQUIRE(pattern.angles.TryPushBack(0.0f));
    REQUIRE(pattern.radii.TryPushBack(1.0f));
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern = Pattern(1);
    CHECK(NavigationSettings::Validate(settings));
    pattern = Pattern(0);
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern = Pattern(1);
    REQUIRE(pattern.angles.TryPushBack(0.0f));
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern = Pattern(1);
    pattern.radii[0] = 1.5f;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern.radii[0] = -0.1f;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern.radii[0] = nan;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern.radii[0] = 0.0f;
    pattern.angles[0] = nan;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern.angles[0] = infinity;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    pattern.angles[0] = 0.0f;
    CHECK(NavigationSettings::Validate(settings));

    // 패턴은 255개까지다(0xff는 적응 표본 표지).
    while (settings.crowd.samplingPatterns.Size() < NavCrowdMaxSamplingPatterns) {
        REQUIRE(settings.crowd.samplingPatterns.TryPushBack(Pattern(1)));
    }

    CHECK(NavigationSettings::Validate(settings));
    REQUIRE(settings.crowd.samplingPatterns.TryPushBack(Pattern(1)));
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);

    // SetAvoidanceConfig 검사도 같은 규칙이다.
    CHECK(NavCrowdSettings::IsValidAvoidanceConfig(NavCrowdAvoidanceHigh, 0));
    NavCrowdAvoidanceConfig custom = NavCrowdAvoidanceLow;
    custom.customPatternIndex = 2;
    CHECK(!NavCrowdSettings::IsValidAvoidanceConfig(custom, 2));
    CHECK(NavCrowdSettings::IsValidAvoidanceConfig(custom, 3));
    custom.adaptiveRings = 0;
    CHECK(!NavCrowdSettings::IsValidAvoidanceConfig(custom, 3));
}

TEST(NavSubsystem_CrowdSettingsFromConfig) {
    // 설정 파일이 crowd 칸·패턴(배열을 품은 struct 배열)·회피 설정 칸을 준다(7.6절 NV7b1).
    SubsystemFixture fixture{StringView(CrowdLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.layered);
    REQUIRE(fixture.synced);
    const NavigationSettings& settings = fixture.settings.Context().Get<NavigationSettings>();
    CHECK(NavigationSettings::Validate(settings));
    const NavCrowdSettings& crowd = settings.crowd;
    CHECK(crowd.maxAgents == 200);
    CHECK(crowd.navmeshCheckInterval == 0.0f);
    CHECK(crowd.resolveCollisions);
    CHECK(crowd.pathOptimizationInterval == 0.5f);
    REQUIRE(crowd.samplingPatterns.Size() == 1u);
    const NavCrowdSamplingPattern& pattern = crowd.samplingPatterns[0];
    REQUIRE(pattern.angles.Size() == 2u);
    REQUIRE(pattern.radii.Size() == 2u);
    CHECK(pattern.angles[0] == 0.0f);
    CHECK(pattern.angles[1] == 1.5f);
    CHECK(pattern.radii[0] == 1.0f);
    CHECK(pattern.radii[1] == 0.5f);

    // 칸이 있는 번호는 그 칸(원소의 빠진 멤버는 칸 기본 — 품질 기본이 아니다), 없는 번호는 번호의
    // 기본이다.
    REQUIRE(crowd.avoidanceConfigs.Size() == 2u);
    CHECK(SameAvoidance(crowd.AvoidanceConfigAt(0), NavCrowdAvoidanceLow));
    NavCrowdAvoidanceConfig second;
    second.customPatternIndex = 0;
    second.sideBiasWeight = 1.0f;
    CHECK(SameAvoidance(crowd.AvoidanceConfigAt(1), second));
    CHECK(SameAvoidance(crowd.AvoidanceConfigAt(2), NavCrowdAvoidanceGood));
    CHECK(SameAvoidance(crowd.AvoidanceConfigAt(3), NavCrowdAvoidanceHigh));
    CHECK(SameAvoidance(crowd.AvoidanceConfigAt(NavCrowdMaxAvoidanceConfigs - 1),
                        NavCrowdAvoidanceConfig{}));
}

TEST(NavSubsystem_CrowdTooManyAvoidanceConfigsRejected) {
    // 회피 설정이 8개를 넘는 층은 거부되고 값은 코드 기본 그대로다(7.6절 NV7b1).
    SubsystemFixture fixture{StringView(TooManyAvoidanceLayer)};
    REQUIRE(fixture.registered);
    CHECK(!fixture.layered);
    REQUIRE(fixture.synced);
    const NavCrowdSettings& crowd = fixture.settings.Context().Get<NavigationSettings>().crowd;
    CHECK(crowd.maxAgents == 50);
    CHECK(crowd.avoidanceConfigs.IsEmpty());
}

TEST(NavSubsystem_CrowdQueriesForwardToAgentNavMesh) {
    // 따라가기 조회는 그 agent의 NavMesh 함수와 같은 값이다(7.6절 NV7b1).
    SubsystemFixture fixture{StringView(TwoAgentsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.layered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(MiddleBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentCount() == 2u);
    NavigationSystem& system = *world.GetNavigationSystem();
    CHECK(system.Crowd() != nullptr && system.Crowd() == navigation->Crowd());

    const Vec3d spot(-PathEndX, 0.0, 0.0);
    const Vec3d above(-PathEndX, 0.0, 50.0);
    for (uint32 agent = 0; agent < 2u; ++agent) {
        NavMesh& navMesh = navigation->AgentNavMesh(agent);
        Result<NavLocation> projected = navMesh.ProjectPoint(spot);
        REQUIRE(projected);
        const NavPolyRef poly = projected.Value().polyRef;
        Result<Vec3d> center = system.PolyCenter(agent, poly);
        Result<Vec3d> centerDirect = navMesh.PolyCenter(poly);
        REQUIRE(center);
        REQUIRE(centerDirect);
        CHECK(center.Value() == centerDirect.Value());
        Result<Vec3d> closest = system.ClosestPointOnPoly(agent, poly, above);
        Result<Vec3d> closestDirect = navMesh.ClosestPointOnPoly(poly, above);
        REQUIRE(closest);
        REQUIRE(closestDirect);
        CHECK(closest.Value() == closestDirect.Value());
        Vec3d start;
        Vec3d end;
        CHECK(!system.LinkEndPoints(agent, poly, start, end));
        CHECK(system.PolyCenter(agent, InvalidNavPolyRef).Error() == ErrorCode::InvalidArgument);

        // 진단용 둘레와 색도 그 agent의 navmesh에서 온다.
        Array<Vec3d> outline(DataAllocator());
        Array<Vec3d> outlineDirect(DataAllocator());
        const Result<Color> color = system.PolyOutline(agent, poly, outline);
        REQUIRE(color);
        REQUIRE(navMesh.PolyVertices(poly, outlineDirect));
        CHECK(outline == outlineDirect && outline.Size() >= 3);
        CHECK(color.Value() == navMesh.Areas().Definition(NavAreaDefault).drawColor);
        CHECK(system.PolyOutline(agent, InvalidNavPolyRef, outline).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(outline.IsEmpty());
    }

    // agent 번호가 범위 밖이면 InvalidArgument(LinkEndPoints는 거짓)다.
    constexpr uint32 missingAgent = 2;
    constexpr NavPolyRef anyPoly = 1;
    CHECK(system.PolyCenter(missingAgent, anyPoly).Error() == ErrorCode::InvalidArgument);
    Array<Vec3d> missingOutline(DataAllocator());
    CHECK(system.PolyOutline(missingAgent, anyPoly, missingOutline).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(system.ClosestPointOnPoly(missingAgent, anyPoly, spot).Error() ==
          ErrorCode::InvalidArgument);
    Vec3d start;
    Vec3d end;
    CHECK(!system.LinkEndPoints(missingAgent, anyPoly, start, end));
}

TEST(NavSubsystem_SettingsAreasReachFilters) {
    // 설정 area가 표에 들어가고(World registry pool), modifier volume과 질의 filter가 같은 이름을
    // 쓴다(Docs/Design/Navigation 4.8절 NV3c).
    SubsystemFixture fixture{StringView(RoadAreaLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.layered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    auto road = fixture.settings.names.TryIntern("Road");
    REQUIRE(road);
    REQUIRE(navigation->Areas().Find(road.Value()) == static_cast<int>(NavFirstProjectArea));
    auto obstacle = fixture.settings.names.TryIntern(NavAreaObstacleName);
    REQUIRE(obstacle);
    CHECK(navigation->Areas().Find(obstacle.Value()) == static_cast<int>(NavAreaObstacle));

    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    auto spawned = world.SpawnActor<NavModifierVolume>(SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d(0.0, 0.0, -SlabHalfZ), RoadVolumeScale)));
    REQUIRE(spawned);
    REQUIRE(world.With<NavModifierVolume>(spawned.Value(), [&](NavModifierVolume& volume) noexcept {
        volume.SetArea(road.Value());
    }));
    REQUIRE(world.BeginPlay());
    CHECK(Crosses(*navigation));

    // Road를 제외한 filter는 다리를 건너지 못한다.
    NavQueryFilter filter(DataAllocator());
    NavFilterArea excluded;
    excluded.area = road.Value();
    excluded.excluded = true;
    REQUIRE(filter.areas.TryPushBack(excluded));
    NavPathQuery query = PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0});
    query.filter = &filter;
    const NavPathResult blocked = navigation->FindPath(query);
    CHECK(blocked.result == NavQueryResult::Success);
    CHECK(blocked.partial);
}

TEST(NavSubsystem_MovesAreaNamesToTheWorldPool) {
    // 설정 문맥과 World registry의 이름 pool이 다르면 이름을 World pool로 옮긴다.
    AreaLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    AgentNames other;
    REQUIRE(other.ready);
    {
        SubsystemFixture matched{StringView(RoadAreaLayer)};
        REQUIRE(matched.registered);
        REQUIRE(matched.world->Initialize());
        (void)logs.Pump();
        CHECK(counter.mismatches == 0u);
    }

    SubsystemFixture fixture{StringView(RoadAreaLayer), WorldKind::Game, &other.pool};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    (void)logs.Pump();
    CHECK(counter.mismatches == 1u);
    // project area 이름은 World pool에 다시 들어가 World 쪽 Name으로 찾는다.
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    const Name worldRoad = other.Intern("Road");
    REQUIRE(other.ready);
    CHECK(navigation->Areas().Find(worldRoad) == static_cast<int>(NavFirstProjectArea));
    auto settingsRoad = fixture.settings.names.TryIntern("Road");
    REQUIRE(settingsRoad);
    CHECK(navigation->Areas().Find(settingsRoad.Value()) < 0);
}

TEST(NavSubsystem_PicksAgentsByWorldNames) {
    // 설정 문맥의 이름 pool이 달라도 게임이 World pool로 만든 이름이 agent를 고른다.
    AgentNames names;
    REQUIRE(names.ready);
    SubsystemFixture fixture{StringView(TwoAgentsLayer), WorldKind::Game, &names.pool};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    REQUIRE(fixture.world->Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentCount() == 2u);
    NavAgentProperties named = Sized(10.0f, 90.0f);
    named.preferredAgent = names.large;
    const NavAgentSelection selected = navigation->FindAgent(named);
    CHECK(selected.index == 1u);
    CHECK(!selected.unknownName);
    CHECK(navigation->AgentNameFor(named) == names.large);
}

TEST(NavSubsystem_ObstacleAreaReachesNavMesh) {
    // 장애물 자리 poly의 area는 Obstacle이고, dynamicObstacleArea Road면 Road다(설정 → 수집 →
    // 빌드).
    SubsystemFixture fixture{StringView(RoadAreaLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    const ObjectHandle obstacle = fixture.AddBox(Vec3d(-PathEndX, 0.0, 50.0), ObstacleHalf);
    REQUIRE(!obstacle.IsNull());
    REQUIRE(world.With<BoxComponent>(
        obstacle, [](BoxComponent& box) noexcept { box.SetDynamicObstacle(true); }));
    REQUIRE(world.BeginPlay());
    auto areaUnder = [&]() noexcept -> int {
        NavMesh& navMesh = navigation->AgentNavMesh(0);
        Result<NavLocation> projected = navMesh.ProjectPoint({-PathEndX, 0.0, 0.0});
        if (!projected) {
            return -1;
        }

        Result<uint8> area = navMesh.PolyArea(projected.Value().polyRef);
        return area ? static_cast<int>(area.Value()) : -1;
    };
    CHECK(areaUnder() == static_cast<int>(NavAreaObstacle));

    auto road = fixture.settings.names.TryIntern("Road");
    REQUIRE(road);
    REQUIRE(world.With<BoxComponent>(
        obstacle, [&](BoxComponent& box) noexcept { box.SetDynamicObstacleArea(road.Value()); }));
    REQUIRE(navigation->Rebuild());
    CHECK(areaUnder() == static_cast<int>(NavFirstProjectArea));
}

// 바닥 위 점 아래 poly의 area 번호다(투영 실패면 -1).
int AreaUnder(NavigationWorldSubsystem& navigation, const Vec3d& point) noexcept {
    NavMesh& navMesh = navigation.AgentNavMesh(0);
    Result<NavLocation> projected = navMesh.ProjectPoint(point);
    if (!projected) {
        return -1;
    }

    Result<uint8> area = navMesh.PolyArea(projected.Value().polyRef);
    return area ? static_cast<int>(area.Value()) : -1;
}

bool IsTracked(World& world, ObjectHandle component) noexcept {
    auto tracked =
        world.With<PrimitiveComponent>(component, [](PrimitiveComponent& primitive) noexcept {
            return primitive.IsNavigationTracked();
        });
    return tracked && tracked.Value();
}

bool MoveBox(World& world, ObjectHandle box, const Vec3d& location) noexcept {
    auto moved = world.With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
        return value.SetRelativeLocation(location).IsOk();
    });
    return moved && moved.Value();
}

// volume 상자는 Static이므로 Movable로 바꾼 뒤 옮긴다(실행 중 volume을 움직이는 게임 코드와 같다).
bool MoveVolumeBox(World& world, ObjectHandle box, const Vec3d& location) noexcept {
    auto moved = world.With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
        return value.SetRelativeLocation(location).IsOk();
    });
    return moved && moved.Value();
}

// count번 Tick한다.
bool TickTimes(World& world, int count) noexcept {
    for (int i = 0; i < count; ++i) {
        if (!world.Tick(TickSeconds)) {
            return false;
        }
    }

    return true;
}

// 대기 tile이 빌 때까지 Tick한다(적어도 한 번).
bool FinishPending(World& world, NavigationWorldSubsystem& navigation) noexcept {
    for (int i = 0; i < MaxSettleTicks; ++i) {
        if (!world.Tick(TickSeconds)) {
            return false;
        }

        if (navigation.PendingTileCount() == 0u) {
            return true;
        }
    }

    return false;
}

// center에 scale 배율 경계 volume을 놓는다.
ObjectHandle SpawnBounds(World& world, const Vec3d& center, const Vec3d& scale) noexcept {
    auto volume = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), center, scale)));
    return volume ? volume.Value() : ObjectHandle{};
}

// 경계 volume의 상자 컴포넌트다.
ObjectHandle BoundsBoxOf(World& world, ObjectHandle volume) noexcept {
    auto box = world.With<NavMeshBoundsVolume>(
        volume, [](NavMeshBoundsVolume& value) noexcept { return value.BoundsComponentHandle(); });
    return box ? box.Value() : ObjectHandle{};
}

bool SetWalkerBlock(World& world, ObjectHandle box, CollisionResponse response) noexcept {
    auto set = world.With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
        return value.SetCollisionResponseToChannel(CollisionChannel::Pawn, response).IsOk() &&
               value.SetCollisionResponseToChannel(CollisionChannel::Vehicle, response).IsOk();
    });
    return set && set.Value();
}

TEST(NavSubsystem_StaticIgnoresChanges) {
    // 기본 Static(2.5절): Game World는 BeginPlay에 한 번 짓고 바뀜을 따라가지 않는다. 빌드 뒤 버린
    // 바뀜은 처음 한 번 Info다.
    IgnoredChangeCounter counter("runtimeGeneration is Static");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    SubsystemFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle bridge = fixture.AddFloors(NarrowBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(navigation->RuntimeGeneration() == NavRuntimeGeneration::Static);
    CHECK(!IsTracked(world, bridge));
    REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(BridgeHalfX, WideBridge, SlabHalfZ)).IsOk();
    }));
    REQUIRE(!fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(BridgeHalfX, WideBridge, SlabHalfZ))
                 .IsNull());
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(!Crosses(*navigation));
    (void)logs.Pump();
    CHECK(counter.notices == 1u);
}

TEST(NavSubsystem_ElementChangesRebuildOnTick) {
    // NV4a1·NV4a3a(2.5절, Dynamic): 관여 Primitive는 색인 채우기 때 표지가 켜지고,
    // 등록·이동·풀기·값 바뀜이 다음 Tick에 바뀐 tile을 다시 짓는다(전체 빌드는 BeginPlay 한 번 —
    // 단계마다 전체 빌드와 같은 tile byte). 관여 → 아님 전이도 짓고 표지를 끈다(그 뒤 이동은 짓지
    // 않는다).
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle bridge = fixture.AddFloors(NarrowBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(navigation->RuntimeGeneration() == NavRuntimeGeneration::Dynamic);
    CHECK(navigation->BuildCount() == 1u);
    CHECK(IsTracked(world, bridge));
    TileRebuilds rebuilds;

    // 넓은 다리를 새로 놓으면 다음 Tick에 건널 수 있다.
    const Vec3d bridgeAt(0.0, 0.0, -SlabHalfZ);
    const ObjectHandle wide = fixture.AddBox(bridgeAt, Vec3d(BridgeHalfX, WideBridge, SlabHalfZ));
    REQUIRE(!wide.IsNull());
    CHECK(!Crosses(*navigation));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));

    // 옮기면(bounds 아래로) 다음 Tick에 다시 짓고, 되돌리면 다시 건넌다.
    const Vec3d sunkenAt(0.0, 0.0, -SlabHalfZ - SunkenBridgeDepth);
    REQUIRE(MoveBox(world, wide, sunkenAt));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(!Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
    REQUIRE(MoveBox(world, wide, bridgeAt));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));

    // 관여 → 아님(Pawn·Vehicle Overlap)은 짓고 표지를 끈다. 그 뒤 이동은 짓지 않는다.
    REQUIRE(SetWalkerBlock(world, wide, CollisionResponse::Overlap));
    CHECK(!IsTracked(world, wide));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(!Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
    REQUIRE(MoveBox(world, wide, sunkenAt));
    REQUIRE(MoveBox(world, wide, bridgeAt));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(!rebuilds.Advanced(*navigation));

    // 다시 관여면 짓는다(한 Tick의 바뀜 여럿은 tile마다 한 번).
    REQUIRE(SetWalkerBlock(world, wide, CollisionResponse::Block));
    CHECK(IsTracked(world, wide));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));

    // 파괴는 그 프레임 끝에 등록을 풀고(Unregistered) 다음 Tick에 짓는다.
    REQUIRE(world.DestroyComponent(wide));
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(!Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
    CHECK(navigation->BuildCount() == 1u);
}

TEST(NavSubsystem_VolumeChangesRebuildOnTick) {
    // volume 상자(충돌 없음 — 관여 아님)도 따라간다(2.5절): 실행 중 modifier volume 놓기·area
    // 바꾸기·옮기기·지우기는 다음 Tick에 바뀐 tile을 다시 짓고(전체 빌드와 같은 byte), 경계
    // volume을 고정 높이 범위 밖으로 옮기면 0.5초 뒤 전체 다시 짓기다(4.10절 NV4a3b).
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    auto bounds = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)));
    REQUIRE(bounds);
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(Crosses(*navigation));
    const Vec3d bridgeTop(0.0, 0.0, 0.0);
    CHECK(AreaUnder(*navigation, bridgeTop) == static_cast<int>(NavAreaDefault));
    const ObjectHandle boundsBox =
        world
            .With<NavMeshBoundsVolume>(
                bounds.Value(),
                [](NavMeshBoundsVolume& volume) noexcept { return volume.BoundsComponentHandle(); })
            .Value();
    CHECK(IsTracked(world, boundsBox));

    // 다리 위에 Obstacle volume을 놓는다(등록과 area 바뀜이 한 Tick — 한 번 짓는다).
    auto obstacle = fixture.settings.names.TryIntern(NavAreaObstacleName);
    REQUIRE(obstacle);
    auto modifier = world.SpawnActor<NavModifierVolume>(SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d(0.0, 0.0, -SlabHalfZ), RoadVolumeScale)));
    REQUIRE(modifier);
    REQUIRE(
        world.With<NavModifierVolume>(modifier.Value(), [&](NavModifierVolume& volume) noexcept {
            volume.SetArea(obstacle.Value());
        }));
    const ObjectHandle volumeBox =
        world
            .With<NavModifierVolume>(
                modifier.Value(),
                [](NavModifierVolume& volume) noexcept { return volume.VolumeComponentHandle(); })
            .Value();
    CHECK(IsTracked(world, volumeBox));
    TileRebuilds rebuilds;
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(AreaUnder(*navigation, bridgeTop) == static_cast<int>(NavAreaObstacle));
    CHECK(MatchesFullBuild(world, *navigation));

    // 같은 값은 바뀜이 아니다. 빈 area(Null — 구멍)로 바꾸면 건널 수 없다.
    REQUIRE(
        world.With<NavModifierVolume>(modifier.Value(), [&](NavModifierVolume& volume) noexcept {
            volume.SetArea(obstacle.Value());
            volume.SetAreaToReplace(Name());
        }));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(!rebuilds.Advanced(*navigation));
    REQUIRE(world.With<NavModifierVolume>(
        modifier.Value(), [&](NavModifierVolume& volume) noexcept { volume.SetArea(Name()); }));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(!Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));

    // volume을 옮기면(다리 밖 높이로) 다시 건넌다.
    REQUIRE(MoveVolumeBox(world, volumeBox, Vec3d(0.0, 0.0, SunkenBridgeDepth)));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
    REQUIRE(MoveVolumeBox(world, volumeBox, Vec3d(0.0, 0.0, -SlabHalfZ)));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(!Crosses(*navigation));

    // volume Actor를 지우면 다시 건넌다(프레임 끝 등록 풀기 뒤 Tick).
    REQUIRE(world.DestroyActor(modifier.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
    CHECK(navigation->BuildCount() == 1u);

    // 경계 volume을 바닥 위로 옮기면 지연 뒤 전체 다시 짓기로 navmesh가 비고, 되돌리면 다시
    // 짓는다.
    REQUIRE(MoveVolumeBox(world, boundsBox, Vec3d(0.0, 0.0, BoundsLiftHeight)));
    REQUIRE(TickTimes(world, BoundsDelayTicks + 2));
    CHECK(navigation->BuildCount() == 2u);
    CHECK(!Crosses(*navigation));
    REQUIRE(MoveVolumeBox(world, boundsBox, Vec3d::Zero()));
    REQUIRE(TickTimes(world, BoundsDelayTicks + 2));
    CHECK(navigation->BuildCount() == 3u);
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_ObstacleMoveRebuildsOnTick) {
    // 동적 장애물은 관여라 따라가고, 옮기면 칠한 자리가 따라간다(Dynamic).
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    const Vec3d left(-PathEndX, 0.0, 50.0);
    const Vec3d right(PathEndX, 0.0, 50.0);
    const ObjectHandle box = fixture.AddBox(left, ObstacleHalf);
    REQUIRE(!box.IsNull());
    REQUIRE(world.With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { value.SetDynamicObstacle(true); }));
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(IsTracked(world, box));
    CHECK(AreaUnder(*navigation, {-PathEndX, 0.0, 0.0}) == static_cast<int>(NavAreaObstacle));
    REQUIRE(MoveBox(world, box, right));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(navigation->TileRebuildCount() > 0u);
    CHECK(AreaUnder(*navigation, {-PathEndX, 0.0, 0.0}) == static_cast<int>(NavAreaDefault));
    CHECK(AreaUnder(*navigation, {PathEndX, 0.0, 0.0}) == static_cast<int>(NavAreaObstacle));
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_ModifiersOnlyIgnoresGeometry) {
    // DynamicModifiersOnly(2.5절): 형상 바뀜은 짓지 않고 장애물·modifier volume 바뀜만 짓는다.
    // 버린 형상 바뀜은 처음 한 번 Info다(NV4a3a 재확인 L2).
    IgnoredChangeCounter counter("runtimeGeneration is DynamicModifiersOnly");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    SubsystemFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle bridge = fixture.AddFloors(NarrowBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(navigation->RuntimeGeneration() == NavRuntimeGeneration::DynamicModifiersOnly);
    REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(BridgeHalfX, WideBridge, SlabHalfZ)).IsOk();
    }));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(navigation->TileRebuildCount() == 0u);
    CHECK(navigation->PendingTileCount() == 0u);
    CHECK(!IsTracked(world, bridge));
    CHECK(!Crosses(*navigation));
    (void)logs.Pump();
    CHECK(counter.notices == 1u);
    // 지은 뒤에 놓았으므로 형상은 표면에 없다. 장애물로 바꾸면 바닥에 칠한다.
    const ObjectHandle box = fixture.AddBox(Vec3d(-PathEndX, 0.0, 50.0), ObstacleHalf);
    REQUIRE(!box.IsNull());
    TileRebuilds rebuilds;
    REQUIRE(world.With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { value.SetDynamicObstacle(true); }));
    CHECK(IsTracked(world, box));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(AreaUnder(*navigation, {-PathEndX, 0.0, 0.0}) == static_cast<int>(NavAreaObstacle));

    // 장애물을 끄면(형상이 된다 — 따라가지 않는 종류) 칠한 자리가 없어진다.
    REQUIRE(world.With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { value.SetDynamicObstacle(false); }));
    CHECK(!IsTracked(world, box));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(AreaUnder(*navigation, {-PathEndX, 0.0, 0.0}) != static_cast<int>(NavAreaObstacle));

    // 형상은 전체 빌드 때 것으로 고정된다(4.10절 NV4a3a 리뷰 M2 — UE game-static navmesh): 장애물을
    // 다리 위로 옮겨 다리 tile을 다시 지어도 넓힌 다리는 들어오지 않는다.
    REQUIRE(world.With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { value.SetDynamicObstacle(true); }));
    REQUIRE(MoveBox(world, box, Vec3d(0.0, 0.0, 50.0)));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(!Crosses(*navigation));
    CHECK(
        !navigation->AgentNavMesh(0).ProjectPoint(Vec3d(-120.0, 90.0, 0.0), Vec3d(5.0, 5.0, 50.0)));
    (void)logs.Pump();
    CHECK(counter.notices == 1u);
}

TEST(NavSubsystem_RotatedMoveMatchesFull) {
    // 색인 상자는 navigation 입력(충돌 형상) 범위이고, 이동은 그 컴포넌트 공간 상자를 새
    // transform으로 옮긴다(다시 모으지 않는다 — 4.10절 NV4a3a 리뷰 M1). 긴 벽을 돌리며 옮겨도 옛·새
    // 자리가 닿는 tile을 모두 다시 지어 전체 빌드와 같다.
    const Vec3d longHalf(2000.0, 150.0, 50.0);
    constexpr double TurnYaw = 30.0;
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(
        !fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ))
             .IsNull());
    const ObjectHandle wall = fixture.AddBox(Vec3d(0.0, -1000.0, 50.0), longHalf);
    REQUIRE(!wall.IsNull());
    REQUIRE(world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale))));
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    auto turned = world.With<BoxComponent>(wall, [&](BoxComponent& value) noexcept {
        return value
            .SetRelativeTransform(Transform(Rotator<double>(0.0, TurnYaw, 0.0).ToQuaternion(),
                                            Vec3d(0.0, 1000.0, 50.0), Vec3d::One()))
            .IsOk();
    });
    REQUIRE(turned);
    REQUIRE(turned.Value());
    uint64 ticks = 0;
    do {
        REQUIRE(world.Tick(1.0 / 60.0));
        ++ticks;
    } while (navigation->PendingTileCount() > 0u && ticks < 64u);

    CHECK(navigation->PendingTileCount() == 0u);
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_RedirtyKeepsPendingTiles) {
    // 대기 중인 tile이 다시 바뀌면 자리를 지키고 한 번만 남는다. 이미 다시 지은 tile만 뒤에 다시
    // 선다(4.10절 NV4a3a 리뷰 L3).
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle floor =
        fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ));
    REQUIRE(!floor.IsNull());
    REQUIRE(world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale))));
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    auto resize = [&](double half) noexcept {
        return world.With<BoxComponent>(floor, [&](BoxComponent& box) noexcept {
            return box.SetBoxExtent(Vec3d(half, half, SlabHalfZ)).IsOk();
        });
    };

    REQUIRE(resize(WideFloorHalf * 0.5));
    REQUIRE(world.Tick(1.0 / 60.0));
    const usize total =
        static_cast<usize>(navigation->TileRebuildCount()) + navigation->PendingTileCount();
    REQUIRE(total > 2u * MaxTileRebuildsPerTick);

    // 되돌리면 같은 tile 집합이 바뀐다: 대기 중 것은 그대로, 지은 8개만 다시 선다.
    REQUIRE(resize(WideFloorHalf));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->TileRebuildCount() == 2u * MaxTileRebuildsPerTick);
    CHECK(navigation->PendingTileCount() == total - MaxTileRebuildsPerTick);
    uint64 ticks = 0;
    while (navigation->PendingTileCount() > 0u && ticks < total) {
        REQUIRE(world.Tick(1.0 / 60.0));
        ++ticks;
    }

    CHECK(navigation->PendingTileCount() == 0u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_TileRebuildsPerTickLimit) {
    // 넓은 바뀜은 agent마다 Tick당 8 tile씩 다시 짓고(navmesh가 바뀐 묶음마다 판 + 1 — 없던 자리의
    // 빈 tile만이면 그대로) 대기가 빌 때까지 이어간다 (4.10절 NV4a3a). 끝나면 전체 빌드와 같은 tile
    // byte다.
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle floor =
        fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ));
    REQUIRE(!floor.IsNull());
    REQUIRE(world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale))));
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentNavMesh(0).IsValid());

    // 바닥을 줄이면 옛 상자(바닥 전체)가 덮는 tile을 모두 다시 짓는다.
    REQUIRE(world.With<BoxComponent>(floor, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(WideFloorHalf * 0.5, WideFloorHalf * 0.5, SlabHalfZ)).IsOk();
    }));
    const uint64 version = navigation->AgentNavMesh(0).Version();
    REQUIRE(world.Tick(1.0 / 60.0));
    const usize total =
        static_cast<usize>(navigation->TileRebuildCount()) + navigation->PendingTileCount();
    REQUIRE(total > 2u * MaxTileRebuildsPerTick);
    CHECK(navigation->TileRebuildCount() == MaxTileRebuildsPerTick);
    CHECK(navigation->AgentNavMesh(0).Version() <= version + 1u);
    uint64 ticks = 1;
    while (navigation->PendingTileCount() > 0u && ticks < total) {
        REQUIRE(world.Tick(1.0 / 60.0));
        ++ticks;
    }

    CHECK(navigation->PendingTileCount() == 0u);
    CHECK(navigation->TileRebuildCount() == total);
    CHECK(ticks == (total + MaxTileRebuildsPerTick - 1u) / MaxTileRebuildsPerTick);
    CHECK(navigation->AgentNavMesh(0).Version() > version);
    CHECK(navigation->AgentNavMesh(0).Version() <= version + ticks);
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_EditorDropsChangesBeforeFirstBuild) {
    // Editor World는 첫 Rebuild 전 통지를 버린다(색인 채우기가 덮는다 — 4.10절 NV4a3a).
    SubsystemFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    const ObjectHandle bridge = fixture.AddFloors(NarrowBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(fixture.AddVolume());
    CHECK(!IsTracked(world, bridge));
    REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(BridgeHalfX, WideBridge, SlabHalfZ)).IsOk();
    }));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->PendingTileCount() == 0u);
    CHECK(navigation->TileRebuildCount() == 0u);
    REQUIRE(navigation->Rebuild());
    CHECK(IsTracked(world, bridge));
    CHECK(Crosses(*navigation));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->TileRebuildCount() == 0u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_BoundsChangesRebuildTiles) {
    // 경계 volume 바뀜은 합 상자가 그대로면 tile로 다시 짓는다(4.10절 NV4a3b): 가운데 경계를 지우면
    // 다리 tile이 빠지고, 다시 놓거나 옮기면 다시 짓는다. 전체 빌드 수는 그대로이고 tile byte는
    // 전체 빌드와 같다.
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(!SpawnBounds(world, Vec3d(-SideBoundsX, 0.0, 0.0), SideBoundsScale).IsNull());
    REQUIRE(!SpawnBounds(world, Vec3d(SideBoundsX, 0.0, 0.0), SideBoundsScale).IsNull());
    ObjectHandle middle = SpawnBounds(world, Vec3d::Zero(), MiddleBoundsScale);
    REQUIRE(!middle.IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(Crosses(*navigation));
    TileRebuilds rebuilds;

    // 가운데 경계를 지우면(프레임 끝 등록 풀기 뒤 Tick) 다리 가운데가 경계 밖이라 건너지 못한다.
    REQUIRE(world.DestroyActor(middle));
    REQUIRE(world.Tick(TickSeconds));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(!Crosses(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));

    // 다시 놓으면 건넌다.
    middle = SpawnBounds(world, Vec3d::Zero(), MiddleBoundsScale);
    REQUIRE(!middle.IsNull());
    REQUIRE(FinishPending(world, *navigation));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(Crosses(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));

    // 합 상자 안에서 옮기면 옛·새 자리 tile을 다시 짓는다.
    const ObjectHandle middleBox = BoundsBoxOf(world, middle);
    REQUIRE(!middleBox.IsNull());
    REQUIRE(MoveVolumeBox(world, middleBox, Vec3d(0.0, MiddleShiftY, 0.0)));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(rebuilds.Advanced(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));
    REQUIRE(MoveVolumeBox(world, middleBox, Vec3d::Zero()));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(Crosses(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_BoundsRebuildWaitsForDelay) {
    // 고정 범위를 넘는 경계 바뀜은 마지막 바뀜 0.5초 뒤 전체 다시 짓기다(4.10절 NV4a3b). 그동안
    // 질의는 이전 navmesh이고, 세는 중 다시 바뀌면 처음부터 다시 센다. 경계가 모두 없어지면 지연 뒤
    // navmesh가 빈다.
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    const ObjectHandle volume = SpawnBounds(world, Vec3d::Zero(), VolumeScale);
    REQUIRE(!volume.IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    const ObjectHandle box = BoundsBoxOf(world, volume);
    REQUIRE(!box.IsNull());
    const Vec3d lifted(0.0, 0.0, BoundsLiftHeight);

    // 옮긴 Tick부터 지연 직전까지는 이전 navmesh다.
    REQUIRE(MoveVolumeBox(world, box, lifted));
    REQUIRE(TickTimes(world, BoundsDelayTicks));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(Crosses(*navigation));
    REQUIRE(TickTimes(world, 2));
    CHECK(navigation->BuildCount() == 2u);
    CHECK(!Crosses(*navigation));

    // 세는 중 다시 옮기면 다시 센다(처음 옮긴 뒤 0.6초가 지나도 아직이다).
    const int partTicks = BoundsDelayTicks * 3 / 5;
    REQUIRE(MoveVolumeBox(world, box, Vec3d::Zero()));
    REQUIRE(TickTimes(world, partTicks));
    REQUIRE(MoveVolumeBox(world, box, lifted));
    REQUIRE(TickTimes(world, partTicks));
    CHECK(navigation->BuildCount() == 2u);
    REQUIRE(TickTimes(world, BoundsDelayTicks - partTicks + 2));
    CHECK(navigation->BuildCount() == 3u);
    REQUIRE(MoveVolumeBox(world, box, Vec3d::Zero()));
    REQUIRE(TickTimes(world, BoundsDelayTicks + 2));
    CHECK(navigation->BuildCount() == 4u);
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));

    // 경계 volume을 지우면 지연 동안은 이전 navmesh가 질의에 남고(리뷰 L4), 지연 뒤 navmesh가 빈다.
    REQUIRE(world.DestroyActor(volume));
    REQUIRE(TickTimes(world, BoundsDelayTicks));
    CHECK(navigation->BuildCount() == 4u);
    CHECK(Crosses(*navigation));
    REQUIRE(TickTimes(world, 3));
    CHECK(navigation->BuildCount() == 5u);
    CHECK(!navigation->AgentNavMesh(0).IsValid());
}

TEST(NavSubsystem_LargeBoundsChangeWaitsForDelay) {
    // 합 상자는 그대로라도 다시 지을 tile이 상한(32)보다 많은 경계 바뀜은 지연 전체 다시
    // 짓기다(4.10절 NV4a3b 리뷰 M1): 넓은 경계를 지우고 모서리 경계 둘만 남기면 tile로 다시 짓지
    // 않는다.
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(
        !fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ))
             .IsNull());
    const ObjectHandle wide = SpawnBounds(world, Vec3d::Zero(), WideVolumeScale);
    REQUIRE(!wide.IsNull());
    REQUIRE(
        !SpawnBounds(world, Vec3d(-CornerBoundsOffset, -CornerBoundsOffset, 0.0), CornerBoundsScale)
             .IsNull());
    REQUIRE(
        !SpawnBounds(world, Vec3d(CornerBoundsOffset, CornerBoundsOffset, 0.0), CornerBoundsScale)
             .IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentNavMesh(0).IsValid());

    REQUIRE(world.DestroyActor(wide));
    REQUIRE(TickTimes(world, BoundsDelayTicks));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(navigation->TileRebuildCount() == 0u);
    CHECK(navigation->PendingTileCount() == 0u);
    REQUIRE(TickTimes(world, 3));
    CHECK(navigation->BuildCount() == 2u);
    CHECK(navigation->TileRebuildCount() == 0u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_ModifiersOnlyIgnoresBounds) {
    // DynamicModifiersOnly는 경계 volume 바뀜을 받지 않는다(UE IsGeometryRebuildDisabled).
    SubsystemFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    const ObjectHandle volume = SpawnBounds(world, Vec3d::Zero(), VolumeScale);
    REQUIRE(!volume.IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(MoveVolumeBox(world, BoundsBoxOf(world, volume), Vec3d(0.0, 0.0, BoundsLiftHeight)));
    REQUIRE(TickTimes(world, BoundsDelayTicks + 2));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(navigation->TileRebuildCount() == 0u);
    CHECK(Crosses(*navigation));
}

TEST(NavSubsystem_CollectWarningOncePerTarget) {
    // 수집 Warning은 대상 컴포넌트·종류마다 한 번이다(4.10절 NV4a3b): 모르는 area 이름의 장애물을
    // 여러 번 다시 모아도 하나, 다른 대상은 따로, 전체 빌드 뒤에는 다시 하나씩이다(리뷰 L2).
    WarningCounter counter("area modifier of component #");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    auto unknown = fixture.settings.names.TryIntern("NotAnArea");
    REQUIRE(unknown);
    auto addObstacle = [&](const Vec3d& location) noexcept {
        const ObjectHandle box = fixture.AddBox(location, ObstacleHalf);
        const bool set =
            !box.IsNull() && world.With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
                value.SetDynamicObstacle(true);
                value.SetDynamicObstacleArea(unknown.Value());
            });
        return set ? box : ObjectHandle{};
    };
    const ObjectHandle first = addObstacle(Vec3d(-PathEndX, 0.0, 50.0));
    REQUIRE(!first.IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);

    REQUIRE(MoveBox(world, first, Vec3d(-PathEndX, 100.0, 50.0)));
    REQUIRE(FinishPending(world, *navigation));
    REQUIRE(MoveBox(world, first, Vec3d(-PathEndX, -100.0, 50.0)));
    REQUIRE(FinishPending(world, *navigation));
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);

    REQUIRE(!addObstacle(Vec3d(PathEndX, 0.0, 50.0)).IsNull());
    REQUIRE(FinishPending(world, *navigation));
    (void)logs.Pump();
    CHECK(counter.warnings == 2u);

    REQUIRE(navigation->Rebuild());
    (void)logs.Pump();
    CHECK(counter.warnings == 4u);
    REQUIRE(MoveBox(world, first, Vec3d(-PathEndX, 0.0, 50.0)));
    REQUIRE(FinishPending(world, *navigation));
    (void)logs.Pump();
    CHECK(counter.warnings == 4u);
}

TEST(NavCollectWarnings_KindsSeparate) {
    // 같은 대상이라도 종류(형상·modifier)마다 따로 한 번이고, Clear 뒤에는 다시 처음이다.
    NavCollectWarnings warnings;
    ObjectHandle target;
    target.registry = 1;
    target.slot = 7;
    target.generation = 1;
    ObjectHandle other = target;
    other.slot = 8;
    CHECK(warnings.MarkWarned(target, NavCollectWarningKind::Modifier));
    CHECK(!warnings.MarkWarned(target, NavCollectWarningKind::Modifier));
    CHECK(warnings.HasWarned(target, NavCollectWarningKind::Modifier));
    CHECK(!warnings.HasWarned(target, NavCollectWarningKind::Geometry));
    CHECK(warnings.MarkWarned(target, NavCollectWarningKind::Geometry));
    CHECK(warnings.MarkWarned(other, NavCollectWarningKind::Modifier));
    warnings.Clear();
    CHECK(!warnings.HasWarned(target, NavCollectWarningKind::Geometry));
    CHECK(warnings.MarkWarned(target, NavCollectWarningKind::Modifier));
}

TEST(NavSubsystem_LargeDirtyAreaWarns) {
    // 설정 문턱보다 가장 긴 변이 큰 dirty 영역은 Game World에서 Warning이다(UE
    // DirtyAreaWarningSizeThreshold — 4.10절 NV4a3b). 작은 영역, 게임을 끝낸 World의 정리, Editor
    // World는 없다.
    WarningCounter counter("oversized navigation dirty area");
    uint32 gameWarnings = 0;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    {
        SubsystemFixture fixture{StringView(LargeAreaLayer)};
        REQUIRE(fixture.registered);
        REQUIRE(fixture.layered);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        const ObjectHandle bridge = fixture.AddFloors(NarrowBridge);
        REQUIRE(!bridge.IsNull());
        REQUIRE(fixture.AddVolume());
        REQUIRE(world.BeginPlay());
        REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& box) noexcept {
            return box.SetBoxExtent(Vec3d(BridgeHalfX, WideBridge, SlabHalfZ)).IsOk();
        }));
        REQUIRE(world.Tick(TickSeconds));
        (void)logs.Pump();
        CHECK(counter.warnings == 0u);
        // 등록·크기·위치 통지마다 큰 영역이다.
        REQUIRE(!fixture.AddBox(Vec3d(0.0, 0.0, 50.0), LargeBoxHalf).IsNull());
        REQUIRE(world.Tick(TickSeconds));
        (void)logs.Pump();
        CHECK(counter.warnings > 0u);
        gameWarnings = counter.warnings;
    }

    // World 정리(EndPlay의 Actor 해제)는 영역을 쌓지 않는다.
    (void)logs.Pump();
    CHECK(counter.warnings == gameWarnings);
    SubsystemFixture editor(StringView(LargeAreaLayer), WorldKind::Editor);
    REQUIRE(editor.registered);
    REQUIRE(editor.layered);
    REQUIRE(editor.synced);
    World& world = *editor.world;
    REQUIRE(world.Initialize());
    REQUIRE(!editor.AddFloors(NarrowBridge).IsNull());
    REQUIRE(editor.AddVolume());
    NavigationWorldSubsystem* navigation = editor.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->Rebuild());
    REQUIRE(!editor.AddBox(Vec3d(0.0, 0.0, 50.0), LargeBoxHalf).IsNull());
    REQUIRE(world.Tick(TickSeconds));
    (void)logs.Pump();
    CHECK(counter.warnings == gameWarnings);
}

// worker tile job 시험(4.10절 NV4b)의 도구다.

// worker job 상한 1 층이다(2.5절 maxSimultaneousTileJobs).
constexpr const char* OneTileJobLayer =
    R"({ "Navigation": { "runtimeGeneration": "Dynamic", "maxSimultaneousTileJobs": 1 } })";
// agent 둘(Small·Large)의 Dynamic 층이다.
constexpr const char* TwoAgentsDynamicLayer = R"({
  "Navigation": {
    "runtimeGeneration": "Dynamic",
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Large", "agent": { "radius": 120, "height": 200 } }
    ]
  }
})";
// job과 대기가 끝날 때까지 도는 Tick 상한이다(job 하나씩이어도 넓은 경계 tile 수보다 크다).
constexpr int MaxJobSettleTicks = 1024;
// 경계보다 넓은 바닥 반 크기(cm)와 줄인 반 크기다(줄이면 모든 경계 tile이 바뀐다).
constexpr double CoveringFloorHalf = 4000.0;
constexpr double ShrunkFloorHalf = 1500.0;
// 바닥을 경계 높이 범위 아래로 묻는 깊이(cm)다.
constexpr double FloorBuryDepth = 1500.0;
// tile 하나만 바꾸는 작은 상자다: 반 크기와 놓는 tile 가운데(경계 중심이 원점이라 tile 원점도
// 원점 — tile 폭 988의 반), 같은 tile 안에서 옮기는 거리(cm)다.
constexpr double MarkerHalf = 50.0;
constexpr double MarkerTileCenter = 494.0;
constexpr double MarkerNudge = 20.0;
// 넓은 경계 모서리 쪽 seed(월드 cm)다.
const Vec3d CornerSeed(-2500.0, -2500.0, 0.0);

// 넓은 경계 하나와 경계보다 넓은 바닥을 놓고 BeginPlay한다. marker가 있으면 BeginPlay 전에 tile
// 가운데 바닥 위에 작은 상자를 두고 돌려준다. 바닥 component다(실패면 빈 handle).
ObjectHandle BeginCoveringFloor(SubsystemFixture& fixture,
                                ObjectHandle* marker = nullptr) noexcept {
    World& world = *fixture.world;
    if (!world.Initialize()) {
        return {};
    }

    if (marker != nullptr) {
        *marker = fixture.AddBox(Vec3d(MarkerTileCenter, MarkerTileCenter, MarkerHalf),
                                 Vec3d(MarkerHalf, MarkerHalf, MarkerHalf));
        if (marker->IsNull()) {
            return {};
        }
    }

    const ObjectHandle floor = fixture.AddBox(
        Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(CoveringFloorHalf, CoveringFloorHalf, SlabHalfZ));
    if (floor.IsNull() ||
        !world.SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale))) ||
        !world.BeginPlay()) {
        return {};
    }

    return floor;
}

bool ResizeFloor(World& world, ObjectHandle floor, double half) noexcept {
    auto resized = world.With<BoxComponent>(floor, [&](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(half, half, SlabHalfZ)).IsOk();
    });
    return resized && resized.Value();
}

// 짓는 job을 기다려 다음 Tick이 거두게 하며, 대기와 job이 모두 빌 때까지 Tick한다.
bool FinishTileJobs(World& world, NavigationWorldSubsystem& navigation) noexcept {
    for (int i = 0; i < MaxJobSettleTicks; ++i) {
        navigation.WaitForTileJobs();
        if (!world.Tick(TickSeconds)) {
            return false;
        }

        if (navigation.PendingTileCount() + navigation.RunningTileJobCount() == 0u) {
            return true;
        }
    }

    return false;
}

// agent 0 경계 tile 가운데 짓는 중인 좌표 하나다.
bool FindBuildingTile(NavigationWorldSubsystem& navigation, NavTileCoord& out) noexcept {
    Array<NavTileCoord> coords(DataAllocator());
    if (!NavMeshBuilder::AppendBoundsTiles(navigation.AgentNavMesh(0), coords)) {
        return false;
    }

    for (const NavTileCoord& coord : coords) {
        if (navigation.IsTileBuilding(0, coord)) {
            out = coord;
            return true;
        }
    }

    return false;
}

TEST(NavTileJobs_SubmitUpToLimit) {
    // NV4b(4.10절): Dynamic World에 scheduler가 있으면 바뀐 tile을 worker job으로 짓는다. 짓는
    // job은 모든 agent 합 min(worker 수, maxSimultaneousTileJobs)개까지이고, 막힌 동안 Tick해도 더
    // 내지 않는다. 끝까지 돌리면 전체 빌드와 같은 tile byte다(전체 빌드는 BeginPlay 한 번).
    struct LimitCase {
        uint32 workers;
        const char* layer;
        usize limit;
    };

    const LimitCase cases[] = {{1, DynamicLayer, 1}, {2, DynamicLayer, 2}, {2, OneTileJobLayer, 1}};
    for (const LimitCase& limitCase : cases) {
        TileWorkers workers(limitCase.workers);
        REQUIRE(workers.started);
        TestGate gate;
        TileJobHooksScope hooks(gate);
        SubsystemFixture fixture(StringView(limitCase.layer), WorldKind::Game, nullptr,
                                 &workers.scheduler);
        GateOpener opener(gate);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        const ObjectHandle floor = BeginCoveringFloor(fixture);
        REQUIRE(!floor.IsNull());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);

        REQUIRE(ResizeFloor(world, floor, ShrunkFloorHalf));
        REQUIRE(world.Tick(TickSeconds));
        REQUIRE(navigation->RunningTileJobCount() == limitCase.limit);
        for (usize i = 0; i < limitCase.limit; ++i) {
            REQUIRE(gate.WaitEntered());
        }

        REQUIRE(world.Tick(TickSeconds));
        CHECK(navigation->RunningTileJobCount() == limitCase.limit);
        CHECK(gate.Entries() == limitCase.limit);
        CHECK(navigation->PendingTileCount() > 0u);

        gate.Open();
        REQUIRE(FinishTileJobs(world, *navigation));
        CHECK(gate.Entries() > limitCase.limit);
        CHECK(navigation->BuildCount() == 1u);
        CHECK(MatchesFullBuild(world, *navigation));
    }
}

// agent 경계 tile 가운데 짓는 중인 좌표 수다.
usize BuildingTileCount(NavigationWorldSubsystem& navigation, usize agent) noexcept {
    Array<NavTileCoord> coords(DataAllocator());
    if (!NavMeshBuilder::AppendBoundsTiles(navigation.AgentNavMesh(agent), coords)) {
        return 0;
    }

    usize count = 0;
    for (const NavTileCoord& coord : coords) {
        count += navigation.IsTileBuilding(agent, coord) ? 1u : 0u;
    }

    return count;
}

TEST(NavTileJobs_AgentsShareLimitAndRotate) {
    // agent 둘은 합 상한(worker 2)을 나눠 쓰고, Tick마다 채우기 시작하는 agent가 돈다(4.10절 NV4b
    // 교차검증 M2 — 한 agent의 독점 방지). 첫 Tick은 한 agent가 두 칸을 채우고, 그 job을 거둔
    // 다음 Tick은 다른 agent가 채운다(거둘 때까지 짓는 중이다).
    TileWorkers workers(2);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    SubsystemFixture fixture(StringView(TwoAgentsDynamicLayer), WorldKind::Game, nullptr,
                             &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const ObjectHandle floor = BeginCoveringFloor(fixture);
    REQUIRE(!floor.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentCount() == 2u);
    constexpr usize Limit = 2;

    REQUIRE(ResizeFloor(world, floor, ShrunkFloorHalf));
    REQUIRE(world.Tick(TickSeconds));
    REQUIRE(navigation->RunningTileJobCount() == Limit);
    REQUIRE(gate.WaitEntered());
    REQUIRE(gate.WaitEntered());
    const usize first = BuildingTileCount(*navigation, 0) == Limit ? 0u : 1u;
    const usize second = 1u - first;
    CHECK(BuildingTileCount(*navigation, first) == Limit);
    CHECK(BuildingTileCount(*navigation, second) == 0u);

    gate.Open();
    navigation->WaitForTileJobs();
    REQUIRE(world.Tick(TickSeconds));
    CHECK(BuildingTileCount(*navigation, first) == 0u);
    CHECK(BuildingTileCount(*navigation, second) == Limit);

    REQUIRE(FinishTileJobs(world, *navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavTileJobs_RedirtyBuildingTile) {
    // 짓는 중 좌표가 다시 바뀌면 대기에도 서고(짓는 중이기도 하다) job이 끝난 뒤 다시 짓는다(늦게
    // 끝난 job이 새 결과를 덮지 않는다 — 4.10절 NV4b 교차검증 M1). 빈 job 칸에서 Submit이 실패해
    // 동기 경로로 넘어가도 짓는 중 좌표는 건너뛰고(그 Tick에 다른 좌표 8개를 짓는다), 끝까지
    // 돌리면 전체 빌드와 같다. tile 하나만 바꾸는 작은 상자로 job 하나만 내 칸 하나를 비워 둔다.
    const bool modes[] = {false, true};
    for (const bool failSubmit : modes) {
        TileWorkers workers(2);
        REQUIRE(workers.started);
        TestGate gate;
        TileJobHooksScope hooks(gate);
        SubsystemFixture fixture(StringView(DynamicLayer), WorldKind::Game, nullptr,
                                 &workers.scheduler);
        GateOpener opener(gate);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        ObjectHandle marker;
        const ObjectHandle floor = BeginCoveringFloor(fixture, &marker);
        REQUIRE(!floor.IsNull());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);

        // 상자가 놓인 tile을 찾는다(그 가운데가 상자 XY다).
        Result<NavTileBuildContext> context =
            NavMeshBuilder::CaptureTileContext(navigation->AgentNavMesh(0));
        REQUIRE(context);
        Array<NavTileCoord> coords(DataAllocator());
        REQUIRE(NavMeshBuilder::AppendBoundsTiles(navigation->AgentNavMesh(0), coords));
        NavTileCoord building{};
        bool found = false;
        for (const NavTileCoord& coord : coords) {
            const Vec3d center = context.Value().TileCenter(coord);
            if (center.x == MarkerTileCenter && center.y == MarkerTileCenter) {
                building = coord;
                found = true;
            }
        }

        REQUIRE(found);
        REQUIRE(MoveBox(world, marker,
                        Vec3d(MarkerTileCenter + MarkerNudge, MarkerTileCenter, MarkerHalf)));
        REQUIRE(world.Tick(TickSeconds));
        REQUIRE(navigation->RunningTileJobCount() == 1u);
        REQUIRE(gate.WaitEntered());
        CHECK(navigation->IsTileBuilding(0, building));
        CHECK(!navigation->IsTilePending(0, building));
        const uint64 rebuilt = navigation->TileRebuildCount();

        // 바닥을 줄이면 모든 경계 tile이 다시 바뀐다(짓는 중 좌표 포함).
        REQUIRE(ResizeFloor(world, floor, ShrunkFloorHalf));
        if (failSubmit) {
            hooks.FailSubmit(ErrorCode::ShuttingDown);
        }

        REQUIRE(world.Tick(TickSeconds));
        CHECK(navigation->IsTileBuilding(0, building));
        CHECK(navigation->IsTilePending(0, building));
        CHECK(navigation->RunningTileJobCount() == (failSubmit ? 1u : 2u));
        CHECK(navigation->TileRebuildCount() ==
              rebuilt + (failSubmit ? MaxTileRebuildsPerTick : 0u));

        gate.Open();
        REQUIRE(FinishTileJobs(world, *navigation));
        CHECK(!navigation->IsTilePending(0, building));
        CHECK(!navigation->IsTileBuilding(0, building));
        if (failSubmit) {
            CHECK(gate.Entries() == 1u);
        } else {
            CHECK(gate.Entries() > 2u);
        }

        CHECK(navigation->BuildCount() == 1u);
        CHECK(MatchesFullBuild(world, *navigation));
    }
}

TEST(NavTileJobs_RebuildDiscardsJobs) {
    // 짓는 중 Rebuild는 job 결과를 버린다(4.10절 NV4b — UE DiscardCurrentBuildingTasks): 시작 전
    // job은 회수하고(몸체가 돌지 않는다) 실행에 들어간 job은 기다려 버린다(gate를 연 뒤라 이미
    // 끝났을 수 있다 — 리뷰 L2). 어느 쪽이든 다시 지은
    // navmesh에 옛 결과가 들어가지 않는다(TileRebuildCount 그대로, 전체 빌드와 같은 byte).
    const bool modes[] = {false, true};
    for (const bool started : modes) {
        TestGate blocker;
        TileWorkers workers(1);
        REQUIRE(workers.started);
        TestGate gate;
        TileJobHooksScope hooks(gate);
        SubsystemFixture fixture(StringView(DynamicLayer), WorldKind::Game, nullptr,
                                 &workers.scheduler);
        GateOpener openGate(gate);
        GateOpener openBlocker(blocker);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        const ObjectHandle floor = BeginCoveringFloor(fixture);
        REQUIRE(!floor.IsNull());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);

        // 시작 전 경우는 하나뿐인 worker를 막아 job이 Pending에 머물게 한다.
        WorkerTaskHandle blocking;
        if (!started) {
            auto body = Function<void(WorkerTaskContext&)>::TryCreate(
                workers.allocator, [&blocker](WorkerTaskContext&) noexcept { blocker.Pass(); });
            REQUIRE(body);
            auto task = workers.scheduler.Submit(Move(body.Value()));
            REQUIRE(task);
            blocking = Move(task.Value());
            REQUIRE(blocker.WaitEntered());
        }

        REQUIRE(ResizeFloor(world, floor, ShrunkFloorHalf));
        REQUIRE(world.Tick(TickSeconds));
        REQUIRE(navigation->RunningTileJobCount() == 1u);
        if (started) {
            // 몸체에 들어온 job은 회수할 수 없다(Rebuild가 끝나기를 기다린다).
            REQUIRE(gate.WaitEntered());
            gate.Open();
        }

        const uint64 rebuilt = navigation->TileRebuildCount();
        REQUIRE(navigation->Rebuild());
        CHECK(navigation->RunningTileJobCount() == 0u);
        CHECK(navigation->PendingTileCount() == 0u);
        CHECK(navigation->BuildCount() == 2u);
        blocker.Open();
        if (!started) {
            REQUIRE(blocking.Wait());
        }

        REQUIRE(TickTimes(world, 2));
        CHECK(navigation->TileRebuildCount() == rebuilt);
        CHECK(gate.Entries() == (started ? 1u : 0u));
        CHECK(MatchesFullBuild(world, *navigation));
    }
}

TEST(NavTileJobs_EndPlayAndDeinitializeDiscard) {
    // 게임 끝과 정리는 짓는 job을 거두지 않고 버린다(실행 중이면 끝나기를 기다린다 — job이 World
    // 보다 오래 살지 않는다).
    const bool modes[] = {true, false};
    for (const bool endPlay : modes) {
        TileWorkers workers(1);
        REQUIRE(workers.started);
        TestGate gate;
        TileJobHooksScope hooks(gate);
        SubsystemFixture fixture(StringView(DynamicLayer), WorldKind::Game, nullptr,
                                 &workers.scheduler);
        GateOpener opener(gate);
        REQUIRE(fixture.registered);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        const ObjectHandle floor = BeginCoveringFloor(fixture);
        REQUIRE(!floor.IsNull());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);

        REQUIRE(ResizeFloor(world, floor, ShrunkFloorHalf));
        REQUIRE(world.Tick(TickSeconds));
        REQUIRE(navigation->RunningTileJobCount() == 1u);
        REQUIRE(gate.WaitEntered());
        const uint64 rebuilt = navigation->TileRebuildCount();
        gate.Open();
        if (endPlay) {
            REQUIRE(world.EndPlay(EndPlayReason::Quit));
            CHECK(navigation->RunningTileJobCount() == 0u);
            CHECK(navigation->PendingTileCount() == 0u);
            CHECK(navigation->TileRebuildCount() == rebuilt);
        } else {
            fixture.world.Reset();
        }

        CHECK(gate.Entries() == 1u);
    }
}

TEST(NavTileJobs_BoundsChangeWhileBuilding) {
    // 짓는 중 좌표의 경계가 빠져도 끝까지 돌리면 전체 빌드와 같다(4.10절 NV4b 교차검증 L1 — 옛
    // 경계로 지은 job 결과가 한 Tick 보일 수 있고 대기에 선 그 좌표를 다시 지어 맞춘다). 가운데
    // 경계를 합 상자 안에서 옮겨 다리 가운데를 뺀다.
    TileWorkers workers(2);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    SubsystemFixture fixture(StringView(OneTileJobLayer), WorldKind::Game, nullptr,
                             &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle bridge = fixture.AddFloors(NarrowBridge);
    REQUIRE(!bridge.IsNull());
    REQUIRE(!SpawnBounds(world, Vec3d(-SideBoundsX, 0.0, 0.0), SideBoundsScale).IsNull());
    REQUIRE(!SpawnBounds(world, Vec3d(SideBoundsX, 0.0, 0.0), SideBoundsScale).IsNull());
    const ObjectHandle middle = SpawnBounds(world, Vec3d::Zero(), MiddleBoundsScale);
    REQUIRE(!middle.IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(!Crosses(*navigation));

    // 다리를 넓히면 경계 합 중심(다리 가운데)에 가장 가까운 tile부터 job으로 짓는다.
    REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(BridgeHalfX, WideBridge, SlabHalfZ)).IsOk();
    }));
    REQUIRE(world.Tick(TickSeconds));
    REQUIRE(navigation->RunningTileJobCount() == 1u);
    REQUIRE(gate.WaitEntered());
    NavTileCoord building{};
    REQUIRE(FindBuildingTile(*navigation, building));

    // 짓는 동안 가운데 경계를 옮기면 그 좌표가 대기에 선다(짓는 중이라 아직 내지 않는다).
    const ObjectHandle middleBox = BoundsBoxOf(world, middle);
    REQUIRE(!middleBox.IsNull());
    REQUIRE(MoveVolumeBox(world, middleBox, Vec3d(0.0, MiddleShiftY, 0.0)));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation->IsTileBuilding(0, building));
    CHECK(navigation->IsTilePending(0, building));

    gate.Open();
    REQUIRE(FinishTileJobs(world, *navigation));
    CHECK(!Crosses(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavTileJobs_EmptyTilesNeedNoJob) {
    // 형상이 없는 좌표는 job 없이 게임 스레드에서 빈 tile로 짓는다(UE HasDataToBuild 거짓 — job
    // 칸을 쓰지 않는다, agent마다 Tick당 8개). 바닥을 경계 높이 아래로 묻으면 모든 tile이 빈다.
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    SubsystemFixture fixture(StringView(DynamicLayer), WorldKind::Game, nullptr,
                             &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const ObjectHandle floor = BeginCoveringFloor(fixture);
    REQUIRE(!floor.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentNavMesh(0).TileCount() > 0u);

    REQUIRE(MoveBox(world, floor, Vec3d(0.0, 0.0, -SlabHalfZ - FloorBuryDepth)));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation->RunningTileJobCount() == 0u);
    CHECK(navigation->TileRebuildCount() == MaxTileRebuildsPerTick);
    CHECK(navigation->PendingTileCount() > 0u);

    gate.Open();
    REQUIRE(FinishTileJobs(world, *navigation));
    CHECK(gate.Entries() == 0u);
    CHECK(navigation->AgentNavMesh(0).TileCount() == 0u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavSubsystem_PendingTilesFollowSeeds) {
    // 대기 tile은 seed(UE player 위치)에 가까운 차례로 짓는다(4.10절 NV4b — 동기 경로도 같다).
    // seed가 없으면 경계 합 중심이 기준이다. 첫 Tick에 지은 8개는 대기에 남은 어느 tile보다 기준에
    // 가깝다(XY 거리).
    const bool modes[] = {true, false};
    for (const bool seeded : modes) {
        SubsystemFixture fixture{StringView(DynamicLayer)};
        REQUIRE(fixture.registered);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        const ObjectHandle floor = BeginCoveringFloor(fixture);
        REQUIRE(!floor.IsNull());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);
        Result<NavTileBuildContext> context =
            NavMeshBuilder::CaptureTileContext(navigation->AgentNavMesh(0));
        REQUIRE(context);
        const Vec3d reference = seeded ? CornerSeed : context.Value().BoundsCenter();
        if (seeded) {
            REQUIRE(navigation->SetNavigationSeedLocations(Span<const Vec3d>(&CornerSeed, 1)));
        }

        REQUIRE(ResizeFloor(world, floor, ShrunkFloorHalf));
        REQUIRE(world.Tick(TickSeconds));
        CHECK(navigation->TileRebuildCount() == MaxTileRebuildsPerTick);
        Array<NavTileCoord> coords(DataAllocator());
        REQUIRE(NavMeshBuilder::AppendBoundsTiles(navigation->AgentNavMesh(0), coords));
        REQUIRE(coords.Size() > 2u * MaxTileRebuildsPerTick);
        usize built = 0;
        double farthestBuilt = 0.0;
        double nearestPending = 0.0;
        bool anyPending = false;
        for (const NavTileCoord& coord : coords) {
            const Vec3d center = context.Value().TileCenter(coord);
            const double dx = center.x - reference.x;
            const double dy = center.y - reference.y;
            const double distance = dx * dx + dy * dy;
            if (navigation->IsTilePending(0, coord)) {
                nearestPending = anyPending ? math::Min(nearestPending, distance) : distance;
                anyPending = true;
            } else {
                ++built;
                farthestBuilt = math::Max(farthestBuilt, distance);
            }
        }

        CHECK(built == MaxTileRebuildsPerTick);
        CHECK(anyPending);
        CHECK(farthestBuilt <= nearestPending);
        REQUIRE(FinishPending(world, *navigation));
        CHECK(MatchesFullBuild(world, *navigation));
    }
}

// invoker 시험(4.10절 NV4c)의 도구다.

// 활성 tile 모드 층이다(Tick마다 갱신).
constexpr const char* InvokerLayer = R"({
  "Navigation": { "runtimeGeneration": "Dynamic", "generateOnlyAroundInvokers": true,
                  "activeTilesUpdateInterval": 0 }
})";
// 갱신 간격 0.5초 층이다.
constexpr const char* InvokerIntervalLayer = R"({
  "Navigation": { "runtimeGeneration": "Dynamic", "generateOnlyAroundInvokers": true,
                  "activeTilesUpdateInterval": 0.5 }
})";
// 갱신이 거의 오지 않는 층이다(경계 바뀜 뒤 바로 갱신만 본다).
constexpr const char* InvokerSlowLayer = R"({
  "Navigation": { "runtimeGeneration": "Dynamic", "generateOnlyAroundInvokers": true,
                  "activeTilesUpdateInterval": 1000 }
})";
constexpr const char* InvokerModifiersOnlyLayer = R"({
  "Navigation": { "runtimeGeneration": "DynamicModifiersOnly", "generateOnlyAroundInvokers": true,
                  "activeTilesUpdateInterval": 0 }
})";
// Static에 설정만 켠 층이다(Initialize Warning 뒤 전체 빌드).
constexpr const char* InvokerStaticLayer =
    R"({ "Navigation": { "generateOnlyAroundInvokers": true } })";
constexpr const char* InvokerTwoAgentsLayer = R"({
  "Navigation": {
    "runtimeGeneration": "Dynamic",
    "generateOnlyAroundInvokers": true,
    "activeTilesUpdateInterval": 0,
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Large", "agent": { "radius": 120, "height": 200 } }
    ]
  }
})";
// 갱신 간격(0.5초)을 정확히 나누는 Tick 길이(2의 거듭제곱 분수 — 누적이 정확하다)와 그 Tick 수다.
constexpr double IntervalTickSeconds = 1.0 / 16.0;
constexpr int IntervalTicks = 8;
// invoker 반경(cm)과 위치다(넓은 경계 안 — 옮기면 생성·지움 반경 사이 tile이 생긴다).
constexpr double InvokerGeneration = 1000.0;
constexpr double InvokerRemoval = 2000.0;
const Vec3d InvokerStart(-1500.0, -1500.0, 0.0);
const Vec3d InvokerMoved(1500.0, -1500.0, 0.0);
const Vec3d InvokerFarCorner(2500.0, 2500.0, 0.0);
// tile 경계에 걸친 반경 0 invoker 위치다(tile 폭 988·원점 0: (−1, −1)·(−1, 0)만 w·√2/2 안).
const Vec3d StraddlingInvoker(100.0, 50.0, 0.0);
// 경계를 모두 덮는 반경(cm)이다.
constexpr double CoveringRadius = 3000.0;
// 경계 높이 범위를 넘게 올리는 거리(cm — 바닥은 여전히 경계 안)와 원점을 옮기는 XY 거리다.
constexpr double BoundsRaise = 250.0;
constexpr double BoundsShiftX = 1500.0;
// float 정밀도 한도(2^22 cm) 밖의 경계 위치다(합 상자 중심 원점에서도 한도 밖 — Build가 입력
// 오류다).
constexpr double FarBoundsX = 20000000.0;

NavInvokerSettings InvokerRadii(double generation, double removal,
                                uint32 agents = NavInvokerAllAgents) noexcept {
    NavInvokerSettings settings;
    settings.generationRadius = generation;
    settings.removalRadius = removal;
    settings.supportedAgents = agents;
    return settings;
}

// navigation에 형상을 내지 않는 invoker actor(SceneComponent root)를 location에 둔다.
ObjectHandle SpawnInvoker(World& world, const Vec3d& location) noexcept {
    auto actor = world.SpawnActor<NavSubsystemActor>();
    if (!actor) {
        return {};
    }

    auto root = world.AddComponent<SceneComponent>(actor.Value());
    if (!root) {
        return {};
    }

    auto rooted = world.With<Actor>(actor.Value(), [&](Actor& owner) noexcept {
        return owner.SetRootComponent(root.Value()).IsOk();
    });
    auto placed = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(location).IsOk();
    });
    return rooted && rooted.Value() && placed && placed.Value() ? actor.Value() : ObjectHandle{};
}

bool MoveInvoker(World& world, ObjectHandle actor, const Vec3d& location) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& owner) noexcept { return owner.RootComponent(); });
    if (!root) {
        return false;
    }

    auto moved = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(location).IsOk();
    });
    return moved && moved.Value();
}

// tile이 invoker 범위 안인지다(UE 식 — RecastNavMesh.cpp:4683–4716): rel = 원점 − 위치, 살피는 창
// Floor((rel − removal) / w)..Ceil((rel + removal) / w), tile 중심 t·w + w/2와의 XY 거리 <
// w·√2/2 + radius, 경계 tile 범위 안.
bool InInvokerRange(const NavTileBuildContext& context, NavTileCoord coord, const Vec3d& at,
                    double removal, double radius) noexcept {
    const double width = context.TileWidth();
    const double relX = context.Origin().x - at.x;
    const double relY = context.Origin().y - at.y;
    const double x = static_cast<double>(coord.x);
    const double y = static_cast<double>(coord.y);
    if (x < math::Floor((relX - removal) / width) || x > math::Ceil((relX + removal) / width) ||
        y < math::Floor((relY - removal) / width) || y > math::Ceil((relY + removal) / width) ||
        !context.IsBoundsTile(coord)) {
        return false;
    }

    const double dx = x * width + width * 0.5 - relX;
    const double dy = y * width + width * 0.5 - relY;
    const double reach = width * math::Sqrt(2.0) * 0.5 + radius;
    return dx * dx + dy * dy < reach * reach;
}

// 생성 범위(처음 센 활성 집합)다.
bool Generates(const NavTileBuildContext& context, NavTileCoord coord, const Vec3d& at) noexcept {
    return InInvokerRange(context, coord, at, InvokerRemoval, InvokerGeneration);
}

// 유지 범위다.
bool Keeps(const NavTileBuildContext& context, NavTileCoord coord, const Vec3d& at) noexcept {
    return InInvokerRange(context, coord, at, InvokerRemoval, InvokerRemoval);
}

// InvokerStart에서 센 집합을 InvokerMoved에서 다시 센 것이다(생성 ∪ (이전 ∩ 유지)).
bool MovedSet(const NavTileBuildContext& context, NavTileCoord coord) noexcept {
    return Generates(context, coord, InvokerMoved) ||
           (Generates(context, coord, InvokerStart) && Keeps(context, coord, InvokerMoved));
}

// agent 경계 tile 가운데 predicate가 참인 수다(실패면 0).
template <class Predicate>
usize CountBoundsTiles(NavigationWorldSubsystem& navigation, usize agent,
                       Predicate&& predicate) noexcept {
    Result<NavTileBuildContext> context =
        NavMeshBuilder::CaptureTileContext(navigation.AgentNavMesh(agent));
    Array<NavTileCoord> coords(DataAllocator());
    if (!context || !NavMeshBuilder::AppendBoundsTiles(navigation.AgentNavMesh(agent), coords)) {
        return 0;
    }

    usize count = 0;
    for (const NavTileCoord& coord : coords) {
        count += predicate(context.Value(), coord) ? 1u : 0u;
    }

    return count;
}

// agent의 활성 집합이 경계 tile마다 expected로 판정한 것과 같은지다.
template <class Predicate>
bool ActiveSetIs(NavigationWorldSubsystem& navigation, usize agent, Predicate&& expected) noexcept {
    const usize mismatches = CountBoundsTiles(
        navigation, agent, [&](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
            return expected(context, coord) != navigation.IsTileActive(agent, coord);
        });
    const usize wanted = CountBoundsTiles(navigation, agent, expected);
    return mismatches == 0u && wanted == navigation.ActiveTileCount(agent) && wanted > 0u;
}

// agent navmesh tile byte가 지금 전체로 지은 navmesh에서 활성 아닌 tile을 지운 것과 같은지다(4.10절
// NV4c 완료 조건).
bool MatchesActiveBuild(World& world, NavigationWorldSubsystem& subsystem,
                        usize agent = 0) noexcept {
    Array<Box<double>> bounds(DataAllocator());
    NavGeometry geometry;
    if (!CollectNavBounds(world, bounds) ||
        !CollectNavGeometry(world, PhysicsSettings{}, subsystem.Areas(), geometry) ||
        bounds.IsEmpty()) {
        return false;
    }

    const NavAgentConfig& config = subsystem.AgentConfig(agent);
    Result<NavMesh> full = NavMeshBuilder::Build(geometry, bounds.View(), config.agent,
                                                 config.generation, subsystem.Areas());
    Array<NavTileCoord> coords(DataAllocator());
    if (!full || !NavMeshBuilder::AppendBoundsTiles(full.Value(), coords)) {
        return false;
    }

    const NavGeometry nothing;
    Array<NavTileData> empties(DataAllocator());
    for (const NavTileCoord& coord : coords) {
        if (subsystem.IsTileActive(agent, coord)) {
            continue;
        }

        Result<NavTileData> tile = NavMeshBuilder::BuildTile(full.Value(), coord, nothing);
        if (!tile || !empties.TryPushBack(Move(tile.Value()))) {
            return false;
        }
    }

    if (!empties.IsEmpty() && !NavMeshBuilder::CommitTiles(full.Value(), empties.View())) {
        return false;
    }

    Array<uint8> expected(DataAllocator());
    Array<uint8> actual(DataAllocator());
    if (!navigation::AppendTileBytes(full.Value(), expected) ||
        !navigation::AppendTileBytes(subsystem.AgentNavMesh(agent), actual) ||
        expected.Size() != actual.Size()) {
        return false;
    }

    return memcmp(expected.Data(), actual.Data(), expected.Size()) == 0;
}

// invoker 시험 장면이다(넓은 바닥·경계와 invoker 하나).
struct InvokerScene {
    ObjectHandle invoker;
    ObjectHandle floor;
    ObjectHandle volume;
};

// 넓은 바닥·경계를 놓고 invoker 하나를 등록한 뒤 BeginPlay한다. 실패면 invoker가 빈 handle이다.
InvokerScene BeginWithInvoker(SubsystemFixture& fixture, const Vec3d& location,
                              const NavInvokerSettings& settings) noexcept {
    InvokerScene scene;
    World& world = *fixture.world;
    if (!world.Initialize()) {
        return {};
    }

    NavigationWorldSubsystem* navigation = fixture.Navigation();
    scene.floor = fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                                 Vec3d(CoveringFloorHalf, CoveringFloorHalf, SlabHalfZ));
    scene.volume = SpawnBounds(world, Vec3d::Zero(), WideVolumeScale);
    const ObjectHandle invoker = SpawnInvoker(world, location);
    if (navigation == nullptr || scene.floor.IsNull() || scene.volume.IsNull() ||
        invoker.IsNull() || !navigation->RegisterNavigationInvoker(invoker, settings) ||
        !world.BeginPlay()) {
        return {};
    }

    scene.invoker = invoker;
    return scene;
}

// count번 길이 seconds로 Tick한다.
bool TickFor(World& world, int count, double seconds) noexcept {
    for (int i = 0; i < count; ++i) {
        if (!world.Tick(seconds)) {
            return false;
        }
    }

    return true;
}

TEST(NavInvoker_RegistrationRules) {
    // NV4c(4.10절): 등록은 null actor·비유한·음수·상한 초과 반경을 거부하고(Warning), 같은 actor는
    // 값을 바꾼다. 활성 tile 모드가 아니면 처음 등록 때 한 번 이유를 알린다(설정 꺼짐·Static은
    // Warning, Editor World는 Info). Static에 설정을 켜면 Initialize가 Warning이고 Editor World는
    // 설정과 상관없이 전체를 짓는다(차이 24).
    WarningCounter rejected("Navigation invoker rejected");
    WarningCounter off("generateOnlyAroundInvokers is off");
    WarningCounter staticSetting("needs a runtimeGeneration other than Static");
    WarningCounter staticRegister("runtimeGeneration is Static");
    IgnoredChangeCounter editor("Editor worlds build the whole navmesh");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(rejected) && logs.AddSink(off) &&
            logs.AddSink(staticSetting) && logs.AddSink(staticRegister) && logs.AddSink(editor));
    LogInstallScope installed(logs);
    double infinite = NumericLimits<double>::Max();
    infinite *= 2.0;
    const double badRadii[] = {-1.0, infinite, NavInvokerMaxRadius * 2.0};
    {
        SubsystemFixture fixture{StringView(DynamicLayer)};
        REQUIRE(fixture.registered);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);
        CHECK(!navigation->UsesActiveTiles());
        const ObjectHandle first = SpawnInvoker(world, Vec3d::Zero());
        const ObjectHandle second = SpawnInvoker(world, InvokerStart);
        REQUIRE(!first.IsNull());
        REQUIRE(!second.IsNull());
        CHECK(navigation->RegisterNavigationInvoker(ObjectHandle{}, NavInvokerSettings{}).Error() ==
              ErrorCode::InvalidArgument);
        auto component =
            world.With<Actor>(first, [](Actor& owner) noexcept { return owner.RootComponent(); });
        REQUIRE(component);
        CHECK(navigation->RegisterNavigationInvoker(component.Value(), NavInvokerSettings{})
                  .Error() == ErrorCode::InvalidArgument);
        for (const double bad : badRadii) {
            CHECK(navigation->RegisterNavigationInvoker(first, InvokerRadii(bad, InvokerRemoval))
                      .Error() == ErrorCode::InvalidArgument);
            CHECK(navigation->RegisterNavigationInvoker(first, InvokerRadii(InvokerGeneration, bad))
                      .Error() == ErrorCode::InvalidArgument);
        }

        CHECK(navigation->InvokerCount() == 0u);
        CHECK(navigation->RegisterNavigationInvoker(first, NavInvokerSettings{}));
        CHECK(navigation->RegisterNavigationInvoker(first, InvokerRadii(InvokerRemoval, 0.0)));
        CHECK(navigation->RegisterNavigationInvoker(second, NavInvokerSettings{}));
        CHECK(navigation->InvokerCount() == 2u);
        navigation->UnregisterNavigationInvoker(second);
        navigation->UnregisterNavigationInvoker(second);
        CHECK(navigation->InvokerCount() == 1u);
    }

    {
        SubsystemFixture fixture{StringView(InvokerStaticLayer)};
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);
        CHECK(!navigation->UsesActiveTiles());
        const ObjectHandle invoker = SpawnInvoker(world, Vec3d::Zero());
        REQUIRE(!invoker.IsNull());
        CHECK(navigation->RegisterNavigationInvoker(invoker, NavInvokerSettings{}));
    }

    {
        // Editor World는 활성 모드가 아니고 Rebuild가 전체를 짓는다.
        SubsystemFixture fixture(StringView(InvokerLayer), WorldKind::Editor);
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);
        CHECK(!navigation->UsesActiveTiles());
        const ObjectHandle invoker = SpawnInvoker(world, InvokerStart);
        REQUIRE(!invoker.IsNull());
        REQUIRE(!fixture
                     .AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                             Vec3d(CoveringFloorHalf, CoveringFloorHalf, SlabHalfZ))
                     .IsNull());
        REQUIRE(!SpawnBounds(world, Vec3d::Zero(), WideVolumeScale).IsNull());
        CHECK(navigation->RegisterNavigationInvoker(invoker, NavInvokerSettings{}));
        REQUIRE(navigation->Rebuild());
        CHECK(navigation->AgentNavMesh(0).TileCount() > 0u);
        CHECK(MatchesFullBuild(world, *navigation));
    }

    {
        SubsystemFixture fixture{StringView(InvokerLayer)};
        REQUIRE(fixture.synced);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        NavigationWorldSubsystem* navigation = fixture.Navigation();
        REQUIRE(navigation != nullptr);
        CHECK(navigation->UsesActiveTiles());
        const ObjectHandle invoker = SpawnInvoker(world, Vec3d::Zero());
        REQUIRE(!invoker.IsNull());
        CHECK(navigation->RegisterNavigationInvoker(invoker, NavInvokerSettings{}));
    }

    (void)logs.Pump();
    CHECK(rejected.warnings == 2u + 2u * sizeof(badRadii) / sizeof(badRadii[0]));
    CHECK(off.warnings == 1u);
    CHECK(staticSetting.warnings == 1u);
    CHECK(staticRegister.warnings == 1u);
    CHECK(editor.notices == 1u);
}

TEST(NavInvoker_SettingsValidate) {
    // activeTilesUpdateInterval은 0 이상 유한이고 agent는 32개까지다(4.10절 NV4c).
    WarningCounter limit("exceed the limit");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(limit));
    LogInstallScope installed(logs);
    NavigationSettings settings(DataAllocator());
    settings.activeTilesUpdateInterval = 0.0;
    CHECK(NavigationSettings::Validate(settings));
    settings.activeTilesUpdateInterval = -1.0;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    double infinite = NumericLimits<double>::Max();
    infinite *= 2.0;
    settings.activeTilesUpdateInterval = infinite;
    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    settings.activeTilesUpdateInterval = NavDefaultActiveTilesUpdateInterval;
    for (usize i = 0; i <= NavMaxSupportedAgents; ++i) {
        REQUIRE(settings.supportedAgents.TryPushBack(NavAgentConfig{}));
    }

    CHECK(NavigationSettings::Validate(settings).Error() == ErrorCode::InvalidArgument);
    (void)logs.Pump();
    CHECK(limit.warnings == 1u);
}

TEST(NavInvoker_ActiveTilesMatchFullBuild) {
    // 활성 tile 모드(4.10절 NV4c): BeginPlay 전체 빌드는 tile 없는 navmesh이고 첫 Tick 갱신이
    // 생성 범위를 대기에 넣는다(UE 식). 끝까지 돌리면 활성 tile만 있고 전체 빌드에서 활성 밖 tile을
    // 지운 것과 byte가 같다. tile 경계에 걸친 반경 0 invoker는 두 tile만 활성이다(옛 tile은
    // 지운다).
    SubsystemFixture fixture{StringView(InvokerLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(navigation->UsesActiveTiles());
    CHECK(navigation->AgentNavMesh(0).IsValid());
    CHECK(navigation->AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation->ActiveTileCount(0) == 0u);

    REQUIRE(world.Tick(TickSeconds));
    const auto atStart = [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
        return Generates(context, coord, InvokerStart);
    };
    CHECK(ActiveSetIs(*navigation, 0, atStart));
    const usize active = navigation->ActiveTileCount(0);
    CHECK(active < CountBoundsTiles(
                       *navigation, 0,
                       [](const NavTileBuildContext&, NavTileCoord) noexcept { return true; }));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->AgentNavMesh(0).TileCount() == active);
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesActiveBuild(world, *navigation));

    REQUIRE(navigation->RegisterNavigationInvoker(scene.invoker, InvokerRadii(0.0, 0.0)));
    REQUIRE(MoveInvoker(world, scene.invoker, StraddlingInvoker));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation->ActiveTileCount(0) == 2u);
    CHECK(navigation->IsTileActive(0, NavTileCoord{-1, -1}));
    CHECK(navigation->IsTileActive(0, NavTileCoord{-1, 0}));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->AgentNavMesh(0).TileCount() == 2u);
    CHECK(MatchesActiveBuild(world, *navigation));
}

TEST(NavInvoker_MoveWaitsForInterval) {
    // 갱신은 activeTilesUpdateInterval마다다(0.5초 = Tick 8번): 첫 갱신 뒤 옮기면 7 Tick 동안
    // 그대로이고 8번째 Tick에 바뀐다. 새 집합은 생성 ∪ (이전 ∩ 유지)다 — 생성 반경에 든 tile은
    // 짓고, 지움 반경 밖 tile은 지우고, 그 사이 tile은 둔다.
    SubsystemFixture fixture{StringView(InvokerIntervalLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    const auto atStart = [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
        return Generates(context, coord, InvokerStart);
    };

    REQUIRE(world.Tick(IntervalTickSeconds));
    CHECK(ActiveSetIs(*navigation, 0, atStart));
    REQUIRE(MoveInvoker(world, scene.invoker, InvokerMoved));
    REQUIRE(TickFor(world, IntervalTicks - 1, IntervalTickSeconds));
    CHECK(ActiveSetIs(*navigation, 0, atStart));
    REQUIRE(world.Tick(IntervalTickSeconds));
    CHECK(ActiveSetIs(*navigation, 0, &MovedSet));

    // 시험 장면이 세 경우를 모두 만든다.
    CHECK(CountBoundsTiles(*navigation, 0,
                           [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
                               return Generates(context, coord, InvokerStart) &&
                                      Keeps(context, coord, InvokerMoved) &&
                                      !Generates(context, coord, InvokerMoved);
                           }) > 0u);
    CHECK(CountBoundsTiles(*navigation, 0,
                           [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
                               return Generates(context, coord, InvokerStart) &&
                                      !Keeps(context, coord, InvokerMoved);
                           }) > 0u);
    CHECK(CountBoundsTiles(*navigation, 0,
                           [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
                               return Generates(context, coord, InvokerMoved) &&
                                      !Generates(context, coord, InvokerStart);
                           }) > 0u);
    REQUIRE(FinishPending(world, *navigation));
    CHECK(MatchesActiveBuild(world, *navigation));
}

TEST(NavInvoker_UnregisterAndDestroyRemoveTiles) {
    // 해제한 invoker는 다음 갱신이 빼고(그 자리 tile은 유지 범위 밖이면 지운다), actor를 파괴하면
    // 갱신이 등록에서 빼고 모든 tile을 지운다(간격 0 — Tick마다 갱신).
    SubsystemFixture fixture{StringView(InvokerLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    const ObjectHandle second = SpawnInvoker(world, InvokerMoved);
    REQUIRE(!second.IsNull());
    REQUIRE(navigation->RegisterNavigationInvoker(second,
                                                  InvokerRadii(InvokerGeneration, InvokerRemoval)));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(ActiveSetIs(*navigation, 0,
                      [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
                          return Generates(context, coord, InvokerStart) ||
                                 Generates(context, coord, InvokerMoved);
                      }));
    CHECK(MatchesActiveBuild(world, *navigation));

    navigation->UnregisterNavigationInvoker(scene.invoker);
    REQUIRE(world.Tick(TickSeconds));
    CHECK(ActiveSetIs(*navigation, 0, &MovedSet));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(MatchesActiveBuild(world, *navigation));

    REQUIRE(world.DestroyActor(second));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation->InvokerCount() == 0u);
    CHECK(navigation->ActiveTileCount(0) == 0u);
    CHECK(navigation->PendingTileCount() == 0u);
    CHECK(navigation->AgentNavMesh(0).TileCount() == 0u);
}

TEST(NavInvoker_AgentMaskSelectsAgents) {
    // invoker는 supportedAgents bit의 agent만 짓는다. 설정에 없는 agent bit만 있으면 아무 tile도
    // 만들지 않는다.
    SubsystemFixture fixture{StringView(InvokerTwoAgentsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene = BeginWithInvoker(
        fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval, 1u << 5));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentCount() == 2u);
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation->ActiveTileCount(0) == 0u);
    CHECK(navigation->ActiveTileCount(1) == 0u);
    CHECK(navigation->PendingTileCount() == 0u);

    REQUIRE(navigation->RegisterNavigationInvoker(
        scene.invoker, InvokerRadii(InvokerGeneration, InvokerRemoval, 1u << 1)));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->ActiveTileCount(0) == 0u);
    CHECK(navigation->AgentNavMesh(0).TileCount() == 0u);
    CHECK(navigation->ActiveTileCount(1) > 0u);
    CHECK(navigation->AgentNavMesh(1).TileCount() == navigation->ActiveTileCount(1));
    CHECK(MatchesActiveBuild(world, *navigation, 1));
}

TEST(NavInvoker_DirtyOutsideActiveIgnored) {
    // 활성 tile 모드는 dirty 영역 가운데 활성 좌표만 다시 짓는다(UE IsInActiveSet): 바닥을 줄이면
    // 모든 경계 tile이 바뀌지만 다시 짓는 수는 활성 tile 수다.
    SubsystemFixture fixture{StringView(InvokerLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(FinishPending(world, *navigation));
    const uint64 before = navigation->TileRebuildCount();
    REQUIRE(ResizeFloor(world, scene.floor, ShrunkFloorHalf));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->TileRebuildCount() - before == navigation->ActiveTileCount(0));
    CHECK(MatchesActiveBuild(world, *navigation));
}

TEST(NavInvoker_DroppedBuildingTileDiscarded) {
    // 짓는 중 좌표가 활성 집합에서 빠지면 거둘 때 결과를 버린다(4.10절 NV4c — 차이 23): gate로
    // job을 쥔 채 invoker를 반대 모서리로 옮기고 Tick → gate를 열고 기다림 → Tick이면 그 좌표
    // tile이 없다.
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    SubsystemFixture fixture(StringView(InvokerLayer), WorldKind::Game, nullptr,
                             &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(world.Tick(TickSeconds));
    REQUIRE(navigation->RunningTileJobCount() == 1u);
    REQUIRE(gate.WaitEntered());
    NavTileCoord building{};
    REQUIRE(FindBuildingTile(*navigation, building));

    REQUIRE(MoveInvoker(world, scene.invoker, InvokerFarCorner));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(!navigation->IsTileActive(0, building));
    CHECK(navigation->IsTileBuilding(0, building));
    gate.Open();
    navigation->WaitForTileJobs();
    REQUIRE(world.Tick(TickSeconds));
    CHECK(!navigation->IsTileBuilding(0, building));
    REQUIRE(FinishTileJobs(world, *navigation));
    CHECK(MatchesActiveBuild(world, *navigation));
}

TEST(NavInvoker_FullRebuildRecountsActiveTiles) {
    // 활성 모드 전체 빌드는 활성 집합을 비우고 다음 Tick에 바로 다시 센다(4.10절 NV4c 리뷰 M1):
    // 경계를 높이 범위 밖으로 올리며 XY로 옮기면 지연 뒤 전체 다시 짓기이고 원점이 바뀐다. 끝까지
    // 돌리면 새 원점 기준 invoker 주변 tile만 있다.
    SubsystemFixture fixture{StringView(InvokerLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(FinishPending(world, *navigation));
    const ObjectHandle box = BoundsBoxOf(world, scene.volume);
    REQUIRE(!box.IsNull());

    Result<NavTileBuildContext> before =
        NavMeshBuilder::CaptureTileContext(navigation->AgentNavMesh(0));
    REQUIRE(before);

    REQUIRE(MoveVolumeBox(world, box, Vec3d(BoundsShiftX, 0.0, BoundsRaise)));
    REQUIRE(TickTimes(world, BoundsDelayTicks + 2));
    CHECK(navigation->BuildCount() == 2u);
    Result<NavTileBuildContext> after =
        NavMeshBuilder::CaptureTileContext(navigation->AgentNavMesh(0));
    REQUIRE(after);
    CHECK(after.Value().Origin().x != before.Value().Origin().x);
    REQUIRE(FinishPending(world, *navigation));
    CHECK(ActiveSetIs(*navigation, 0,
                      [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
                          return Generates(context, coord, InvokerStart);
                      }));
    CHECK(MatchesActiveBuild(world, *navigation));
}

TEST(NavInvoker_BoundsChangeKeepsActiveTiles) {
    // 경계 바뀜 좌표는 바꾸기 전 활성 집합으로 거르고(빠진 경계 tile은 빈 tile로 지운다 — 리뷰 M2),
    // 경계를 바꾸면 다음 Tick에 바로 갱신해 새 경계 좌표를 더한다(리뷰 L6 — 간격 1000초). invoker가
    // 모든 경계를 덮으므로 결과는 전체 빌드와 같다.
    SubsystemFixture fixture{StringView(InvokerSlowLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(!SpawnBounds(world, Vec3d(-SideBoundsX, 0.0, 0.0), SideBoundsScale).IsNull());
    REQUIRE(!SpawnBounds(world, Vec3d(SideBoundsX, 0.0, 0.0), SideBoundsScale).IsNull());
    ObjectHandle middle = SpawnBounds(world, Vec3d::Zero(), MiddleBoundsScale);
    REQUIRE(!middle.IsNull());
    const ObjectHandle invoker = SpawnInvoker(world, Vec3d::Zero());
    REQUIRE(!invoker.IsNull());
    REQUIRE(navigation->RegisterNavigationInvoker(invoker,
                                                  InvokerRadii(CoveringRadius, CoveringRadius)));
    REQUIRE(world.BeginPlay());
    REQUIRE(FinishPending(world, *navigation));
    CHECK(Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));

    // 합 상자 안에서 옮기면 옛 자리 tile을 지우고 새 자리 tile을 짓는다.
    const ObjectHandle middleBox = BoundsBoxOf(world, middle);
    REQUIRE(!middleBox.IsNull());
    REQUIRE(MoveVolumeBox(world, middleBox, Vec3d(0.0, MiddleShiftY, 0.0)));
    REQUIRE(FinishPending(world, *navigation));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));

    // 지우면 다리 가운데 tile이 빠지고, 다시 놓으면 다음 Tick 갱신이 더한다.
    REQUIRE(world.DestroyActor(middle));
    REQUIRE(world.Tick(TickSeconds));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(!Crosses(*navigation));
    CHECK(MatchesFullBuild(world, *navigation));
    middle = SpawnBounds(world, Vec3d::Zero(), MiddleBoundsScale);
    REQUIRE(!middle.IsNull());
    REQUIRE(FinishPending(world, *navigation));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(Crosses(*navigation));
    CHECK(navigation->BuildCount() == 1u);
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavInvoker_ModifiersOnlyBuildsActiveTiles) {
    // DynamicModifiersOnly 활성 모드는 켜진 좌표를 그때의 형상으로 짓는다(14.5절).
    SubsystemFixture fixture{StringView(InvokerModifiersOnlyLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(navigation->UsesActiveTiles());
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->ActiveTileCount(0) > 0u);
    CHECK(MatchesActiveBuild(world, *navigation));
}

TEST(NavInvoker_SeedsPendingTilesWhenInactive) {
    // 활성 tile 모드가 아니면 invoker 위치가 대기 tile 정렬 seed다(4.10절 NV4c — 차이 23): 첫
    // Tick에 지은 8개는 대기에 남은 어느 tile보다 invoker에 가깝다.
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene = BeginWithInvoker(fixture, CornerSeed, NavInvokerSettings{});
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    CHECK(!navigation->UsesActiveTiles());
    Result<NavTileBuildContext> context =
        NavMeshBuilder::CaptureTileContext(navigation->AgentNavMesh(0));
    REQUIRE(context);

    REQUIRE(ResizeFloor(world, scene.floor, ShrunkFloorHalf));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation->TileRebuildCount() == MaxTileRebuildsPerTick);
    Array<NavTileCoord> coords(DataAllocator());
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(navigation->AgentNavMesh(0), coords));
    double farthestBuilt = 0.0;
    double nearestPending = 0.0;
    bool anyPending = false;
    for (const NavTileCoord& coord : coords) {
        const Vec3d center = context.Value().TileCenter(coord);
        const double dx = center.x - CornerSeed.x;
        const double dy = center.y - CornerSeed.y;
        const double distance = dx * dx + dy * dy;
        if (navigation->IsTilePending(0, coord)) {
            nearestPending = anyPending ? math::Min(nearestPending, distance) : distance;
            anyPending = true;
        } else {
            farthestBuilt = math::Max(farthestBuilt, distance);
        }
    }

    CHECK(anyPending);
    CHECK(farthestBuilt <= nearestPending);
    REQUIRE(FinishPending(world, *navigation));
    CHECK(MatchesFullBuild(world, *navigation));
}

TEST(NavInvoker_FailedBuildKeepsActiveTiles) {
    // 전체 빌드가 실패해 이전 navmesh를 두면 활성 집합도 그대로이고 그 좌표를 모두 다시
    // 짓는다(재리뷰 M1): invoker를 옮겨 집합이 생성 범위보다 크게(생성·지움 반경 사이 tile 포함) 한
    // 뒤 한도 밖 경계를 더하면 지연 뒤 Build가 입력 오류로 이전 navmesh를 둔다. 집합은 그대로이고
    // 다시 지은 수는 활성 수다. 그 뒤 invoker를 멀리 옮기면 옛 tile을 모두 지운다(집합을 잃었으면
    // 남는다).
    SubsystemFixture fixture{StringView(InvokerLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(FinishPending(world, *navigation));
    REQUIRE(MoveInvoker(world, scene.invoker, InvokerMoved));
    REQUIRE(FinishPending(world, *navigation));
    REQUIRE(ActiveSetIs(*navigation, 0, &MovedSet));
    const usize active = navigation->ActiveTileCount(0);
    REQUIRE(active >
            CountBoundsTiles(*navigation, 0,
                             [](const NavTileBuildContext& context, NavTileCoord coord) noexcept {
                                 return Generates(context, coord, InvokerMoved);
                             }));
    const uint64 before = navigation->TileRebuildCount();

    REQUIRE(!SpawnBounds(world, Vec3d(FarBoundsX, 0.0, 0.0), CornerBoundsScale).IsNull());
    REQUIRE(TickTimes(world, BoundsDelayTicks + 2));
    CHECK(navigation->BuildCount() == 2u);
    CHECK(ActiveSetIs(*navigation, 0, &MovedSet));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->TileRebuildCount() - before == active);
    CHECK(navigation->AgentNavMesh(0).TileCount() == active);

    REQUIRE(MoveInvoker(world, scene.invoker, InvokerFarCorner));
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->ActiveTileCount(0) > 0u);
    CHECK(navigation->AgentNavMesh(0).TileCount() == navigation->ActiveTileCount(0));
}

TEST(NavInvoker_ReenteredBuildingTileConverges) {
    // 간격 0에서 짓는 중 좌표가 빠졌다가 다음 Tick에 다시 들면 거둘 때 활성이라 commit하고 대기의
    // 것을 다시 지어 수렴한다(재리뷰 L5).
    TileWorkers workers(1);
    REQUIRE(workers.started);
    TestGate gate;
    TileJobHooksScope hooks(gate);
    SubsystemFixture fixture(StringView(InvokerLayer), WorldKind::Game, nullptr,
                             &workers.scheduler);
    GateOpener opener(gate);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    const InvokerScene scene =
        BeginWithInvoker(fixture, InvokerStart, InvokerRadii(InvokerGeneration, InvokerRemoval));
    REQUIRE(!scene.invoker.IsNull());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(world.Tick(TickSeconds));
    REQUIRE(navigation->RunningTileJobCount() == 1u);
    REQUIRE(gate.WaitEntered());
    NavTileCoord building{};
    REQUIRE(FindBuildingTile(*navigation, building));

    REQUIRE(MoveInvoker(world, scene.invoker, InvokerFarCorner));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(!navigation->IsTileActive(0, building));
    REQUIRE(MoveInvoker(world, scene.invoker, InvokerStart));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation->IsTileActive(0, building));
    CHECK(navigation->IsTileBuilding(0, building));
    CHECK(navigation->IsTilePending(0, building));
    gate.Open();
    REQUIRE(FinishTileJobs(world, *navigation));
    CHECK(MatchesActiveBuild(world, *navigation));
}

TEST(NavDynamic_FailedBuildRequeuesKeptTiles) {
    // 활성 모드가 아닐 때 전체 빌드가 실패해 이전 navmesh를 두면 그 navmesh 경계의 tile을 모두 다시
    // 짓는다(5.2절 ND23 — 빌드가 비운 대기·dirty 영역을 지금 형상으로 담는다). 옛 동작이면 다시
    // 지은 수가 0이다.
    SubsystemFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.synced);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(
        !fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ))
             .IsNull());
    REQUIRE(world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), WideVolumeScale))));
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(navigation->AgentNavMesh(0).IsValid());
    const uint64 serial = navigation->AgentNavMesh(0).BuildSerial();
    const usize boundsTiles = CountBoundsTiles(
        *navigation, 0, [](const NavTileBuildContext&, NavTileCoord) noexcept { return true; });
    REQUIRE(boundsTiles > 0u);

    REQUIRE(!SpawnBounds(world, Vec3d(FarBoundsX, 0.0, 0.0), CornerBoundsScale).IsNull());
    uint64 before = navigation->TileRebuildCount();
    for (usize ticks = 0;
         navigation->BuildCount() < 2u && ticks < static_cast<usize>(BoundsDelayTicks) + 4u;
         ++ticks) {
        before = navigation->TileRebuildCount();
        REQUIRE(world.Tick(TickSeconds));
    }

    REQUIRE(navigation->BuildCount() == 2u);
    CHECK(navigation->AgentNavMesh(0).BuildSerial() == serial);
    REQUIRE(FinishPending(world, *navigation));
    CHECK(navigation->TileRebuildCount() - before == boundsTiles);
    CHECK(navigation->AgentNavMesh(0).BuildSerial() == serial);
}

// EngineRuntime 42.3절(CM16a1) 시험 도우미: invoker 컴포넌트 시험의 로그·World다.
struct InvokerComponentScene {
    explicit InvokerComponentScene(const char* needle, WorldKind kind = WorldKind::Game) noexcept
        : counter(needle), logs(logAllocator, MakeConfig()), fixture(StringView(), kind) {
        ready = logs.Start().IsOk() && logs.AddSink(counter).IsOk() && fixture.registered &&
                fixture.world && fixture.world->Initialize().IsOk();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    // component의 function(NavigationInvokerComponent&) 결과다.
    template <class Function>
    auto On(ObjectHandle component, Function&& function) noexcept {
        return fixture.world->With<NavigationInvokerComponent>(component,
                                                               Forward<Function>(function));
    }

    WarningCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed{logs};
    SubsystemFixture fixture;
    bool ready = false;
};

// 42.3절: 켜면 주인 Actor를 등록하고 끄면 푼다. 등록된 동안 반경을 바꾸면 다시 등록하고(UE는 옛
// 값), 꺼진 동안은 값만 바꾼다. 잘못된 반경은 Warning 뒤 값을 그대로 두고 InvalidArgument다.
TEST(NavigationSubsystem_InvokerComponentRegisters) {
    InvokerComponentScene scene("radi");
    REQUIRE(scene.ready);
    World& world = *scene.fixture.world;
    NavigationWorldSubsystem* navigation = scene.fixture.Navigation();
    REQUIRE(navigation != nullptr);
    auto actor = world.SpawnActor<NavSubsystemActor>();
    REQUIRE(actor);
    auto added = world.AddComponent<NavigationInvokerComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle invoker = added.Value();
    REQUIRE(navigation->InvokerCount() == 1);
    const NavInvokerSettings* settings = navigation->FindNavigationInvoker(actor.Value());
    REQUIRE(settings != nullptr);
    CHECK(settings->generationRadius == NavInvokerDefaultGenerationRadius);
    CHECK(settings->removalRadius == NavInvokerDefaultRemovalRadius);
    CHECK(settings->supportedAgents == NavInvokerAllAgents);

    REQUIRE(scene.On(invoker, [](NavigationInvokerComponent& value) noexcept {
        return value.SetGenerationRadii(2000.0f, 4000.0f);
    }));
    settings = navigation->FindNavigationInvoker(actor.Value());
    REQUIRE(settings != nullptr);
    CHECK(settings->generationRadius == 2000.0);
    CHECK(settings->removalRadius == 4000.0);

    // 끄면 풀리고, 꺼진 채 바꾼 값은 다시 켤 때 쓴다.
    REQUIRE(scene.On(invoker, [](NavigationInvokerComponent& value) noexcept {
        return value.SetEnabled(false);
    }));
    CHECK(navigation->InvokerCount() == 0);
    REQUIRE(scene.On(invoker, [](NavigationInvokerComponent& value) noexcept {
        return value.SetGenerationRadii(1000.0f, 1500.0f);
    }));
    CHECK(navigation->InvokerCount() == 0);
    REQUIRE(scene.On(invoker, [](NavigationInvokerComponent& value) noexcept {
        return value.SetEnabled(true);
    }));
    settings = navigation->FindNavigationInvoker(actor.Value());
    REQUIRE(settings != nullptr);
    CHECK(settings->generationRadius == 1000.0);
    CHECK(settings->removalRadius == 1500.0);

    // 잘못된 반경은 Warning 뒤 값을 그대로 둔다(getter와 등록이 같다).
    const uint32 before = scene.Warnings();
    auto rejected = scene.On(invoker, [](NavigationInvokerComponent& value) noexcept {
        return value.SetGenerationRadii(-1.0f, 10.0f);
    });
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Warnings() == before + 1);
    auto kept = scene.On(invoker, [](NavigationInvokerComponent& value) noexcept {
        return value.GenerationRadius();
    });
    REQUIRE(kept);
    CHECK(kept.Value() == 1000.0f);
    settings = navigation->FindNavigationInvoker(actor.Value());
    REQUIRE(settings != nullptr);
    CHECK(settings->generationRadius == 1000.0);

    // agent 마스크가 등록에 간다.
    REQUIRE(scene.On(invoker, [](NavigationInvokerComponent& value) noexcept {
        value.supportedAgents = 1u;
        return value.SetEnabled(false).IsOk() && value.SetEnabled(true).IsOk();
    }));
    settings = navigation->FindNavigationInvoker(actor.Value());
    REQUIRE(settings != nullptr);
    CHECK(settings->supportedAgents == 1u);

    // component를 파괴하면 풀린다.
    REQUIRE(world.DestroyComponent(invoker));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->InvokerCount() == 0);
}

// 42.3절: 같은 Actor의 컴포넌트 둘은 Actor 하나로 등록되고(나중 값) 어느 쪽을 꺼도 풀린다(UE와
// 같다). 남은 쪽은 다시 켜지기 전까지 등록되지 않는다.
TEST(NavigationSubsystem_InvokerComponentPairOnActor) {
    InvokerComponentScene scene("radi");
    REQUIRE(scene.ready);
    World& world = *scene.fixture.world;
    NavigationWorldSubsystem* navigation = scene.fixture.Navigation();
    REQUIRE(navigation != nullptr);
    auto actor = world.SpawnActor<NavSubsystemActor>();
    REQUIRE(actor);
    auto first = world.AddComponent<NavigationInvokerComponent>(actor.Value());
    REQUIRE(first);
    REQUIRE(scene.On(first.Value(), [](NavigationInvokerComponent& value) noexcept {
        return value.SetGenerationRadii(500.0f, 900.0f);
    }));
    auto second = world.AddComponent<NavigationInvokerComponent>(actor.Value());
    REQUIRE(second);
    CHECK(navigation->InvokerCount() == 1);
    const NavInvokerSettings* settings = navigation->FindNavigationInvoker(actor.Value());
    REQUIRE(settings != nullptr);
    CHECK(settings->generationRadius == NavInvokerDefaultGenerationRadius);

    // 첫째를 끄면 Actor 등록이 풀리고 둘째가 켜져 있어도 그대로다.
    REQUIRE(scene.On(first.Value(), [](NavigationInvokerComponent& value) noexcept {
        return value.SetEnabled(false);
    }));
    CHECK(navigation->InvokerCount() == 0);
    REQUIRE(scene.On(second.Value(), [](NavigationInvokerComponent& value) noexcept {
        return value.SetEnabled(false).IsOk() && value.SetEnabled(true).IsOk();
    }));
    CHECK(navigation->InvokerCount() == 1);
}

// 42.3절(리뷰 M-1): Actor가 꺼지면 풀리고 다시 켜지면 등록된다. 꺼진 Actor에서 반경을 바꿔도
// 등록하지 않고, 그 상태로 컴포넌트를 파괴해도 남는 등록이 없다. 처음부터 꺼진 컴포넌트는 등록하지
// 않는다.
TEST(NavigationSubsystem_InvokerComponentFollowsActor) {
    InvokerComponentScene scene("radi");
    REQUIRE(scene.ready);
    World& world = *scene.fixture.world;
    NavigationWorldSubsystem* navigation = scene.fixture.Navigation();
    REQUIRE(navigation != nullptr);
    auto actor = world.SpawnActor<NavSubsystemActor>();
    REQUIRE(actor);
    auto added = world.AddComponent<NavigationInvokerComponent>(actor.Value());
    REQUIRE(added);
    const auto setActorEnabled = [&](bool enabled) noexcept {
        return world.With<Actor>(
            actor.Value(), [enabled](Actor& value) noexcept { return value.SetEnabled(enabled); });
    };

    REQUIRE(setActorEnabled(false));
    CHECK(navigation->InvokerCount() == 0);
    REQUIRE(setActorEnabled(true));
    CHECK(navigation->InvokerCount() == 1);

    REQUIRE(setActorEnabled(false));
    REQUIRE(scene.On(added.Value(), [](NavigationInvokerComponent& value) noexcept {
        return value.SetGenerationRadii(700.0f, 800.0f);
    }));
    CHECK(navigation->InvokerCount() == 0);
    REQUIRE(world.DestroyComponent(added.Value()));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation->InvokerCount() == 0);

    // 처음부터 꺼진 컴포넌트는 등록하지 않는다.
    REQUIRE(setActorEnabled(true));
    auto other = world.SpawnActor<NavSubsystemActor>();
    REQUIRE(other);
    REQUIRE(world.With<Actor>(other.Value(),
                              [](Actor& value) noexcept { return value.SetEnabled(false); }));
    auto disabled = world.AddComponent<NavigationInvokerComponent>(other.Value());
    REQUIRE(disabled);
    CHECK(navigation->InvokerCount() == 0);
}

// 42.3절(리뷰 M-2): navigation 없는 게임 World에서는 컴포넌트마다 Warning 한 번, Preview World는
// 조용하다.
TEST(NavigationSubsystem_InvokerComponentWithoutNavigation) {
    InvokerComponentScene scene("has no navigation system to register with");
    REQUIRE(scene.fixture.registered);
    WorldDesc desc;
    desc.name = "NoNavigation";
    desc.context = {0x4e4f4e41ull, 1};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.objects.names = &scene.fixture.settings.names;
    auto created = UniquePtr<World>::TryMake(scene.fixture.allocator, scene.fixture.allocator,
                                             scene.fixture.types, desc);
    REQUIRE(created);
    World& world = *created.Value();
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<NavSubsystemActor>();
    REQUIRE(actor);
    auto added = world.AddComponent<NavigationInvokerComponent>(actor.Value());
    REQUIRE(added);
    REQUIRE(world.With<NavigationInvokerComponent>(
        added.Value(), [](NavigationInvokerComponent& value) noexcept {
            return value.SetEnabled(false).IsOk() && value.SetEnabled(true).IsOk();
        }));
    CHECK(scene.Warnings() == 1);

    InvokerComponentScene preview("has no navigation system to register with", WorldKind::Preview);
    REQUIRE(preview.ready);
    CHECK(preview.fixture.Navigation() == nullptr);
    auto previewActor = preview.fixture.world->SpawnActor<NavSubsystemActor>();
    REQUIRE(previewActor);
    REQUIRE(preview.fixture.world->AddComponent<NavigationInvokerComponent>(previewActor.Value()));
    CHECK(preview.Warnings() == 0);
}

} // namespace rocks::test::navigation_subsystem_tests_file
