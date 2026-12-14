// smart link 시험이다(Docs/Design/Navigation 6.11절, Docs/Design/AiRuntime 10.12절): custom link 표
// 등록·두 번 등록·해제와 칠하기(켬·끔·모르는 area·관찰 경로 무효·정규형 byte), id 충돌 새 id와 다시
// 지은 tile의 경로 점 id, tile 다시 짓기 뒤 칠하기, 경로 점 link id와 CustomLinkIdOf,
// NavLinkCustomComponent 기본값·obstacle, NavLinkProxy 관여, crowd link 시작·복귀. 공용 fixture는
// NavCrowdWorldTestSupport.h에 있다.
#include "NavCrowdWorldTestSupport.h"

#include <Navigation/NavLink.generated.h>
#include <Navigation/NavLink.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Core/Text/NamePool.h>
#include <World/Navigation/INavLinkCustom.generated.h>
#include <World/Navigation/NavLinkId.h>
#include <World/Navigation/NavPathPoint.h>

namespace rocks::test::nav_crowd_world_test_support {

namespace {

// 장면: 틈(x ±150)으로 나뉜 두 바닥(x 150..1050, y ±500)과 틈을 건너는 smart link(x ±250).
constexpr double SmartLinkFloorCenterX = 600.0;
const Vec3d SmartLinkFloorHalf(450.0, 500.0, SlabHalfZ);
constexpr double SmartLinkX = 250.0;
constexpr double SmartLinkZ = 10.0;
constexpr double SmartLinkPathX = 700.0;
// 둘째 link 줄이다(시험 줄에서 y +300).
constexpr double SmartLinkSecondY = AgentY + 300.0;
// 칠하기·다시 짓기가 반영되기를 기다리는 Tick 수다(동기 tile 다시 짓기 — scheduler 없음).
constexpr uint32 SmartLinkSettleTicks = 8;
// crowd가 link 앞에서 기다리는지 보는 Tick 수다.
constexpr uint32 SmartLinkWaitTicks = 20;
constexpr double SmartLinkPointTolerance = 1.0;
// obstacle 상자(오른쪽 바닥 x 500 둘레 반 크기 100 — 시험 줄을 덮는다)다.
const Vec3d SmartLinkObstacleOffset(500.0, AgentY, 0.0);
const Vec3d SmartLinkObstacleExtent(100.0, 100.0, 100.0);

constexpr const char* SmartLinkModifiersOnlyLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly" } })";

// 다음 SmartLinkCollidingComponent가 내세울 id다(0이면 자기 id).
uint32 SmartLinkForcedId = 0;

// 등록 때 정한 id를 내세워 id 충돌을 만드는 smart link다(충돌 뒤 navigation이 준 id를 쓴다).
class SmartLinkCollidingComponent final : public NavLinkCustomComponent {
    ROCKS_NATIVE_TYPE(SmartLinkCollidingComponent, NavLinkCustomComponent, 0x736d6c6b636f6c6cull,
                      0x9e2b47d10c5a83f6ull)

public:
    explicit SmartLinkCollidingComponent(Allocator& allocator) noexcept
        : NavLinkCustomComponent(allocator), forced_(SmartLinkForcedId) {
    }

    NavLinkId NavLinkCustomId() const noexcept override {
        return forced_ != 0 ? NavLinkId{forced_} : NavLinkCustomComponent::NavLinkCustomId();
    }

    void UpdateLinkId(NavLinkId id) noexcept override {
        forced_ = 0;
        ++updates;
        NavLinkCustomComponent::UpdateLinkId(id);
    }

    uint32 updates = 0;

private:
    uint32 forced_;
};

// 등록 guard다(World를 먼저 치운 뒤 푼다).
struct SmartLinkTypeGuard {
    explicit SmartLinkTypeGuard(CrowdFixture& owner) noexcept : fixture(owner) {
        auto token = RegisterNativeClass<SmartLinkCollidingComponent>(fixture.types);
        registered = token.IsOk();
        if (token) {
            value = token.Value();
        }
    }

    ~SmartLinkTypeGuard() {
        fixture.world.Reset();
        if (registered) {
            CHECK(fixture.types.Unregister(value).IsOk());
        }
    }

    CrowdFixture& fixture;
    TypeRegistrationToken value{};
    bool registered = false;
};

// 원점 proxy를 놓고 root link를 비운 뒤 smart link를 y 줄 틈에 걸친다. smart link 컴포넌트를
// 돌려준다(proxy는 actorOut).
ObjectHandle SmartLinkSpawn(CrowdFixture& fixture, double y, bool relevant,
                            ObjectHandle* actorOut = nullptr) noexcept {
    World& world = *fixture.world;
    auto proxy = world.SpawnActor<NavLinkProxy>();
    if (!proxy) {
        return {};
    }

    ObjectHandle root;
    ObjectHandle smart;
    (void)world.With<NavLinkProxy>(proxy.Value(), [&](NavLinkProxy& value) noexcept {
        root = value.LinkComponentHandle();
        smart = value.SmartLinkComponentHandle();
    });
    auto cleared = world.With<NavLinkComponent>(
        root, [](NavLinkComponent& value) noexcept { return value.SetLinks({}).IsOk(); });
    auto placed =
        world.With<NavLinkCustomComponent>(smart, [&](NavLinkCustomComponent& link) noexcept {
            link.SetLinkData(Vec3d(-SmartLinkX, y, SmartLinkZ), Vec3d(SmartLinkX, y, SmartLinkZ),
                             NavLinkDirection::BothWays);
            link.SetNavigationRelevancy(relevant);
        });
    if (!cleared || !cleared.Value() || !placed) {
        return {};
    }

    if (actorOut != nullptr) {
        *actorOut = proxy.Value();
    }

    return smart;
}

// Initialize·두 바닥·경계 volume까지다(BeginPlay 전).
bool SmartLinkScene(CrowdFixture& fixture) noexcept {
    return fixture.world->Initialize().IsOk() &&
           !fixture.AddBox(Vec3d(-SmartLinkFloorCenterX, 0.0, -SlabHalfZ), SmartLinkFloorHalf)
                .IsNull() &&
           !fixture.AddBox(Vec3d(SmartLinkFloorCenterX, 0.0, -SlabHalfZ), SmartLinkFloorHalf)
                .IsNull() &&
           fixture.AddVolume();
}

NavPathResult SmartLinkFind(NavigationWorldSubsystem& navigation, double y) noexcept {
    NavPathQuery query;
    query.start = Vec3d(-SmartLinkPathX, y, 0.0);
    query.end = Vec3d(SmartLinkPathX, y, 0.0);
    return navigation.FindPath(query);
}

bool SmartLinkCrosses(NavigationWorldSubsystem& navigation, double y) noexcept {
    const NavPathResult found = SmartLinkFind(navigation, y);
    return found.result == NavQueryResult::Success && !found.partial;
}

// 경로의 off-mesh 점이다(없으면 거짓).
bool SmartLinkOffMeshPoint(const NavPathResult& path, NavPathPoint& out) noexcept {
    for (const NavPathPoint& point : path.path.points) {
        if ((point.flags & NavPathPointOffMeshLink) != 0) {
            out = point;
            return true;
        }
    }

    return false;
}

NavLinkId SmartLinkIdOf(World& world, ObjectHandle link) noexcept {
    auto id = world.With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { return value.NavLinkCustomId(); });
    return id ? id.Value() : NavLinkId{};
}

void SmartLinkSetEnabled(World& world, ObjectHandle link, bool enabled) noexcept {
    CHECK(world.With<NavLinkCustomComponent>(
        link, [enabled](NavLinkCustomComponent& value) noexcept { value.SetEnabled(enabled); }));
}

// 경로 관찰 사건 수다.
struct SmartLinkWatchCount {
    uint32 invalidated = 0;
};

} // namespace

// 등록·두 번 등록 거부·해제와 켬·끔 칠하기: 끄면 link 다각형이 Null·flags 0이라 경로가 건너지
// 못하고 관찰 경로가 Invalidated다. 모르는 area는 Warning 한 번 뒤 닫힌다. 정규형 byte는 칠하기와
// 관계없다. proxy를 지우면 표에서 빠지고(Static — 다시 짓지 않는다) link 다각형이 닫힌다(6.11절
// ND46–ND49).
TEST(NavCustomLink_RegisterAndArea) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    ObjectHandle proxy;
    const ObjectHandle link = SmartLinkSpawn(fixture, AgentY, true, &proxy);
    REQUIRE(!link.IsNull());
    REQUIRE(world.BeginPlay().IsOk());
    NavigationWorldSubsystem& navigation = *fixture.Navigation();
    NavMesh& navMesh = navigation.AgentNavMesh(0);
    const NavLinkId id = SmartLinkIdOf(world, link);
    REQUIRE(id.IsValid());
    CHECK(navigation.CustomLinkCount() == 1u);
    CHECK(navigation.CustomLink(id) == link);
    CHECK(navigation.CustomLink(NavLinkId{id.value + 1}).IsNull());

    // 두 번 등록·link 아닌 객체·모르는 해제는 InvalidArgument다.
    CHECK(navigation.RegisterCustomLink(link).Error() == ErrorCode::InvalidArgument);
    CHECK(navigation.RegisterCustomLink(proxy).Error() == ErrorCode::InvalidArgument);
    CHECK(navigation.UnregisterCustomLink(proxy).Error() == ErrorCode::InvalidArgument);

    const NavPathResult found = SmartLinkFind(navigation, AgentY);
    REQUIRE(found.result == NavQueryResult::Success);
    REQUIRE(!found.partial);
    NavPathPoint linkPoint;
    REQUIRE(SmartLinkOffMeshPoint(found, linkPoint));
    CHECK(linkPoint.customLinkId == id);
    const NavPolyRef linkPoly = linkPoint.polyRef;
    const uint16 openFlags = navMesh.Areas().Flags(NavAreaDefault);
    CHECK(navMesh.PolyArea(linkPoly).Value() == NavAreaDefault);
    CHECK(navMesh.PolyFlags(linkPoly).Value() == openFlags);
    Array<uint8> openBytes(fixture.allocator);
    REQUIRE(navigation::AppendTileBytes(navMesh, openBytes).IsOk());

    SmartLinkWatchCount watched;
    SmartLinkWatchCount* const counter = &watched;
    const NavPathWatchId watch = navigation.WatchPath(
        found.path, NavPathWatchDelegate::CreateLambda([counter](NavPathWatchId, NavPathEvent event,
                                                                 const NavPathResult*) noexcept {
            counter->invalidated += event == NavPathEvent::Invalidated ? 1u : 0u;
        }));
    REQUIRE(watch != InvalidNavPathWatchId);
    REQUIRE(fixture.Tick());
    CHECK(watched.invalidated == 0u);

    // 끄면 다시 짓지 않고 칠한다(판이 오른다).
    const uint64 openVersion = navMesh.Version();
    SmartLinkSetEnabled(world, link, false);
    CHECK(navMesh.Version() > openVersion);
    CHECK(navMesh.PolyArea(linkPoly).Value() == NavAreaNull);
    CHECK(navMesh.PolyFlags(linkPoly).Value() == 0u);
    CHECK(navMesh.IsClosedLinkPoly(linkPoly));
    CHECK(navMesh.IsValidPolyRef(linkPoly));
    CHECK(!SmartLinkCrosses(navigation, AgentY));
    Array<uint8> closedBytes(fixture.allocator);
    REQUIRE(navigation::AppendTileBytes(navMesh, closedBytes).IsOk());
    CHECK(closedBytes.Size() == openBytes.Size());
    CHECK(closedBytes.Size() == openBytes.Size() &&
          memcmp(closedBytes.Data(), openBytes.Data(), openBytes.Size()) == 0);
    // ref는 그대로라도 닫힌 link를 지나는 관찰 경로는 죽는다(ND47).
    REQUIRE(fixture.Tick());
    CHECK(watched.invalidated == 1u);

    SmartLinkSetEnabled(world, link, true);
    CHECK(navMesh.PolyFlags(linkPoly).Value() == openFlags);
    CHECK(SmartLinkCrosses(navigation, AgentY));

    // 모르는 켠 area는 Warning 한 번 뒤 닫힌다. 비우면(Default) 다시 열린다.
    Result<Name> unknown = fixture.settings.names.TryIntern(StringView("NoSuchSmartLinkArea"));
    REQUIRE(unknown.IsOk());
    {
        LogCapture capture("is not in the area table; the link was closed");
        REQUIRE(capture.started);
        LogInstallScope installed(capture.logs);
        CHECK(world.With<NavLinkCustomComponent>(link, [&](NavLinkCustomComponent& value) noexcept {
            value.SetEnabledArea(unknown.Value());
        }));
        CHECK(capture.Warnings() == 1u);
    }

    CHECK(navMesh.PolyFlags(linkPoly).Value() == 0u);
    CHECK(!SmartLinkCrosses(navigation, AgentY));
    CHECK(world.With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { value.SetEnabledArea(Name()); }));
    CHECK(SmartLinkCrosses(navigation, AgentY));

    // 주인이 사라지면 표에서 빠지고(파괴를 처리하는 Tick 끝) 다음 Tick 처음에 link를
    // 닫는다(Static은 다시 짓지 않는다 — 칠하기는 모아서 한다, 개정 82).
    REQUIRE(world.DestroyActor(proxy));
    REQUIRE(fixture.Tick());
    CHECK(navigation.CustomLinkCount() == 0u);
    CHECK(navigation.CustomLink(id).IsNull());
    CHECK(navMesh.PolyFlags(linkPoly).Value() == openFlags);
    REQUIRE(fixture.Tick());
    CHECK(navMesh.IsValidPolyRef(linkPoly));
    CHECK(navMesh.PolyFlags(linkPoly).Value() == 0u);
    CHECK(!SmartLinkCrosses(navigation, AgentY));
    REQUIRE(world.Shutdown());
}

// 살아 있는 다른 객체가 쓰는 id로 등록하면 Warning 뒤 새 id를 받고(UpdateLinkId), 다시 지은 tile의
// 경로 점이 새 id다. 첫 link는 그대로다(6.11절 ND46).
TEST(NavCustomLink_IdCollision) {
    CrowdFixture fixture(SmartLinkModifiersOnlyLayer);
    REQUIRE(fixture.registered);
    SmartLinkTypeGuard guard(fixture);
    REQUIRE(guard.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    const ObjectHandle first = SmartLinkSpawn(fixture, AgentY, true);
    REQUIRE(!first.IsNull());
    REQUIRE(world.BeginPlay().IsOk());
    NavigationWorldSubsystem& navigation = *fixture.Navigation();
    const NavLinkId firstId = SmartLinkIdOf(world, first);
    REQUIRE(firstId.IsValid());

    auto actor = world.SpawnActor<CrowdTestActor>();
    REQUIRE(actor);
    ObjectHandle second;
    {
        LogCapture capture("is already used by");
        REQUIRE(capture.started);
        LogInstallScope installed(capture.logs);
        SmartLinkForcedId = firstId.value;
        auto added = world.AddComponent<SmartLinkCollidingComponent>(actor.Value());
        SmartLinkForcedId = 0;
        REQUIRE(added);
        second = added.Value();
        CHECK(capture.Warnings() == 1u);
    }

    auto updates = world.With<SmartLinkCollidingComponent>(
        second, [](SmartLinkCollidingComponent& value) noexcept { return value.updates; });
    REQUIRE(updates);
    CHECK(updates.Value() == 1u);
    const NavLinkId secondId = SmartLinkIdOf(world, second);
    CHECK(secondId.IsValid());
    CHECK(secondId != firstId);
    CHECK(navigation.CustomLink(firstId) == first);
    CHECK(navigation.CustomLink(secondId) == second);
    CHECK(navigation.CustomLinkCount() == 2u);

    // 둘째 link를 둘째 줄 틈에 걸치고 다시 짓기를 기다린다 — 경로 점이 새 id다.
    CHECK(world.With<NavLinkCustomComponent>(second, [](NavLinkCustomComponent& link) noexcept {
        link.SetLinkData(Vec3d(-SmartLinkX, SmartLinkSecondY, SmartLinkZ),
                         Vec3d(SmartLinkX, SmartLinkSecondY, SmartLinkZ),
                         NavLinkDirection::BothWays);
    }));
    REQUIRE(TickTimes(fixture, SmartLinkSettleTicks));
    const NavPathResult found = SmartLinkFind(navigation, SmartLinkSecondY);
    REQUIRE(found.result == NavQueryResult::Success);
    CHECK(!found.partial);
    NavPathPoint point;
    REQUIRE(SmartLinkOffMeshPoint(found, point));
    CHECK(point.customLinkId == secondId);
    REQUIRE(world.Shutdown());
}

// tile을 다시 지어 붙이면 칠하기가 다시 맞춘다: 모르는 area로 닫힌 link는 빌더가 기본 area로 지어도
// 붙인 뒤 닫힌다(6.11절 ND48 — 칠하기가 없으면 열린다).
TEST(NavCustomLink_TileAttachPaints) {
    CrowdFixture fixture(SmartLinkModifiersOnlyLayer);
    REQUIRE(fixture.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    const ObjectHandle link = SmartLinkSpawn(fixture, AgentY, true);
    REQUIRE(!link.IsNull());
    REQUIRE(world.BeginPlay().IsOk());
    NavigationWorldSubsystem& navigation = *fixture.Navigation();
    NavMesh& navMesh = navigation.AgentNavMesh(0);
    REQUIRE(SmartLinkCrosses(navigation, AgentY));

    Result<Name> unknown = fixture.settings.names.TryIntern(StringView("NoSuchSmartLinkArea"));
    REQUIRE(unknown.IsOk());
    CHECK(world.With<NavLinkCustomComponent>(link, [&](NavLinkCustomComponent& value) noexcept {
        value.SetEnabledArea(unknown.Value());
    }));
    CHECK(!SmartLinkCrosses(navigation, AgentY));

    // 같은 값으로 link 데이터를 다시 내 둘레 tile을 다시 짓는다(새 ref).
    const uint64 version = navMesh.Version();
    CHECK(world.With<NavLinkCustomComponent>(link, [](NavLinkCustomComponent& value) noexcept {
        value.SetLinkData(Vec3d(-SmartLinkX, AgentY, SmartLinkZ),
                          Vec3d(SmartLinkX, AgentY, SmartLinkZ), NavLinkDirection::BothWays);
    }));
    REQUIRE(TickTimes(fixture, SmartLinkSettleTicks));
    CHECK(navMesh.Version() > version);
    CHECK(!SmartLinkCrosses(navigation, AgentY));

    // 모르는 area를 거두면 다시 연다(칠하기 — 다시 짓지 않아도 된다).
    CHECK(world.With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { value.SetEnabledArea(Name()); }));
    CHECK(SmartLinkCrosses(navigation, AgentY));
    REQUIRE(world.Shutdown());
}

// 경로 점 link id: smart link를 지나는 경로의 off-mesh 점만 id를 갖고, 일반 link는 0이다.
// CustomLinkIdOf는 link 다각형에서 id, 지면 다각형에서 0이다(6.11절 ND50).
TEST(NavCustomLink_PathPointIds) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    const ObjectHandle link = SmartLinkSpawn(fixture, AgentY, true);
    REQUIRE(!link.IsNull());
    // 둘째 줄에는 일반 link다.
    auto plain = world.SpawnActor<NavLinkProxy>();
    REQUIRE(plain);
    auto plainRoot = world.With<NavLinkProxy>(
        plain.Value(), [](NavLinkProxy& value) noexcept { return value.LinkComponentHandle(); });
    REQUIRE(plainRoot);
    NavLink plainLink;
    plainLink.left = Vec3d(-SmartLinkX, SmartLinkSecondY, SmartLinkZ);
    plainLink.right = Vec3d(SmartLinkX, SmartLinkSecondY, SmartLinkZ);
    plainLink.maxFallDownLength = 0.0;
    const NavLink plainLinks[] = {plainLink};
    auto set =
        world.With<NavLinkComponent>(plainRoot.Value(), [&](NavLinkComponent& value) noexcept {
            return value.SetLinks(Span<const NavLink>(plainLinks)).IsOk();
        });
    REQUIRE(set && set.Value());
    REQUIRE(world.BeginPlay().IsOk());
    NavigationWorldSubsystem& navigation = *fixture.Navigation();
    NavMesh& navMesh = navigation.AgentNavMesh(0);
    const NavLinkId id = SmartLinkIdOf(world, link);
    REQUIRE(id.IsValid());

    const NavPathResult smart = SmartLinkFind(navigation, AgentY);
    REQUIRE(smart.result == NavQueryResult::Success);
    uint32 smartPoints = 0;
    NavPolyRef smartPoly = InvalidNavPolyRef;
    for (const NavPathPoint& point : smart.path.points) {
        const bool offMesh = (point.flags & NavPathPointOffMeshLink) != 0;
        CHECK(point.customLinkId == (offMesh ? id : NavLinkId{}));
        if (offMesh) {
            ++smartPoints;
            smartPoly = point.polyRef;
        }
    }

    CHECK(smartPoints == 1u);
    CHECK(navMesh.CustomLinkIdOf(smartPoly) == id);
    CHECK(navMesh.CustomLinkIdOf(smart.path.points[0].polyRef) == NavLinkId{});
    CHECK(navMesh.CustomLinkIdOf(InvalidNavPolyRef) == NavLinkId{});

    const NavPathResult ordinary = SmartLinkFind(navigation, SmartLinkSecondY);
    REQUIRE(ordinary.result == NavQueryResult::Success);
    NavPathPoint ordinaryPoint;
    REQUIRE(SmartLinkOffMeshPoint(ordinary, ordinaryPoint));
    CHECK(ordinaryPoint.customLinkId == NavLinkId{});
    CHECK(navMesh.CustomLinkIdOf(ordinaryPoint.polyRef) == NavLinkId{});
    REQUIRE(world.Shutdown());
}

// NavLinkCustomComponent 기본값(UE 생성자)·id(저장 id + Entity ID)·월드 끝점·obstacle 상자(Null
// area로 바닥을 막는다)(AiRuntime 10.4절).
TEST(NavLinkCustomComponent_Properties) {
    CrowdFixture fixture(SmartLinkModifiersOnlyLayer);
    REQUIRE(fixture.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    auto actor = world.SpawnActor<CrowdTestActor>();
    REQUIRE(actor);
    auto added = world.AddComponent<NavLinkCustomComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle link = added.Value();
    // 시험 Actor는 root가 없어 컴포넌트를 root로 두고 시험 줄로 옮긴다.
    CHECK(world.With<Actor>(
        actor.Value(), [link](Actor& value) noexcept { return value.SetRootComponent(link); }));
    CHECK(world.With<NavLinkCustomComponent>(link, [](NavLinkCustomComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, AgentY, 0.0));
    }));
    const Guid entity = world.GetEntityId(actor.Value());
    Result<Name> defaultName = fixture.settings.names.TryIntern(StringView(NavAreaDefaultName));
    Result<Name> nullName = fixture.settings.names.TryIntern(StringView(NavAreaNullName));
    REQUIRE(defaultName.IsOk() && nullName.IsOk());
    CHECK(world.With<NavLinkCustomComponent>(link, [&](NavLinkCustomComponent& value) noexcept {
        CHECK(value.IsEnabled());
        CHECK(value.AuxiliaryId() != Guid{});
        CHECK(value.NavLinkCustomId() == NavLinkId::Derive(value.AuxiliaryId(), entity));
        CHECK(value.NavigationLinkUserId() == value.NavLinkCustomId().value);
        CHECK(value.LinkAreaName() == defaultName.Value());
        CHECK(!value.HasMovingAgents());
        // 점은 컴포넌트 공간(70, 0, 0)·(−70, 0, 0)이다.
        CHECK(PlaneDistance(value.StartPoint(), Vec3d(NavLinkCustomComponent::DefaultLinkOffset,
                                                      AgentY, 0.0)) < SmartLinkPointTolerance);
        CHECK(PlaneDistance(value.EndPoint(), Vec3d(-NavLinkCustomComponent::DefaultLinkOffset,
                                                    AgentY, 0.0)) < SmartLinkPointTolerance);
        Box<double> box;
        Name area;
        CHECK(!value.NavigationLinkObstacle(box, area));
        Array<NavLink> links(fixture.allocator);
        CHECK(value.AppendNavigationLinks(links).IsOk());
        CHECK(links.Size() == 1u);
        if (links.Size() == 1u) {
            CHECK(links[0].maxFallDownLength == 0.0);
            CHECK(links[0].leftProjectHeight == 0.0);
            CHECK(links[0].direction == NavLinkDirection::BothWays);
            CHECK(links[0].supportedAgents == NavAllAgentsMask);
        }

        value.SetEnabled(false);
        CHECK(value.LinkAreaName() == nullName.Value());
        value.SetEnabled(true);
    }));
    REQUIRE(world.BeginPlay().IsOk());
    NavigationWorldSubsystem& navigation = *fixture.Navigation();
    CHECK(navigation.CustomLink(SmartLinkIdOf(world, link)) == link);
    const Vec3d covered = SmartLinkObstacleOffset;
    CHECK(navigation.ProjectPoint(covered).IsOk());

    // 오른쪽 바닥을 덮는 Null 상자를 켜면 그 자리가 구멍이다(컴포넌트 공간 offset — Actor y 줄).
    CHECK(world.With<NavLinkCustomComponent>(link, [](NavLinkCustomComponent& value) noexcept {
        value.AddNavigationObstacle(Name(), SmartLinkObstacleExtent,
                                    SmartLinkObstacleOffset - Vec3d(0.0, AgentY, 0.0));
    }));
    REQUIRE(TickTimes(fixture, SmartLinkSettleTicks));
    CHECK(!navigation.ProjectPoint(covered, Vec3d(10.0, 10.0, 50.0)).IsOk());
    CHECK(world.With<NavLinkCustomComponent>(
        link, [](NavLinkCustomComponent& value) noexcept { value.ClearNavigationObstacle(); }));
    REQUIRE(TickTimes(fixture, SmartLinkSettleTicks));
    CHECK(navigation.ProjectPoint(covered, Vec3d(10.0, 10.0, 50.0)).IsOk());
    REQUIRE(world.Shutdown());
}

// NavLinkProxy smart link: smartLinkIsRelevant 기본 거짓이라 등록은 되지만 navmesh에 없다.
// 관여를 켜면 다시 지은 navmesh를 건넌다. 켜기·끄기·움직이는 agent는 컴포넌트에 넘긴다(10.5절).
TEST(NavLinkProxy_SmartLink) {
    CrowdFixture fixture(SmartLinkModifiersOnlyLayer);
    REQUIRE(fixture.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    auto proxy = world.SpawnActor<NavLinkProxy>();
    REQUIRE(proxy);
    ObjectHandle root;
    ObjectHandle smart;
    (void)world.With<NavLinkProxy>(proxy.Value(), [&](NavLinkProxy& value) noexcept {
        root = value.LinkComponentHandle();
        smart = value.SmartLinkComponentHandle();
    });
    REQUIRE(!root.IsNull() && !smart.IsNull());
    CHECK(world.With<NavLinkComponent>(
        root, [](NavLinkComponent& value) noexcept { return value.SetLinks({}).IsOk(); }));
    CHECK(world.With<NavLinkCustomComponent>(smart, [](NavLinkCustomComponent& link) noexcept {
        CHECK(!link.CanEverAffectNavigation());
        link.SetLinkData(Vec3d(-SmartLinkX, AgentY, SmartLinkZ),
                         Vec3d(SmartLinkX, AgentY, SmartLinkZ), NavLinkDirection::BothWays);
    }));
    REQUIRE(world.BeginPlay().IsOk());
    NavigationWorldSubsystem& navigation = *fixture.Navigation();
    CHECK(navigation.CustomLinkCount() == 1u);
    CHECK(!SmartLinkCrosses(navigation, AgentY));

    CHECK(world.With<NavLinkCustomComponent>(
        smart, [](NavLinkCustomComponent& link) noexcept { link.SetNavigationRelevancy(true); }));
    REQUIRE(TickTimes(fixture, SmartLinkSettleTicks));
    CHECK(SmartLinkCrosses(navigation, AgentY));
    CHECK(world.With<NavLinkProxy>(proxy.Value(), [](NavLinkProxy& value) noexcept {
        CHECK(value.IsSmartLinkEnabled());
        CHECK(!value.HasMovingAgents());
        value.SetSmartLinkEnabled(false);
        CHECK(!value.IsSmartLinkEnabled());
    }));
    CHECK(!SmartLinkCrosses(navigation, AgentY));
    REQUIRE(world.Shutdown());
}

// crowd agent가 smart link에 닿으면 시작 알림이 한 번 오고(끝 점 = link 끝) 대기 상태로 서 있다가,
// OnAgentFinishedCustomLink 뒤 link를 지나 목표에 닿는다. 일반 link
// 장면(NavCrowdScene_LinkTraversal)은 알림이 없다(6.11절 ND50).
TEST(NavCrowd_CustomLink) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    const ObjectHandle link = SmartLinkSpawn(fixture, AgentY, true);
    REQUIRE(!link.IsNull());
    REQUIRE(world.BeginPlay().IsOk());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    const Vec3d start = At(-SmartLinkPathX);
    const Vec3d target = At(SmartLinkPathX);
    const Vec3d linkEnd = At(SmartLinkX);

    TestAgent agent(start);
    agent.moves = true;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(id != InvalidNavCrowdAgentId);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(id, target));
    for (uint32 i = 0; i < WalkTicks && agent.customLinkStarts == 0; ++i) {
        REQUIRE(fixture.Tick());
    }

    REQUIRE(agent.customLinkStarts == 1u);
    CHECK(agent.lastCustomLink == link);
    CHECK(PlaneDistance(agent.lastCustomLinkEnd, linkEnd) < SmartLinkPointTolerance);
    // 기다리는 동안 움직이지 않고 알림이 되풀이되지 않는다(dt > 0이면 t가 0에서 오른다 — 대기는
    // 애니메이션을 멈추지만 시작 Tick의 updateStepOffMeshVelocity가 t를 올린다).
    const Vec3d waiting = agent.location;
    REQUIRE(TickTimes(fixture, SmartLinkWaitTicks));
    CHECK(PlaneDistance(agent.location, waiting) < SmartLinkPointTolerance);
    CHECK(agent.customLinkStarts == 1u);

    CHECK(crowd->OnAgentFinishedCustomLink(id));
    CHECK(TickUntilArrived(fixture, agent, target));
    CHECK(agent.customLinkStarts == 1u);
    CHECK(!crowd->OnAgentFinishedCustomLink(InvalidNavCrowdAgentId));
    REQUIRE(crowd->UnregisterAgent(id));
    REQUIRE(world.Shutdown());
}

// crowd agent가 smart link를 맡지 않으면(알림만) 기다리지 않고 지나 목표에 닿는다(6.11.4절 58). 끈
// smart link는 닫혀 있어 알림 없이 건너지 못한다(6.11절 ND47).
TEST(NavCrowd_CustomLinkNotHandledAndClosed) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(SmartLinkScene(fixture));
    World& world = *fixture.world;
    const ObjectHandle link = SmartLinkSpawn(fixture, AgentY, true);
    REQUIRE(!link.IsNull());
    REQUIRE(world.BeginPlay().IsOk());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    const Vec3d start = At(-SmartLinkPathX);
    const Vec3d target = At(SmartLinkPathX);

    TestAgent passer(start);
    passer.moves = true;
    passer.handlesCustomLink = false;
    const NavCrowdAgentId passerId = crowd->RegisterAgent(passer);
    REQUIRE(passerId != InvalidNavCrowdAgentId);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(passerId, target));
    CHECK(TickUntilArrived(fixture, passer, target));
    CHECK(passer.customLinkStarts == 1u);
    REQUIRE(crowd->UnregisterAgent(passerId));

    SmartLinkSetEnabled(world, link, false);
    TestAgent blocked(start);
    blocked.moves = true;
    const NavCrowdAgentId blockedId = crowd->RegisterAgent(blocked);
    REQUIRE(blockedId != InvalidNavCrowdAgentId);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(blockedId, target));
    CHECK(!TickUntilArrived(fixture, blocked, target));
    CHECK(blocked.customLinkStarts == 0u);
    CHECK(blocked.location.x < 0.0);
    REQUIRE(crowd->UnregisterAgent(blockedId));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::nav_crowd_world_test_support
