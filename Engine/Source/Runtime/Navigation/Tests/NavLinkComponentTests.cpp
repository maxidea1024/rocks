// link 컴포넌트 World 시험이다(Docs/Design/Navigation 6.3.2절 NV6a2): 기본값과 경계, 시작 빌드의
// 떨어짐 투영(물리 장면 WorldStatic trace — 바닥보다 먼저 놓은 proxy도 같다), Dynamic·
// DynamicModifiersOnly의 등록·값 바뀜·이동·파괴 갱신과 전체 다시 짓기와 같은 tile byte, 방향,
// 떨어짐 길이 0, 관여 끄기, 대기와 Rebuild·EndPlay, 같은 프레임 등록 순서, 주인 Actor 무시, agent
// 마다 한 번인 보고 Warning(tile 넘김·높은 시작점·다각형 없음)과 모르는 area Warning(이동·관계없는
// 다시 짓기는 다시 알리지 않고 값 바뀜은 다시 알림).
#include "NavTestGeometry.h"

#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionSettings.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavLink.generated.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.h>
#include <World/Navigation/INavLinkCustom.generated.h>
#include <World/Navigation/NavPathPoint.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

namespace rocks::test::nav_link_component_tests_file {

using nav_test_geometry::PathQuery;

namespace {

// 장면: 양쪽 바닥(윗면 z = 0) 사이 x −150..150 틈이다. 다리가 없어 link로만 건넌다.
constexpr double FloorHalfX = 450.0;      // cm
constexpr double FloorHalfY = 500.0;      // cm
constexpr double FloorCenterX = 600.0;    // cm
constexpr double SlabHalfZ = 10.0;        // cm
constexpr double PathEndX = 800.0;        // cm
const Vec3d VolumeScale(15.0, 10.0, 3.0); // 기본 반 크기 100 → 1500 × 1000 × 300
// 틈을 건너는 link 끝점이다(왼쪽은 바닥 가까이, 오른쪽은 떨어짐 투영 전 높이).
constexpr double LinkLeftX = -250.0;
constexpr double LinkRightX = 250.0;
constexpr double LinkLowZ = 10.0;
constexpr double LinkHighZ = 200.0;
// 기본 link 경계 반 크기다(점 ±50 + snapRadius 30).
const Vec3d DefaultLinkExtent(30.0, 80.0, 30.0);
constexpr double ExtentTolerance = 0.001;
// link를 바닥 밖(경계 volume 밖)으로 옮기는 y다.
constexpr double MovedAwayY = 2000.0;
// 오른쪽 끝점 아래 막는 상자다(바닥 위 z 90..110).
const Vec3d BlockerLocation(LinkRightX, 0.0, 100.0);
const Vec3d BlockerHalf(40.0, 40.0, 10.0);
// Warning 장면: Small tile(폭 988)을 셋 넘는 link, 높은 시작점, 틈 안 시작점, 모르는 area link.
constexpr double SpanX = 1000.0;
constexpr double HighStartY = 300.0;
constexpr double HighStartZ = 250.0;
constexpr double LooseStartX = -120.0;
constexpr double LooseY = -300.0;
constexpr double MissingAreaY = -150.0;
// 관계없는 형상 바뀜이다(바닥 아래 얇은 판 — 모든 tile을 다시 짓고 link 연결은 그대로).
const Vec3d UnrelatedLocation(0.0, 0.0, -200.0);
const Vec3d UnrelatedHalf(1100.0, 450.0, 5.0);
// 문제 있는 link를 옮기는 y 걸음과 횟수다.
constexpr double WanderStepY = 10.0;
constexpr int WanderSteps = 3;
// 값을 바꿔 다시 알리게 하는 snapRadius다.
constexpr double ChangedSnapRadius = 31.0;
// 빌드 높이 범위(경계 z ±300) 훨씬 위 link의 높이와 y다.
constexpr double FarAboveZ = 1500.0;
constexpr double FarAboveY = 200.0;
constexpr double TickSeconds = 1.0 / 60.0;
constexpr int MaxSettleTicks = 64;
// smart link 알림 장면: 반경 200, 간격 0.5초(30 Tick), Actor 상자 높이·반 크기, 먼 Actor y다.
constexpr double BroadcastRadius = 200.0;
constexpr double BroadcastInterval = 0.5;
constexpr double BroadcastAgentZ = 50.0;
const Vec3d BroadcastAgentHalf(20.0, 20.0, 20.0);
constexpr double BroadcastFarY = 800.0;
constexpr uint32 BroadcastBeforeTicks = 29;
constexpr uint32 BroadcastAfterTicks = 2;
constexpr uint32 BroadcastQuietTicks = 40;
// 중점 갈래의 짧은 link 반 길이다(두 끝 거리 40 ≤ 200 × 0.25).
constexpr double BroadcastShortHalf = 20.0;

// 엔진 기본과 같은 이름의 충돌 profile이다(경계 volume·link 컴포넌트 NoCollision, 상자는 클래스
// 기본 OverlapAllDynamic에서 BlockAll로 바꾼다 — 떨어짐 trace가 상자만 맞는다).
constexpr const char* BlockProfileName = "BlockAll";
constexpr const char* ProfileLayer = R"({ "Collision": { "profiles": [
    { "name": "NoCollision", "collisionEnabled": "NoCollision", "objectTypeName": "WorldStatic",
      "customResponses": [ { "channel": "Visibility", "response": "Ignore" },
                           { "channel": "Camera", "response": "Ignore" } ] },
    { "name": "BlockAll", "collisionEnabled": "QueryAndPhysics", "objectTypeName": "WorldStatic" },
    { "name": "OverlapAllDynamic", "collisionEnabled": "QueryOnly", "objectTypeName": "WorldDynamic" }
  ] } })";

constexpr const char* DynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";
constexpr const char* ModifiersOnlyLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly" } })";

// Small은 기본 tile(폭 988), Coarse는 큰 tile이다(같은 link가 Small에서만 tile을 넘는다).
constexpr const char* TwoAgentsLayer = R"({
  "Navigation": {
    "runtimeGeneration": "Dynamic",
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Coarse", "agent": { "radius": 34, "height": 144 },
        "generation": { "tileSize": 4000 } }
    ]
  }
})";

class NavLinkTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavLinkTestActor, Actor, 0x6e61766c696e6b61ull, 0x5d3a9c71e0b84f26ull)

public:
    explicit NavLinkTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// smart link 알림 대상이 되는 경로 추종 컴포넌트다(hook 없음).
class BroadcastPathAgent final : public PathFollowingAgentComponent {
    ROCKS_NATIVE_TYPE(BroadcastPathAgent, PathFollowingAgentComponent, 0x62636173746167ull,
                      0x4f81d26ca03b97e5ull)

public:
    explicit BroadcastPathAgent(Allocator& allocator) noexcept
        : PathFollowingAgentComponent(allocator) {
    }
};

// 물리 장면과 navigation subsystem을 가진 Game World다. layer가 비어 있지 않으면 그 설정 층을
// 얹는다.
struct LinkWorldFixture {
    explicit LinkWorldFixture(StringView layer = {}) noexcept
        : types(allocator), modules(types, allocator) {
        if (RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk()) {
            auto token = RegisterNativeClass<NavLinkTestActor>(types);
            registered = token.IsOk();
            if (token) {
                actorToken = token.Value();
            }
        }

        rocks::config::ConfigContext& context = settings.Context();
        registered = registered && RegisterWorldTypes(settings.registration).IsOk() &&
                     RegisterCollisionTypes(settings.registration).IsOk() &&
                     RegisterNavigationTypes(settings.registration).IsOk() &&
                     context.RegisterSettings<CollisionSettings>().IsOk() &&
                     context.RegisterSettings<NavigationSettings>().IsOk() &&
                     context
                         .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                       "<engine>", StringView(ProfileLayer))
                         .IsOk();
        if (!layer.IsEmpty()) {
            registered =
                registered && context
                                  .AddLayerText(rocks::config::ConfigLayer::Engine,
                                                "Navigation.json5", "Engine", "<engine>", layer)
                                  .IsOk();
        }

        registered = registered && context.Sync().IsOk();

        subsystemTypes[0] = PhysicsWorldSubsystem::Type();
        subsystemTypes[1] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavLinkComponent";
        desc.context = {0x4e41564cull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = &settings.Context();
        desc.objects.names = &settings.names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~LinkWorldFixture() {
        if (world) {
            (void)world->Shutdown();
        }

        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && world->Initialize();
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return *world->GetSubsystem<NavigationWorldSubsystem>();
    }

    // actor(없으면 새 시험 Actor)에 location·반 크기 half인 상자를 더한다.
    ObjectHandle AddBox(const Vec3d& location, const Vec3d& half, ObjectHandle actor = {},
                        bool affectsNavigation = true) noexcept {
        if (actor.IsNull()) {
            auto spawned = world->SpawnActor<NavLinkTestActor>();
            if (!spawned) {
                return {};
            }

            actor = spawned.Value();
        }

        auto added = world->AddComponent<BoxComponent>(actor);
        if (!added) {
            return {};
        }

        auto placed = world->With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
            box.SetCanEverAffectNavigation(affectsNavigation);
            return box.SetCollisionProfileName(StringView(BlockProfileName)).IsOk() &&
                   box.SetBoxExtent(half).IsOk() && box.SetRelativeLocation(location).IsOk();
        });
        return placed && placed.Value() ? added.Value() : ObjectHandle{};
    }

    bool AddFloors() noexcept {
        const Vec3d floorHalf(FloorHalfX, FloorHalfY, SlabHalfZ);
        return !AddBox(Vec3d(-FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull() &&
               !AddBox(Vec3d(FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull();
    }

    bool AddVolume() noexcept {
        return world
            ->SpawnActor<NavMeshBoundsVolume>(
                SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)))
            .IsOk();
    }

    // 원점에 proxy를 놓고 link 목록을 links로 바꾼다. link 컴포넌트를 돌려준다(proxy는 actorOut).
    ObjectHandle AddProxy(Span<const NavLink> links, ObjectHandle* actorOut = nullptr) noexcept {
        auto proxy = world->SpawnActor<NavLinkProxy>();
        if (!proxy) {
            return {};
        }

        auto component = world->With<NavLinkProxy>(proxy.Value(), [](NavLinkProxy& value) noexcept {
            return value.LinkComponentHandle();
        });
        if (!component || component.Value().IsNull()) {
            return {};
        }

        auto set =
            world->With<NavLinkComponent>(component.Value(), [&](NavLinkComponent& value) noexcept {
                return value.SetLinks(links).IsOk();
            });
        if (!set || !set.Value()) {
            return {};
        }

        if (actorOut != nullptr) {
            *actorOut = proxy.Value();
        }

        return component.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    rocks::test::config::ConfigFixture settings;
    WorldSubsystemType subsystemTypes[2];
    UniquePtr<World> world;
};

NavLink MakeLink(const Vec3d& left, const Vec3d& right) noexcept {
    NavLink link;
    link.left = left;
    link.right = right;
    return link;
}

// 틈을 건너는 link다(오른쪽은 떨어짐 투영으로 바닥에 닿는다).
// link 다각형 중심 비교 허용 오차다(cm — float 정점).
constexpr double LinkCenterTolerance = 1.0e-3;

NavLink FallLink() noexcept {
    return MakeLink(Vec3d(LinkLeftX, 0.0, LinkLowZ), Vec3d(LinkRightX, 0.0, LinkHighZ));
}

// 거꾸로 방향 link다(끝점 left가 떨어짐 투영으로 바닥에 닿는다 — UE 교환 뒤 짝).
NavLink ReverseFallLink() noexcept {
    NavLink link = MakeLink(Vec3d(LinkLeftX, 0.0, LinkHighZ), Vec3d(LinkRightX, 0.0, LinkLowZ));
    link.direction = NavLinkDirection::RightToLeft;
    return link;
}

bool SetAffectsNavigation(World& world, ObjectHandle component, bool affects) noexcept {
    auto set = world.With<NavLinkComponent>(component, [&](NavLinkComponent& value) noexcept {
        value.SetCanEverAffectNavigation(affects);
        return true;
    });
    return set && set.Value();
}

NavPathResult FindAcross(NavigationSystem& navigation, double fromX, double toX,
                         const NavAgentProperties& agent = {}) noexcept {
    return navigation.FindPath(PathQuery({fromX, 0.0, 0.0}, {toX, 0.0, 0.0}), agent);
}

bool Reaches(const NavPathResult& path) noexcept {
    return path.result == NavQueryResult::Success && !path.partial;
}

// 왼쪽 바닥에서 오른쪽 바닥까지 닿는지다.
bool Crosses(NavigationSystem& navigation, const NavAgentProperties& agent = {}) noexcept {
    return Reaches(FindAcross(navigation, -PathEndX, PathEndX, agent));
}

// 오른쪽에서 왼쪽까지 닿는지다.
bool CrossesBack(NavigationSystem& navigation) noexcept {
    return Reaches(FindAcross(navigation, PathEndX, -PathEndX));
}

bool HasLinkPoint(const NavPathResult& path) noexcept {
    for (const NavPathPoint& point : path.path.points) {
        if ((point.flags & NavPathPointOffMeshLink) != 0) {
            return true;
        }
    }

    return false;
}

NavAgentProperties Sized(float radius, float height) noexcept {
    NavAgentProperties properties;
    properties.radius = radius;
    properties.height = height;
    return properties;
}

// 대기 link·tile이 빌 때까지 Tick한다(적어도 한 번).
bool Settle(World& world, NavigationWorldSubsystem& navigation) noexcept {
    for (int i = 0; i < MaxSettleTicks; ++i) {
        if (!world.Tick(TickSeconds)) {
            return false;
        }

        if (navigation.PendingTileCount() == 0u && navigation.PendingNavLinkCount() == 0u) {
            return true;
        }
    }

    return false;
}

bool SetComponentLinks(World& world, ObjectHandle component, Span<const NavLink> links) noexcept {
    auto set = world.With<NavLinkComponent>(
        component, [&](NavLinkComponent& value) noexcept { return value.SetLinks(links).IsOk(); });
    return set && set.Value();
}

bool MoveComponent(World& world, ObjectHandle component, const Vec3d& location) noexcept {
    auto moved = world.With<NavLinkComponent>(component, [&](NavLinkComponent& value) noexcept {
        return value.SetRelativeLocation(location).IsOk();
    });
    return moved && moved.Value();
}

bool TileBytes(NavMesh& navMesh, Array<uint8>& out) noexcept {
    out.Clear();
    return navigation::AppendTileBytes(navMesh, out).IsOk();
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

// link Warning 종류별 수다.
class LinkWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning) {
            return Result<void>::Success();
        }

        if (Contains(event.message, "spans more than one navmesh tile")) {
            ++spans;
        } else if (Contains(event.message, "start point is not near the navmesh")) {
            ++offNavmesh;
        } else if (Contains(event.message, "no navmesh polygon is within")) {
            ++noPolygon;
        } else if (Contains(event.message, "not in the navigation area table")) {
            ++unknownArea;
        }

        return Result<void>::Success();
    }

    uint32 spans = 0;
    uint32 offNavmesh = 0;
    uint32 noPolygon = 0;
    uint32 unknownArea = 0;
};

// 등록·값 바뀜·방향·떨어짐 길이·이동·파괴가 다음 Tick에 tile로 반영된다(Dynamic·ModifiersOnly).
void CheckRuntimeUpdates(StringView layer) noexcept {
    LinkWorldFixture fixture(layer);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(fixture.AddFloors());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.NavLinkCount() == 0u);
    CHECK(!Crosses(navigation));

    // 등록과 값 바뀜은 대기 하나이고 다음 Tick 처음에 투영한다.
    const NavLink fall = FallLink();
    ObjectHandle proxy;
    const ObjectHandle component = fixture.AddProxy(Span<const NavLink>(&fall, 1), &proxy);
    REQUIRE(!component.IsNull());
    CHECK(navigation.PendingNavLinkCount() == 1u);
    CHECK(!Crosses(navigation));
    REQUIRE(Settle(world, navigation));
    CHECK(navigation.NavLinkCount() == 1u);
    CHECK(Crosses(navigation));
    CHECK(CrossesBack(navigation));
    CHECK(HasLinkPoint(FindAcross(navigation, -PathEndX, PathEndX)));

    // 증분 tile은 전체 다시 짓기 tile과 byte가 같다. 빌드 높이 범위 훨씬 위 link(어느 tile
    // 수집에도 닿지 않는다)가 있어도 그 끝 tile을 다시 지은 byte가 같다(6.3.1절 개정 55).
    NavLink farAbove =
        MakeLink(Vec3d(LinkLeftX, FarAboveY, FarAboveZ), Vec3d(LinkRightX, FarAboveY, FarAboveZ));
    farAbove.maxFallDownLength = 0.0;
    REQUIRE(!fixture.AddProxy(Span<const NavLink>(&farAbove, 1)).IsNull());
    REQUIRE(Settle(world, navigation));
    REQUIRE(SetComponentLinks(world, component, Span<const NavLink>(&fall, 1)));
    REQUIRE(Settle(world, navigation));
    CHECK(navigation.NavLinkCount() == 2u);
    Array<uint8> incremental(fixture.allocator);
    Array<uint8> full(fixture.allocator);
    REQUIRE(TileBytes(navigation.AgentNavMesh(0), incremental));
    REQUIRE(navigation.Rebuild());
    REQUIRE(TileBytes(navigation.AgentNavMesh(0), full));
    CHECK(incremental.Size() == full.Size());
    CHECK(incremental.Size() == full.Size() &&
          memcmp(incremental.Data(), full.Data(), full.Size()) == 0);

    // 대기가 있는 채 Rebuild는 표를 새로 만들고 대기를 비운다.
    REQUIRE(SetComponentLinks(world, component, Span<const NavLink>(&fall, 1)));
    CHECK(navigation.PendingNavLinkCount() == 1u);
    REQUIRE(navigation.Rebuild());
    CHECK(navigation.PendingNavLinkCount() == 0u);
    CHECK(navigation.NavLinkCount() == 2u);
    CHECK(Crosses(navigation));

    // 한 방향: RightToLeft는 오른쪽에서 왼쪽으로만 건너고 끝점 left가 바닥으로 내려간다.
    const NavLink oneWay = ReverseFallLink();
    REQUIRE(SetComponentLinks(world, component, Span<const NavLink>(&oneWay, 1)));
    REQUIRE(Settle(world, navigation));
    CHECK(!Crosses(navigation));
    CHECK(CrossesBack(navigation));

    // 떨어짐 길이 0이면 높은 끝점을 그대로 둬 이어지지 않는다.
    NavLink noFall = FallLink();
    noFall.maxFallDownLength = 0.0;
    REQUIRE(SetComponentLinks(world, component, Span<const NavLink>(&noFall, 1)));
    REQUIRE(Settle(world, navigation));
    CHECK(!Crosses(navigation));
    CHECK(!CrossesBack(navigation));

    // 이동: 바닥 밖으로 옮기면 옛 자리 tile에서 빠지고 되돌리면 다시 건넌다.
    REQUIRE(SetComponentLinks(world, component, Span<const NavLink>(&fall, 1)));
    REQUIRE(Settle(world, navigation));
    REQUIRE(Crosses(navigation));
    REQUIRE(MoveComponent(world, component, Vec3d(0.0, MovedAwayY, 0.0)));
    REQUIRE(Settle(world, navigation));
    CHECK(!Crosses(navigation));
    REQUIRE(MoveComponent(world, component, Vec3d::Zero()));
    REQUIRE(Settle(world, navigation));
    CHECK(Crosses(navigation));

    // 관여를 끄면 표에서 바로 빠지고(대기도) 켜면 다시 투영한다.
    REQUIRE(SetAffectsNavigation(world, component, false));
    CHECK(navigation.NavLinkCount() == 1u);
    CHECK(navigation.PendingNavLinkCount() == 0u);
    REQUIRE(Settle(world, navigation));
    CHECK(!Crosses(navigation));
    REQUIRE(SetAffectsNavigation(world, component, true));
    CHECK(navigation.PendingNavLinkCount() == 1u);
    REQUIRE(Settle(world, navigation));
    CHECK(navigation.NavLinkCount() == 2u);
    CHECK(Crosses(navigation));

    // 파괴: 해제 통지(파괴 요청을 처리하는 Tick 끝)가 표에서 바로 빼고 다음 Tick에 tile에서도
    // 빠진다.
    REQUIRE(world.DestroyActor(proxy));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(navigation.NavLinkCount() == 1u);
    CHECK(navigation.PendingNavLinkCount() == 0u);
    REQUIRE(Settle(world, navigation));
    CHECK(!Crosses(navigation));

    // EndPlay는 투영 대기를 비운다.
    REQUIRE(!fixture.AddProxy(Span<const NavLink>(&fall, 1)).IsNull());
    CHECK(navigation.PendingNavLinkCount() == 1u);
    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    CHECK(navigation.PendingNavLinkCount() == 0u);
}

// 정적 시작 빌드에서 오른쪽 끝점 아래에 상자를 둔다. sameActor면 proxy에 붙인다(주인 무시).
bool CrossesWithBlocker(bool sameActor) noexcept {
    LinkWorldFixture fixture;
    if (!fixture.Start()) {
        return false;
    }

    World& world = *fixture.world;
    const NavLink fall = FallLink();
    ObjectHandle proxy;
    if (fixture.AddProxy(Span<const NavLink>(&fall, 1), &proxy).IsNull() || !fixture.AddFloors() ||
        !fixture.AddVolume()) {
        return false;
    }

    // 막는 상자는 navigation 형상에 넣지 않는다(trace만 맞는다).
    if (fixture.AddBox(BlockerLocation, BlockerHalf, sameActor ? proxy : ObjectHandle{}, false)
            .IsNull() ||
        !world.BeginPlay()) {
        return false;
    }

    return Crosses(fixture.Navigation());
}

} // namespace

TEST(NavLinkComponent_Defaults) {
    LinkWorldFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    NavLink defaults;
    CHECK(defaults.left == Vec3d(0.0, -NavLink::DefaultPointOffset, 0.0));
    CHECK(defaults.right == Vec3d(0.0, NavLink::DefaultPointOffset, 0.0));
    CHECK(defaults.direction == NavLinkDirection::BothWays);
    CHECK(defaults.leftProjectHeight == 0.0);
    CHECK(defaults.maxFallDownLength == NavLink::DefaultMaxFallDownLength);
    CHECK(defaults.snapRadius == NavLink::DefaultSnapRadius);
    CHECK(defaults.area.IsNone());
    CHECK(defaults.supportedAgents == NavAllAgentsMask);

    auto proxy = world.SpawnActor<NavLinkProxy>();
    REQUIRE(proxy);
    auto component = world.With<NavLinkProxy>(
        proxy.Value(), [](NavLinkProxy& value) noexcept { return value.LinkComponentHandle(); });
    REQUIRE(component);
    REQUIRE(!component.Value().IsNull());
    auto checked =
        world.With<NavLinkComponent>(component.Value(), [](NavLinkComponent& value) noexcept {
            CHECK(value.Links().Size() == 1u);
            CHECK(value.CanEverAffectNavigation());
            CHECK(!value.SetLink(1, NavLink{}));
            const Vec3d extent = value.Bounds().boxExtent;
            CHECK(math::Abs(extent.x - DefaultLinkExtent.x) <= ExtentTolerance);
            CHECK(math::Abs(extent.y - DefaultLinkExtent.y) <= ExtentTolerance);
            CHECK(math::Abs(extent.z - DefaultLinkExtent.z) <= ExtentTolerance);

            // 값 바뀜은 경계를 다시 계산한다.
            NavLink wide;
            wide.right = Vec3d(0.0, 2.0 * NavLink::DefaultPointOffset, 0.0);
            CHECK(value.SetLink(0, wide));
            const double grown = 1.5 * NavLink::DefaultPointOffset + NavLink::DefaultSnapRadius;
            CHECK(math::Abs(value.Bounds().boxExtent.y - grown) <= ExtentTolerance);
            return true;
        });
    CHECK(checked);
}

TEST(NavLinkComponent_StaticStartBuildProjects) {
    // 바닥보다 먼저 놓은 proxy도 시작 빌드 수집 앞에 투영한다(떨어짐 trace가 바닥을 맞힌다).
    LinkWorldFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const NavLink fall = FallLink();
    REQUIRE(!fixture.AddProxy(Span<const NavLink>(&fall, 1)).IsNull());
    REQUIRE(fixture.AddFloors());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.NavLinkCount() == 1u);
    CHECK(navigation.PendingNavLinkCount() == 0u);
    const NavPathResult path = FindAcross(navigation, -PathEndX, PathEndX);
    CHECK(Reaches(path));
    CHECK(HasLinkPoint(path));
    CHECK(CrossesBack(navigation));

    // crowd 따라가기 조회(7.6절 NV7b1): 경로의 link 점 다각형은 off-mesh 연결이고, 끝점은 link
    // 차례(left 쪽 시작, right 쪽 끝), 중심은 두 끝점 가운데다.
    NavPolyRef linkPoly = InvalidNavPolyRef;
    for (const NavPathPoint& point : path.path.points) {
        if ((point.flags & NavPathPointOffMeshLink) != 0) {
            linkPoly = point.polyRef;
            break;
        }
    }

    REQUIRE(linkPoly != InvalidNavPolyRef);
    Vec3d start;
    Vec3d end;
    REQUIRE(navigation.LinkEndPoints(0, linkPoly, start, end));
    CHECK(math::Abs(start.x - LinkLeftX) < math::Abs(start.x - LinkRightX));
    CHECK(math::Abs(end.x - LinkRightX) < math::Abs(end.x - LinkLeftX));
    Result<Vec3d> center = navigation.PolyCenter(0, linkPoly);
    REQUIRE(center);
    CHECK(math::Abs(center.Value().x - (start.x + end.x) * 0.5) <= LinkCenterTolerance);
    CHECK(math::Abs(center.Value().z - (start.z + end.z) * 0.5) <= LinkCenterTolerance);
}

TEST(NavLinkComponent_DynamicUpdates) {
    CheckRuntimeUpdates(StringView(DynamicLayer));
}

TEST(NavLinkComponent_ModifiersOnlyUpdates) {
    CheckRuntimeUpdates(StringView(ModifiersOnlyLayer));
}

TEST(NavLinkComponent_DynamicSameFrameOrder) {
    // 같은 프레임에 link proxy를 끝점 아래 바닥보다 먼저 놓아도 다음 Tick 처음 투영이 바닥을
    // 맞힌다(ND27 — 그 프레임 등록이 다 끝난 뒤).
    LinkWorldFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const Vec3d floorHalf(FloorHalfX, FloorHalfY, SlabHalfZ);
    REQUIRE(!fixture.AddBox(Vec3d(-FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull());
    REQUIRE(fixture.AddVolume());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const NavLink fall = FallLink();
    REQUIRE(!fixture.AddProxy(Span<const NavLink>(&fall, 1)).IsNull());
    REQUIRE(!fixture.AddBox(Vec3d(FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull());
    REQUIRE(Settle(world, navigation));
    CHECK(navigation.NavLinkCount() == 1u);
    CHECK(Crosses(navigation));
}

TEST(NavLinkComponent_ProjectionIgnoresOwner) {
    // proxy Actor의 상자는 trace가 무시하고 다른 Actor의 상자는 끝점을 멈춘다(UE 주인 무시).
    CHECK(CrossesWithBlocker(true));
    CHECK(!CrossesWithBlocker(false));
}

TEST(NavLinkComponent_WarnsOncePerAgent) {
    LinkWarningCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    LinkWorldFixture fixture{StringView(TwoAgentsLayer)};
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(fixture.AddFloors());
    REQUIRE(fixture.AddVolume());

    // Small에서만 tile을 넘는 link, 높은 시작점, 틈 안 시작점, 모르는 area의 쓸 수 있는 link(Small
    // 전용 — Coarse는 tile을 넘지 않는 첫 link로만 건넌다)다.
    auto missing = fixture.settings.names.TryIntern(StringView("Missing"));
    REQUIRE(missing);
    NavLink links[4] = {
        MakeLink(Vec3d(-SpanX, 0.0, LinkLowZ), Vec3d(SpanX, 0.0, LinkHighZ)),
        MakeLink(Vec3d(LinkLeftX, HighStartY, HighStartZ), Vec3d(LinkRightX, HighStartY, LinkLowZ)),
        MakeLink(Vec3d(LooseStartX, LooseY, 0.0), Vec3d(LinkRightX, LooseY, LinkLowZ)),
        MakeLink(Vec3d(LinkLeftX, MissingAreaY, LinkLowZ),
                 Vec3d(LinkRightX, MissingAreaY, LinkLowZ)),
    };
    links[3].area = missing.Value();
    links[3].supportedAgents = 1u;
    const ObjectHandle component = fixture.AddProxy(Span<const NavLink>(links));
    REQUIRE(!component.IsNull());
    REQUIRE(world.BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.AgentCount() == 2u);
    (void)logs.Pump();
    CHECK(counter.spans == 1u);
    CHECK(counter.offNavmesh == 2u);
    CHECK(counter.noPolygon == 2u);
    CHECK(counter.unknownArea == 1u);
    // 모르는 area의 link는 기본 area로 쓴다(Small은 tile을 넘는 link 없이 그것으로 건넌다).
    // Coarse(큰 tile)는 Small에서 tile을 넘는 link로 건넌다.
    CHECK(Crosses(navigation, Sized(20.0f, 100.0f)));
    CHECK(Crosses(navigation, Sized(34.0f, 144.0f)));

    // 관계없는 형상 바뀜으로 모든 tile을 다시 지어도 다시 알리지 않는다.
    const uint64 rebuilt = navigation.TileRebuildCount();
    REQUIRE(!fixture.AddBox(UnrelatedLocation, UnrelatedHalf).IsNull());
    REQUIRE(Settle(world, navigation));
    CHECK(navigation.TileRebuildCount() > rebuilt);
    (void)logs.Pump();
    CHECK(counter.spans == 1u);
    CHECK(counter.offNavmesh == 2u);
    CHECK(counter.noPolygon == 2u);
    CHECK(counter.unknownArea == 1u);

    // 문제 있는 link를 여러 Tick 옮겨도(값은 같다) 다시 알리지 않는다.
    for (int step = 1; step <= WanderSteps; ++step) {
        REQUIRE(MoveComponent(world, component, Vec3d(0.0, WanderStepY * step, 0.0)));
        REQUIRE(Settle(world, navigation));
    }

    (void)logs.Pump();
    CHECK(counter.spans == 1u);
    CHECK(counter.offNavmesh == 2u);
    CHECK(counter.noPolygon == 2u);
    CHECK(counter.unknownArea == 1u);

    // 값을 바꾸면 다시 알린다.
    for (NavLink& link : links) {
        link.snapRadius = ChangedSnapRadius;
    }

    REQUIRE(SetComponentLinks(world, component, Span<const NavLink>(links)));
    REQUIRE(Settle(world, navigation));
    (void)logs.Pump();
    CHECK(counter.spans == 2u);
    CHECK(counter.offNavmesh == 4u);
    CHECK(counter.noPolygon == 4u);
    CHECK(counter.unknownArea == 2u);
}

// smart link 켬·끔 알림(AiRuntime 10.4절 — UE BroadcastStateChange·CollectNearbyAgents): 끄면
// 두 끝의 반경 구 겹침(Pawn 채널, 주인 무시)으로 모은 Actor 경로 추종을 filter에 넘긴다(가운데·먼
// Actor는 빠진다). 간격이 있으면 Tick이 다시 알리고, 상태를 바꾸면 예약이 지워진다.
TEST(NavLinkCustomComponent_Broadcast) {
    LinkWorldFixture fixture;
    auto agentType = RegisterNativeClass<BroadcastPathAgent>(fixture.types);
    REQUIRE(agentType);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto proxy = world.SpawnActor<NavLinkProxy>();
    REQUIRE(proxy);
    auto smart = world.With<NavLinkProxy>(proxy.Value(), [](NavLinkProxy& value) noexcept {
        return value.SmartLinkComponentHandle();
    });
    REQUIRE(smart);
    const ObjectHandle link = smart.Value();

    // 시작 끝 옆·끝 끝 옆·가운데·먼 자리 Actor마다 상자와 경로 추종이다.
    const Vec3d spots[] = {
        Vec3d(LinkLeftX, 0.0, BroadcastAgentZ), Vec3d(LinkRightX, 0.0, BroadcastAgentZ),
        Vec3d(0.0, 0.0, BroadcastAgentZ), Vec3d(0.0, BroadcastFarY, BroadcastAgentZ)};
    ObjectHandle agents[4];
    for (usize i = 0; i < 4; ++i) {
        auto actor = world.SpawnActor<NavLinkTestActor>();
        REQUIRE(actor);
        REQUIRE(!fixture.AddBox(spots[i], BroadcastAgentHalf, actor.Value(), false).IsNull());
        auto added = world.AddComponent<BroadcastPathAgent>(actor.Value());
        REQUIRE(added);
        agents[i] = added.Value();
    }

    struct Received {
        uint32 calls = 0;
        ObjectHandle agents[8];
        usize count = 0;
    } received;
    Received* const sink = &received;
    CHECK(world.With<NavLinkCustomComponent>(link, [&](NavLinkCustomComponent& value) noexcept {
        value.SetLinkData(Vec3d(LinkLeftX, 0.0, LinkLowZ), Vec3d(LinkRightX, 0.0, LinkLowZ),
                          NavLinkDirection::BothWays);
        value.SetBroadcastData(BroadcastRadius, CollisionChannel::Pawn, BroadcastInterval);
        value.SendBroadcastWhenDisabled(true);
        value.SetBroadcastFilter(NavLinkBroadcastFilterDelegate::CreateLambda(
            [sink](NavLinkCustomComponent&, Array<ObjectHandle>& list) noexcept {
                ++sink->calls;
                sink->count = list.Size();
                for (usize i = 0; i < list.Size() && i < 8; ++i) {
                    sink->agents[i] = list[i];
                }
            }));
    }));
    REQUIRE(world.BeginPlay().IsOk());
    REQUIRE(world.Tick(TickSeconds).IsOk());

    // 반경이 0이면 아무도 모으지 않는다(filter는 빈 목록으로 불린다 — UE ExecuteIfBound).
    CHECK(world.With<NavLinkCustomComponent>(link, [](NavLinkCustomComponent& value) noexcept {
        value.SetBroadcastData(0.0, CollisionChannel::Pawn, 0.0);
        value.SetEnabled(false);
        value.SetEnabled(true);
        value.SetBroadcastData(BroadcastRadius, CollisionChannel::Pawn, BroadcastInterval);
    }));
    CHECK(received.calls == 1u);
    CHECK(received.count == 0u);
    received.calls = 0;

    CHECK(world.With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { value.SetEnabled(false); }));
    CHECK(received.calls == 1u);
    CHECK(received.count == 2u);
    CHECK(received.count == 2u &&
          ((received.agents[0] == agents[0] && received.agents[1] == agents[1]) ||
           (received.agents[0] == agents[1] && received.agents[1] == agents[0])));

    // 간격(0.5초 = 30 Tick)마다 다시 알린다.
    for (uint32 i = 0; i < BroadcastBeforeTicks; ++i) {
        REQUIRE(world.Tick(TickSeconds).IsOk());
    }

    CHECK(received.calls == 1u);
    for (uint32 i = 0; i < BroadcastAfterTicks; ++i) {
        REQUIRE(world.Tick(TickSeconds).IsOk());
    }

    CHECK(received.calls == 2u);
    // 켜면(켬 알림 꺼짐) 예약이 지워져 더 알리지 않는다.
    CHECK(world.With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { value.SetEnabled(true); }));
    for (uint32 i = 0; i < BroadcastQuietTicks; ++i) {
        REQUIRE(world.Tick(TickSeconds).IsOk());
    }

    CHECK(received.calls == 2u);

    // 짧은 link(두 끝 거리 ≤ 반경 × 0.25)는 중점 하나에서 모은다 — 가운데 Actor만이다.
    CHECK(world.With<NavLinkCustomComponent>(link, [](NavLinkCustomComponent& value) noexcept {
        value.SetLinkData(Vec3d(-BroadcastShortHalf, 0.0, LinkLowZ),
                          Vec3d(BroadcastShortHalf, 0.0, LinkLowZ), NavLinkDirection::BothWays);
        value.SetBroadcastData(BroadcastRadius, CollisionChannel::Pawn, 0.0);
        value.SetEnabled(false);
    }));
    CHECK(received.calls == 3u);
    CHECK(received.count == 1u);
    CHECK(received.count == 1u && received.agents[0] == agents[2]);
    REQUIRE(world.Shutdown());
    fixture.world.Reset();
    CHECK(fixture.types.Unregister(agentType.Value()).IsOk());
}

} // namespace rocks::test::nav_link_component_tests_file
