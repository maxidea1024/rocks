// World 내비게이션 접점 시험이다(Docs/Design/Navigation 4.6절 NV2a·4.7절): SetNavigationSystem 상태
// 규칙, Primitive 내비 관여 기본값·판정, Primitive 바뀜 통지(2.5절 NV4a1).
#include <Base/Compiler.h>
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
#include <World/ScopedMovementUpdate.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

namespace rocks::test::world_navigation_tests_file {

namespace {

class NavEmptyActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavEmptyActor, Actor, 0x6e61766163746f72ull, 0x31c7a0d94be25f13ull)

public:
    explicit NavEmptyActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 질의는 쓰지 않고 Primitive 바뀜 통지만 종류별로 센다. trackOnRegister면 Registered에 표지를
// 켠다.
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

    Result<NavLocation> RandomPointInNavigableRadius(const Vec3d&, double, RandomStream&,
                                                     const NavAgentProperties&,
                                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotReady);
    }

    Result<Vec3d> PolyCenter(uint32, NavPolyRef) noexcept override {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    bool LinkEndPoints(uint32, NavPolyRef, Vec3d&, Vec3d&) noexcept override {
        return false;
    }

    Result<Vec3d> ClosestPointOnPoly(uint32, NavPolyRef, const Vec3d&) noexcept override {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    NavPathWatchId WatchPath(const NavPath&, NavPathWatchDelegate,
                             const NavPathQuery*) noexcept override {
        return InvalidNavPathWatchId;
    }

    bool UnwatchPath(NavPathWatchId) noexcept override {
        return false;
    }

    bool SetWatchedPathStart(NavPathWatchId, const Vec3d&) noexcept override {
        return false;
    }

    bool SetWatchedPathEnd(NavPathWatchId, const Vec3d&) noexcept override {
        return false;
    }

    Result<double> HeuristicScale(const NavAgentProperties&,
                                  const NavQueryFilter*) noexcept override {
        return Result<double>::Failure(ErrorCode::NotReady);
    }

    NavPathRequestId FindPathAsync(const NavPathQuery&, NavPathRequestDelegate,
                                   const NavAgentProperties&) noexcept override {
        return InvalidNavPathRequestId;
    }

    bool AbortFindPathAsync(NavPathRequestId) noexcept override {
        return false;
    }

    void OnNavigationElementChanged(PrimitiveComponent& primitive,
                                    NavElementChange change) noexcept override {
        ++counts[static_cast<uint32>(change)];
        if (change == NavElementChange::Registered && trackOnRegister) {
            primitive.SetNavigationTrackTag(1);
        }

        if (change == NavElementChange::Unregistered) {
            trackedAtUnregister = primitive.IsNavigationTracked();
        }
    }

    uint32 Count(NavElementChange change) const noexcept {
        return counts[static_cast<uint32>(change)];
    }

    static constexpr uint32 ChangeKindCount = 4;
    uint32 counts[ChangeKindCount] = {};
    bool trackOnRegister = false;
    bool trackedAtUnregister = false;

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

TEST(WorldNavigation_GeometryExportRelevance) {
    SystemAllocator navigationAllocator;
    CountingNavigation navigation(navigationAllocator);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SetNavigationSystem(&navigation));
    const ObjectHandle box = fixture.AddBox();
    REQUIRE(!box.IsNull());

    struct Case {
        NavigationGeometryExport value;
        bool colliding;
        bool relevant;
    };
    const Case cases[] = {
        {NavigationGeometryExport::WhenCollidable, true, true},
        {NavigationGeometryExport::WhenCollidable, false, false},
        {NavigationGeometryExport::Always, true, true},
        {NavigationGeometryExport::Always, false, true},
        {NavigationGeometryExport::Never, true, false},
        {NavigationGeometryExport::Never, false, false},
    };
    for (const Case& entry : cases) {
        CHECK(fixture.WithBox(box, [&](BoxComponent& value) noexcept {
            const CollisionEnabled enabled =
                entry.colliding ? CollisionEnabled::QueryAndPhysics : CollisionEnabled::NoCollision;
            if (!value.SetCollisionEnabled(enabled) ||
                !value.SetNavigationGeometryExport(entry.value)) {
                return false;
            }

            const bool matches = value.NavigationGeometryExport() == entry.value &&
                                 value.IsNavigationRelevant() == entry.relevant;
            // 영향을 끄면 어느 값이든 관여가 아니다.
            value.SetCanEverAffectNavigation(false);
            const bool off = !value.IsNavigationRelevant();
            value.SetCanEverAffectNavigation(true);
            return matches && off;
        }));
    }

    // Never는 형상만 막는다. 동적 장애물은 area를 낸다.
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        value.SetDynamicObstacle(true);
        const bool obstacle = value.IsNavigationRelevant();
        value.SetDynamicObstacle(false);
        return obstacle && !value.IsNavigationRelevant();
    }));

    // 바꿀 때만 한 번 알린다. 범위 밖 값은 거부하고 그대로 둔다.
    const auto changes = [&]() noexcept { return navigation.Count(NavElementChange::DataChanged); };
    const auto before = changes();
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        return value.SetNavigationGeometryExport(NavigationGeometryExport::Always).IsOk() &&
               value.SetNavigationGeometryExport(NavigationGeometryExport::Always).IsOk();
    }));
    CHECK(changes() == before + 1u);
    CHECK(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        const Result<void> set =
            value.SetNavigationGeometryExport(static_cast<NavigationGeometryExport>(3));
        return !set && set.Error() == ErrorCode::InvalidArgument &&
               value.NavigationGeometryExport() == NavigationGeometryExport::Always;
    }));
    CHECK(changes() == before + 1u);
}

TEST(WorldNavigation_ElementChangeNotifies) {
    SystemAllocator navigationAllocator;
    CountingNavigation navigation(navigationAllocator);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SetNavigationSystem(&navigation));

    // 관여 여부와 관계없이 등록을 알린다. 따라가지 않으면 이동은 알리지 않는다.
    const ObjectHandle quiet = fixture.AddBox();
    REQUIRE(!quiet.IsNull());
    CHECK(navigation.Count(NavElementChange::Registered) == 1u);
    REQUIRE(fixture.WithBox(quiet, [](BoxComponent& value) noexcept {
        return !value.IsNavigationTracked() && value.SetRelativeLocation({10, 0, 0}).IsOk();
    }));
    CHECK(navigation.Count(NavElementChange::Moved) == 0u);

    // 따라가면 이동마다 알린다.
    navigation.trackOnRegister = true;
    const ObjectHandle box = fixture.AddBox();
    REQUIRE(!box.IsNull());
    CHECK(navigation.Count(NavElementChange::Registered) == 2u);
    REQUIRE(fixture.WithBox(box, [](BoxComponent& value) noexcept {
        return value.IsNavigationTracked() && value.SetRelativeLocation({0, 50, 0}).IsOk();
    }));
    CHECK(navigation.Count(NavElementChange::Moved) == 1u);

    // 관여가 아니어도 형상 크기 바뀜을 알린다. 같은 값은 바뀜이 아니다.
    REQUIRE(fixture.WithBox(quiet, [](BoxComponent& value) noexcept {
        return value.SetBoxExtent({40, 40, 40}).IsOk() && value.SetBoxExtent({40, 40, 40}).IsOk();
    }));
    CHECK(navigation.Count(NavElementChange::DataChanged) == 1u);

    // 충돌 설정은 바꿀 때마다 알린다(응답 둘 — 2).
    REQUIRE(fixture.WithBox(quiet, [](BoxComponent& value) noexcept {
        return SetWalkerResponse(value, CollisionResponse::Overlap);
    }));
    CHECK(navigation.Count(NavElementChange::DataChanged) == 3u);
    REQUIRE(fixture.WithBox(quiet, [](BoxComponent& value) noexcept {
        return value.SetCollisionEnabled(CollisionEnabled::QueryOnly).IsOk() &&
               value.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk();
    }));
    CHECK(navigation.Count(NavElementChange::DataChanged) == 5u);

    // canEverAffectNavigation·동적 장애물·장애물 area는 값이 바뀔 때만 알린다.
    REQUIRE(fixture.WithBox(quiet, [](BoxComponent& value) noexcept {
        value.SetCanEverAffectNavigation(true);
        value.SetCanEverAffectNavigation(false);
        value.SetDynamicObstacle(false);
        value.SetDynamicObstacle(true);
        value.SetDynamicObstacleArea(Name());
        return true;
    }));
    CHECK(navigation.Count(NavElementChange::DataChanged) == 7u);
    CHECK(navigation.Count(NavElementChange::Moved) == 1u);

    // 등록을 풀면(파괴는 프레임 끝) 알리고 표지를 끈다(받을 때는 아직 켜져 있다).
    REQUIRE(world.DestroyComponent(box));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(navigation.Count(NavElementChange::Unregistered) == 1u);
    CHECK(navigation.trackedAtUnregister);

    // 부착 자식도 부모 이동 때 각자 Moved를 받는다(둘 다 따라가는 중).
    auto owner = world.SpawnActor<NavEmptyActor>();
    REQUIRE(owner);
    auto parent = world.AddComponent<BoxComponent>(owner.Value());
    auto child = world.AddComponent<BoxComponent>(owner.Value());
    REQUIRE(parent);
    REQUIRE(child);
    const ObjectHandle parentHandle = parent.Value();
    REQUIRE(fixture.WithBox(child.Value(), [&](BoxComponent& value) noexcept {
        return value.AttachTo(parentHandle).IsOk();
    }));
    const uint32 movedBefore = navigation.Count(NavElementChange::Moved);
    REQUIRE(fixture.WithBox(parentHandle, [](BoxComponent& value) noexcept {
        return value.SetRelativeLocation({0, 0, 30}).IsOk();
    }));
    CHECK(navigation.Count(NavElementChange::Moved) == movedBefore + 2u);

    // navigation system이 없으면 아무것도 보내지 않는다.
    const uint32 dataBefore = navigation.Count(NavElementChange::DataChanged);
    REQUIRE(world.SetNavigationSystem(nullptr));
    REQUIRE(fixture.WithBox(quiet, [](BoxComponent& value) noexcept {
        return value.SetBoxExtent({20, 20, 20}).IsOk();
    }));
    CHECK(navigation.Count(NavElementChange::DataChanged) == dataBefore);
}

// 묶은 이동 갱신 범위(Docs/Design/PhysicsModule 11.3.8절 8): 범위 안 이동의 Moved 통지는 끝에서
// 한 번이다(부착 자식도 한 번). 갔다가 제자리로 온 범위와 되돌린 범위는 알리지 않는다.
TEST(WorldNavigation_ScopedMovementNotifiesOnce) {
    constexpr double Step = 10.0;
    SystemAllocator navigationAllocator;
    CountingNavigation navigation(navigationAllocator);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.SetNavigationSystem(&navigation));
    navigation.trackOnRegister = true;
    auto owner = world.SpawnActor<NavEmptyActor>();
    REQUIRE(owner);
    auto parent = world.AddComponent<BoxComponent>(owner.Value());
    auto child = world.AddComponent<BoxComponent>(owner.Value());
    REQUIRE(parent);
    REQUIRE(child);
    const ObjectHandle parentHandle = parent.Value();
    REQUIRE(fixture.WithBox(child.Value(), [&](BoxComponent& value) noexcept {
        return value.AttachTo(parentHandle).IsOk();
    }));
    auto moveBy = [&](double x) noexcept {
        return fixture.WithBox(parentHandle, [x](BoxComponent& value) noexcept {
            return value.SetRelativeLocation(value.RelativeLocation() + Vec3d(x, 0.0, 0.0)).IsOk();
        });
    };

    const uint32 before = navigation.Count(NavElementChange::Moved);
    {
        const ScopedMovementUpdate scope(world, parentHandle);
        REQUIRE(moveBy(Step));
        REQUIRE(moveBy(Step));
        REQUIRE(moveBy(Step));
        CHECK(navigation.Count(NavElementChange::Moved) == before);
    }

    CHECK(navigation.Count(NavElementChange::Moved) == before + 2u);

    {
        const ScopedMovementUpdate scope(world, parentHandle);
        REQUIRE(moveBy(Step));
        REQUIRE(moveBy(-Step));
    }

    {
        ScopedMovementUpdate scope(world, parentHandle);
        REQUIRE(moveBy(Step));
        scope.RevertMove();
    }

    CHECK(navigation.Count(NavElementChange::Moved) == before + 2u);
}

#if ROCKS_WITH_EDITOR_DATA
// 편집은 내비게이션 값과 body를 바꾼 뒤 미룬 효과로 한 번 알린다. 실행 중 API는 바로 알리고 효과를
// 남기지 않는다.
TEST(WorldNavigation_EditsNotifyAfterTheBatch) {
    SystemAllocator navigationAllocator;
    CountingNavigation navigation(navigationAllocator);
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize() && world.SetNavigationSystem(&navigation));
    const ObjectHandle box = fixture.AddBox();
    REQUIRE(!box.IsNull());
    component_edit_test_support::ComponentEditTarget target{
        &world, &fixture.types, &fixture.allocator, box, GeneratedType<BoxComponent>::Id()};
    const auto total = [&]() noexcept {
        uint32 sum = 0;
        for (const uint32 count : navigation.counts) {
            sum += count;
        }

        return sum;
    };
    const bool affects = fixture.WithBox(
        box, [](BoxComponent& value) noexcept { return value.CanEverAffectNavigation(); });
    uint32 before = total();
    REQUIRE(target.Edit("canEverAffectNavigation", !affects));
    CHECK(total() == before);
    world.FlushDeferredEditEffects();
    CHECK(total() == before + 1);

    before = total();
    REQUIRE(target.Edit("canEverAffectNavigation", affects));
    REQUIRE(target.Edit("boxExtent.x", 77.0));
    world.FlushDeferredEditEffects();
    CHECK(total() == before + 1);

    before = total();
    fixture.WithBox(box, [&](BoxComponent& value) noexcept {
        value.SetCanEverAffectNavigation(!affects);
        return true;
    });
    const uint32 direct = total();
    CHECK(direct == before + 1);
    world.FlushDeferredEditEffects();
    CHECK(total() == direct);
}
#endif

} // namespace rocks::test::world_navigation_tests_file
