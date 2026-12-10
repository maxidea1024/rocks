// World 내비게이션 시스템 시험이다(Docs/Design/Navigation 4.6절 NV2e·4.7절): BeginPlay 빌드와 질의,
// 경계 volume 없음, 형상 바뀜의 다음 Tick 재빌드, agent 둘의 다른 navmesh, agent 고르기 규칙(UE
// GetNavDataForProps), 설정 검사.
#include "NavTestGeometry.h"

#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::test::navigation_subsystem_tests_file {

using nav_test_geometry::PathQuery;

namespace {

constexpr double FloorHalfX = 450.0;      // cm(양쪽 바닥 반 길이)
constexpr double FloorHalfY = 500.0;      // cm
constexpr double FloorCenterX = 600.0;    // cm(바닥 사이 틈 300)
constexpr double SlabHalfZ = 10.0;        // cm(윗면 z = 0)
constexpr double BridgeHalfX = 200.0;     // cm
constexpr double NarrowBridge = 5.0;      // cm(반 폭 — 어떤 agent도 못 지난다)
constexpr double WideBridge = 150.0;      // cm(반 폭 — 기본 agent가 지난다)
constexpr double MiddleBridge = 100.0;    // cm(반 폭 — 작은 agent만 지난다)
constexpr double PathEndX = 800.0;        // cm
const Vec3d VolumeScale(15.0, 10.0, 3.0); // 기본 반 크기 100 → 1500 × 1000 × 300

// 작은·큰 agent 둘의 설정이다(이름 Small·Large).
constexpr const char* TwoAgentsLayer = R"({
  "Navigation": {
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Large", "agent": { "radius": 120, "height": 200 } }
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
    explicit SubsystemFixture(StringView layer = {}, WorldKind kind = WorldKind::Game) noexcept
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
                         context.RegisterSettings<NavigationSettings>().IsOk();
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
}

TEST(NavSubsystem_EditorWorldBuildsOnRequest) {
    SubsystemFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    REQUIRE(navigation != nullptr);
    REQUIRE(!fixture.AddFloors(WideBridge).IsNull());
    REQUIRE(fixture.AddVolume());
    CHECK(!navigation->AgentNavMesh(0).IsValid());
    REQUIRE(navigation->Rebuild());
    CHECK(Crosses(*navigation));
}

TEST(NavSubsystem_PreviewWorldHasNone) {
    SubsystemFixture fixture({}, WorldKind::Preview);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.Navigation() == nullptr);
    CHECK(fixture.world->GetNavigationSystem() == nullptr);
}

TEST(NavSubsystem_GeometryChangeRebuildsOnTick) {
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
    CHECK(!Crosses(*navigation));

    // 다리를 넓히면 통지가 오고 다음 Tick에 다시 짓는다(그 전에는 옛 navmesh).
    REQUIRE(world.With<BoxComponent>(bridge, [](BoxComponent& box) noexcept {
        return box.SetBoxExtent(Vec3d(BridgeHalfX, WideBridge, SlabHalfZ)).IsOk();
    }));
    CHECK(!Crosses(*navigation));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(Crosses(*navigation));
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

    // 이름으로 고르면 크기를 보지 않는다.
    auto large = fixture.settings.names.TryIntern("Large");
    REQUIRE(large);
    NavAgentProperties named = Sized(10.0f, 90.0f);
    named.preferredAgent = large.Value();
    CHECK(navigation->SelectAgent(named) == 1u);
    CHECK(!Crosses(*navigation, named));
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
    const bool both[] = {true, true};
    const bool smallOnly[] = {true, false};

    // agent 하나 이하면 항상 0이다.
    const NavAgentConfig single[] = {Agent(names.small, 20.0f, 100.0f)};
    CHECK(SelectNavAgent(Span<const NavAgentConfig>(single), Span<const bool>(both, 1),
                         Sized(500.0f, 500.0f), false) == 0u);

    const NavAgentConfig agents[] = {Agent(names.small, 20.0f, 100.0f),
                                     Agent(names.large, 120.0f, 200.0f)};
    const Span<const NavAgentConfig> view(agents);

    // 크기: 초과분 0이 먼저, 다음 양수 가장 작은 것(반경 먼저).
    CHECK(SelectNavAgent(view, both, Sized(20.0f, 100.0f), false) == 0u);
    CHECK(SelectNavAgent(view, both, Sized(10.0f, 90.0f), false) == 0u);
    CHECK(SelectNavAgent(view, both, Sized(30.0f, 90.0f), false) == 1u);
    CHECK(SelectNavAgent(view, both, Sized(120.0f, 300.0f), false) == 1u);
    // 높이 검사를 건너뛰면 반경만 본다.
    CHECK(SelectNavAgent(view, both, Sized(10.0f, 300.0f), true) == 0u);
    // 모르는 크기(−1)는 Warning 뒤 가장 작은 agent다.
    CHECK(SelectNavAgent(view, both, NavAgentProperties{}, false) == 0u);
    // 맞는 것이 navmesh 없음이면 다른 후보이거나 0이다.
    CHECK(SelectNavAgent(view, smallOnly, Sized(100.0f, 150.0f), false) == 0u);

    // 이름: 맞으면 그것, navmesh가 없으면 0, 모르는 이름은 크기로 고른다.
    NavAgentProperties named = Sized(10.0f, 90.0f);
    named.preferredAgent = names.large;
    CHECK(SelectNavAgent(view, both, named, false) == 1u);
    CHECK(SelectNavAgent(view, smallOnly, named, false) == 0u);
    NavAgentProperties unknown = Sized(100.0f, 150.0f);
    unknown.preferredAgent = names.other;
    CHECK(SelectNavAgent(view, both, unknown, false) == 1u);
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
}

} // namespace rocks::test::navigation_subsystem_tests_file
