// World 내비게이션 접점 시험이다(Docs/Design/Navigation 4.6절 NV2a·4.7절): SetNavigationSystem 상태
// 규칙, Primitive 내비 관여 기본값·판정, 형상 바뀜 통지.
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::test::world_navigation_tests_file {

namespace {

class NavEmptyActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavEmptyActor, Actor, 0x6e61766163746f72ull, 0x31c7a0d94be25f13ull)

public:
    explicit NavEmptyActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 질의는 쓰지 않고 형상 바뀜 통지만 센다.
class CountingNavigation final : public NavigationSystem {
public:
    explicit CountingNavigation(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    NavPathResult FindPath(const NavPathQuery&, const NavAgentProperties&) noexcept override {
        return NavPathResult(allocator_);
    }

    Result<NavLocation> ProjectPoint(const Vec3d&, const Optional<Vec3d>&,
                                     const NavAgentProperties&,
                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotReady);
    }

    NavRaycastResult Raycast(const Vec3d&, const Vec3d&, const NavAgentProperties&,
                             const NavQueryFilter*) noexcept override {
        return {};
    }

    Result<NavLocation> RandomReachablePointInRadius(const Vec3d&, double, RandomStream&,
                                                     const NavAgentProperties&,
                                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotReady);
    }

    void OnNavigationGeometryChanged(PrimitiveComponent&) noexcept override {
        ++changes;
    }

    uint32 changes = 0;

private:
    Allocator& allocator_;
};

struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator) {
        if (RegisterWorldTypes(modules).IsOk()) {
            auto token = RegisterNativeClass<NavEmptyActor>(types);
            registered = token.IsOk();
            if (token) {
                actorToken = token.Value();
            }
        }

        WorldDesc desc;
        desc.name = "Navigation";
        desc.context = {0x4e415649ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 빈 Actor에 상자 하나를 붙인다.
    ObjectHandle AddBox() noexcept {
        auto actor = world->SpawnActor<NavEmptyActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<BoxComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Body>
    auto WithBox(ObjectHandle box, Body&& body) noexcept {
        return world->With<BoxComponent>(box, body).Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    UniquePtr<World> world;
};

// Pawn·Vehicle 응답을 정한다(시험 World에는 profile 표가 없어 기본이 모든 채널 Block이다).
bool SetWalkerResponse(BoxComponent& box, CollisionResponse response) noexcept {
    return box.SetCollisionResponseToChannel(CollisionChannel::Pawn, response).IsOk() &&
           box.SetCollisionResponseToChannel(CollisionChannel::Vehicle, response).IsOk();
}

} // namespace

TEST(WorldNavigation_SetNavigationSystemRules) {
    SystemAllocator navigationAllocator;
    CountingNavigation first(navigationAllocator);
    CountingNavigation second(navigationAllocator);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;

    // Created 상태는 거부한다.
    Result<void> early = world.SetNavigationSystem(&first);
    CHECK(!early && early.Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Initialize());
    CHECK(world.GetNavigationSystem() == nullptr);
    REQUIRE(world.SetNavigationSystem(&first));
    CHECK(world.GetNavigationSystem() == &first);
    CHECK(static_cast<bool>(world.SetNavigationSystem(&first)));
    Result<void> other = world.SetNavigationSystem(&second);
    CHECK(!other && other.Error() == ErrorCode::AlreadyExists);
    REQUIRE(world.SetNavigationSystem(nullptr));
    REQUIRE(world.SetNavigationSystem(&second));

    // 게임 진행 중에는 바꾸지 않는다.
    REQUIRE(world.BeginPlay());
    Result<void> playing = world.SetNavigationSystem(nullptr);
    CHECK(!playing && playing.Error() == ErrorCode::InvalidArgument);
    CHECK(world.GetNavigationSystem() == &second);
}

TEST(WorldNavigation_PrimitiveRelevance) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle box = fixture.AddBox();
    REQUIRE(!box.IsNull());

    // Shape 기본은 관여할 수 있다. Pawn·Vehicle이 Block이 아니면 관여가 아니다.
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        return value.CanEverAffectNavigation() && value.IsNavigationRelevant() &&
               SetWalkerResponse(value, CollisionResponse::Overlap) &&
               !value.IsNavigationRelevant();
    }));

    // 질의 충돌 + Pawn Block이면 관여다. Vehicle Block도 같다.
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        return value.SetCollisionEnabled(CollisionEnabled::QueryOnly).IsOk() &&
               value.SetCollisionResponseToChannel(CollisionChannel::Pawn, CollisionResponse::Block)
                   .IsOk() &&
               value.IsNavigationRelevant();
    }));
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        return value
                   .SetCollisionResponseToChannel(CollisionChannel::Pawn, CollisionResponse::Ignore)
                   .IsOk() &&
               value
                   .SetCollisionResponseToChannel(CollisionChannel::Vehicle,
                                                  CollisionResponse::Block)
                   .IsOk() &&
               value.IsNavigationRelevant();
    }));

    // 질의 충돌이 없으면 관여가 아니다. 동적 장애물은 충돌과 관계없이 관여다.
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        if (!value.SetCollisionEnabled(CollisionEnabled::PhysicsOnly).IsOk() ||
            value.IsNavigationRelevant()) {
            return false;
        }

        value.SetDynamicObstacle(true);
        return value.IsNavigationRelevant();
    }));

    // canEverAffectNavigation이 거짓이면 무엇이든 관여가 아니다.
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        value.SetCanEverAffectNavigation(false);
        return !value.IsNavigationRelevant();
    }));
}

TEST(WorldNavigation_GeometryChangeNotifies) {
    SystemAllocator navigationAllocator;
    CountingNavigation navigation(navigationAllocator);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SetNavigationSystem(&navigation));
    const ObjectHandle box = fixture.AddBox();
    REQUIRE(!box.IsNull());

    // 관여가 아니면 알리지 않는다.
    REQUIRE(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        return SetWalkerResponse(value, CollisionResponse::Overlap) &&
               value.SetBoxExtent({40, 40, 40}).IsOk();
    }));
    CHECK(navigation.changes == 0u);

    // 관여면 형상 크기 바뀜을 알린다. 같은 값은 바뀜이 아니다.
    REQUIRE(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        return value.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
               value.SetCollisionResponseToChannel(CollisionChannel::Pawn, CollisionResponse::Block)
                   .IsOk() &&
               value.SetBoxExtent({60, 60, 40}).IsOk() && value.SetBoxExtent({60, 60, 40}).IsOk();
    }));
    CHECK(navigation.changes == 1u);
    REQUIRE(world.SetNavigationSystem(nullptr));
}

} // namespace rocks::test::world_navigation_tests_file
