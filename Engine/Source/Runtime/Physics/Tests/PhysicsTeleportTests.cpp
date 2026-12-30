// 순간 이동 시험이다(Docs/Design/PhysicsModule 5.6절): 빈자리에 그대로 놓기, 벽·바닥에서 빠져나갈
// 자리 찾기, 게임 중과 시작 전의 차이, 이동 컴포넌트가 있을 때 보는 컴포넌트, 함께 옮겨지는 Actor,
// 옮기지 않는 조회와 오류. World·컴포넌트 공개 API만 쓴다.
#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/Physics/Encroachment.h>

using namespace rocks;
namespace physics_teleport_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 10.0;
constexpr double WallHalf = 50.0;
constexpr double WallX = 200.0;
// 벽 앞면의 x다.
constexpr double WallFace = WallX - WallHalf;
constexpr double Tall = 500.0;
constexpr double SpotTolerance = 0.5; // cm

struct TeleportWorld {
    explicit TeleportWorld(bool playing = true) noexcept {
        started = fixture.registered && fixture.world && fixture.world->Initialize() &&
                  (!playing || fixture.world->BeginPlay());
    }

    World& Get() noexcept {
        return *fixture.world;
    }

    ObjectHandle Box(const Vec3d& location, const Vec3d& halfExtent,
                     ComponentMobility mobility = ComponentMobility::Movable) noexcept {
        const ObjectHandle box = fixture.SpawnShape<BoxComponent>([&](BoxComponent& made) noexcept {
            made.SetMobility(mobility);
            (void)made.SetBoxExtent(halfExtent);
            (void)made.SetRelativeLocation(location);
            (void)made.SetCollisionResponseToAllChannels(CollisionResponse::Block);
        });
        MakeRoot(box);
        return box;
    }

    // component를 그 Actor의 루트로 삼는다. TeleportTo는 루트를 옮긴다.
    void MakeRoot(ObjectHandle component) noexcept {
        CHECK(Get().With<Actor>(OwnerOf(component), [&](Actor& actor) noexcept {
            return actor.SetRootComponent(component);
        }));
    }

    // x가 WallFace인 앞면을 가진 높은 벽이다.
    ObjectHandle Wall() noexcept {
        return Box(Vec3d(WallX, 0.0, 0.0), Vec3d(WallHalf, Tall, Tall), ComponentMobility::Static);
    }

    // 원점의 움직이는 상자다.
    ObjectHandle Crate() noexcept {
        return Box(Vec3d(), Vec3d(BoxHalf, BoxHalf, BoxHalf));
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        const auto owner = Get().With<Component>(
            component, [](const Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    Result<bool> Teleport(ObjectHandle component, const Vec3d& location,
                          const Quatd& rotation = Quatd::Identity()) noexcept {
        return Get().With<Actor>(OwnerOf(component), [&](Actor& actor) noexcept {
            return actor.TeleportTo(location, rotation);
        });
    }

    bool IsAt(ObjectHandle component, const Vec3d& expected,
              double tolerance = PositionTolerance) noexcept {
        const Vec3d location = fixture.ComponentPose(component).translation;
        return Near(location.x, expected.x, tolerance) && Near(location.y, expected.y, tolerance) &&
               Near(location.z, expected.z, tolerance);
    }

    BodyWorldFixture fixture;
    bool started = false;
};

} // namespace

TEST(PhysicsTeleport_KeepsAFreeSpot) {
    TeleportWorld world;
    REQUIRE(world.started);
    (void)world.Wall();
    const ObjectHandle crate = world.Crate();
    const Quatd half = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    const Vec3d spot(0.0, 100.0, 30.0);
    const auto moved = world.Teleport(crate, spot, half);
    REQUIRE(moved);
    CHECK(moved.Value() && world.IsAt(crate, spot));
    CHECK(math::Abs(math::Abs(world.fixture.ComponentPose(crate).rotation.z) - half.z) <
          PositionTolerance);
    // body도 바로 옮겨졌다.
    CHECK(Near(world.fixture.Kinematics(crate).location.y, spot.y, PositionTolerance));
    // 벽에 딱 붙은 자리는 막힌 것이 아니다.
    const Vec3d touching(WallFace - BoxHalf, 0.0, 0.0);
    const auto beside = world.Teleport(crate, touching);
    CHECK(beside && beside.Value() && world.IsAt(crate, touching));
}

// 이미 있는 자리에 놓은 것도 놓은 것이다.
TEST(PhysicsTeleport_SucceedsWhereItAlreadyIs) {
    TeleportWorld world;
    REQUIRE(world.started);
    const ObjectHandle crate = world.Crate();
    for (const double off : {0.0, 1.0e-9, 1.0e-5}) {
        const auto moved = world.Teleport(crate, Vec3d(off, 0.0, 0.0));
        CHECK(moved && moved.Value());
    }
}

// 루트가 형상이 아니어도 아래에 붙은 body가 끌려오지 않고 바로 옮겨진다.
TEST(PhysicsTeleport_CarriesBodiesUnderAPlainRoot) {
    TeleportWorld world;
    REQUIRE(world.started);
    const auto actor = world.Get().SpawnActor<PhysicsTestActor>();
    REQUIRE(actor);
    const auto root = world.Get().AddComponent<SceneComponent>(actor.Value());
    const auto box = world.Get().AddComponent<BoxComponent>(actor.Value());
    REQUIRE(root && box);
    REQUIRE(world.Get().With<BoxComponent>(
        box.Value(), [&](BoxComponent& value) noexcept { return value.AttachTo(root.Value()); }));
    world.MakeRoot(root.Value());
    const Vec3d spot(0.0, 100.0, 30.0);
    const auto moved = world.Teleport(root.Value(), spot);
    REQUIRE(moved);
    CHECK(moved.Value() && world.IsAt(box.Value(), spot));
    CHECK(Near(world.fixture.Kinematics(box.Value()).location.y, spot.y, PositionTolerance));
}

TEST(PhysicsTeleport_StepsOutOfAWall) {
    TeleportWorld world;
    REQUIRE(world.started);
    (void)world.Wall();
    const ObjectHandle crate = world.Crate();
    // 앞면보다 5 cm 안쪽이다.
    const Vec3d inside(WallFace - BoxHalf + 5.0, 20.0, 0.0);
    Vec3d adjustment;
    const auto blocked = EncroachesBlockingGeometry(world.Get(), world.OwnerOf(crate), inside,
                                                    Quatd::Identity(), &adjustment);
    CHECK(blocked && blocked.Value());
    CHECK(Near(adjustment.x, -5.0, SpotTolerance) && Near(adjustment.y, 0.0, SpotTolerance));
    const auto quick =
        EncroachesBlockingGeometry(world.Get(), world.OwnerOf(crate), inside, Quatd::Identity());
    CHECK(quick && quick.Value());
    // 물어본 것으로는 옮기지 않는다.
    CHECK(world.IsAt(crate, Vec3d()));
    const auto moved = world.Teleport(crate, inside);
    CHECK(moved && moved.Value());
    CHECK(world.IsAt(crate, Vec3d(WallFace - BoxHalf, 20.0, 0.0), SpotTolerance));
}

// 방향을 셀 수 있어도 그리로 나간 자리가 또 막혔으면 옮기지 않는다.
TEST(PhysicsTeleport_StaysWhenThereIsNoRoom) {
    TeleportWorld world;
    REQUIRE(world.started);
    (void)world.Wall();
    // 상자보다 좁은 틈을 남긴 맞은편 벽이다.
    (void)world.Box(Vec3d(WallFace - BoxHalf - WallHalf, 0.0, 0.0), Vec3d(WallHalf, Tall, Tall),
                    ComponentMobility::Static);
    const Vec3d start(0.0, 0.0, 2.0 * Tall);
    const ObjectHandle crate = world.Box(start, Vec3d(BoxHalf, BoxHalf, BoxHalf));
    // 뒤의 벽에 더 깊이 들어가 앞으로 밀리지만, 밀린 자리도 틈이라 막혔다.
    const Vec3d gap(WallFace - 0.7 * BoxHalf, 0.0, 0.0);
    const auto moved = world.Teleport(crate, gap);
    REQUIRE(moved);
    CHECK(!moved.Value() && world.IsAt(crate, start));
    const auto spot = FindTeleportSpot(world.Get(), world.OwnerOf(crate), gap, Quatd::Identity());
    CHECK(spot && !spot.Value().HasValue());
}

// 시작하기 전에는 센 방향이 막혔을 때 다른 방향도 본다. 게임 중에는 보지 않는다.
TEST(PhysicsTeleport_TriesOtherSidesOnlyBeforePlay) {
    for (const bool playing : {false, true}) {
        TeleportWorld world(playing);
        REQUIRE(world.started);
        // 가는 기둥 옆에 큰 벽이 있다. 기둥에서 나가는 가까운 쪽은 벽이 막는다.
        constexpr double PillarHalf = 4.0;
        constexpr double Room = 5.0;
        (void)world.Box(Vec3d(), Vec3d(PillarHalf, PillarHalf, Tall), ComponentMobility::Static);
        (void)world.Box(Vec3d(-PillarHalf - 2.0 * BoxHalf + Room - WallHalf, 0.0, 0.0),
                        Vec3d(WallHalf, Tall, Tall), ComponentMobility::Static);
        const ObjectHandle crate =
            world.Box(Vec3d(0.0, 0.0, 2.0 * Tall), Vec3d(BoxHalf, BoxHalf, BoxHalf));
        if (playing) {
            // 다음 프레임에 시작한다.
            world.fixture.Step(1);
        }

        // 기둥의 -x 쪽으로 아주 조금 치우쳤고 벽에는 닿지 않는다. 치우친 만큼은 EncroachEpsilon보다
        // 작아, 같은 거리를 옆으로 가도 빈자리다.
        const Vec3d target(-0.4 * EncroachEpsilon, 0.0, 0.0);
        Vec3d adjustment;
        const auto blocked = EncroachesBlockingGeometry(world.Get(), world.OwnerOf(crate), target,
                                                        Quatd::Identity(), &adjustment);
        REQUIRE(blocked);
        CHECK(blocked.Value() && adjustment.x < 0.0);
        const auto spot =
            FindTeleportSpot(world.Get(), world.OwnerOf(crate), target, Quatd::Identity());
        REQUIRE(spot);
        CHECK(spot.Value().HasValue() == !playing);
        if (spot.Value().HasValue()) {
            const auto free = EncroachesBlockingGeometry(world.Get(), world.OwnerOf(crate),
                                                         spot.Value().Value(), Quatd::Identity());
            CHECK(free && !free.Value());
        }
    }
}

// 자식 컴포넌트도 본다. 이동 컴포넌트가 있으면 그것이 옮기는 것만 본다.
TEST(PhysicsTeleport_LooksAtTheChildren) {
    TeleportWorld world;
    REQUIRE(world.started);
    (void)world.Wall();
    ObjectHandle parent;
    ObjectHandle child;
    constexpr double Reach = 40.0;
    const auto blocks = [](BoxComponent& box) noexcept {
        (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
        (void)box.SetCollisionResponseToAllChannels(CollisionResponse::Block);
    };
    REQUIRE((world.fixture.SpawnAttached<BoxComponent, BoxComponent>(
        parent, child, blocks, [&](BoxComponent& box) noexcept {
            blocks(box);
            (void)box.SetRelativeLocation(Vec3d(Reach, 0.0, 0.0));
        })));
    world.MakeRoot(parent);
    // 루트는 비었고 앞으로 뻗은 자식만 벽 안이다.
    const Vec3d spot(WallFace - BoxHalf - Reach + 5.0, 0.0, 0.0);
    const ObjectHandle actor = world.OwnerOf(parent);
    const auto blocked = EncroachesBlockingGeometry(world.Get(), actor, spot, Quatd::Identity());
    CHECK(blocked && blocked.Value());
    // 돌려 놓으면 자식이 옆으로 간다.
    const Quatd aside = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    const auto turned = EncroachesBlockingGeometry(world.Get(), actor, spot, aside);
    CHECK(turned && !turned.Value());
    REQUIRE(world.Get().AddComponent<ProjectileMovementComponent>(actor));
    const auto swept = EncroachesBlockingGeometry(world.Get(), actor, spot, Quatd::Identity());
    CHECK(swept && !swept.Value());
}

// 함께 옮겨지는 Actor는 막지 않는다.
TEST(PhysicsTeleport_IgnoresWhatMovesAlong) {
    TeleportWorld world;
    REQUIRE(world.started);
    const ObjectHandle crate = world.Crate();
    const ObjectHandle rider = world.Box(Vec3d(0.0, 0.0, 15.0), Vec3d(BoxHalf, BoxHalf, BoxHalf));
    const auto encroaches = [&]() noexcept {
        const auto blocked = EncroachesBlockingGeometry(world.Get(), world.OwnerOf(crate), Vec3d(),
                                                        Quatd::Identity());
        return blocked && blocked.Value();
    };
    CHECK(encroaches());
    REQUIRE(world.Get().With<BoxComponent>(
        rider, [&](BoxComponent& box) noexcept { return box.AttachTo(crate); }));
    CHECK(!encroaches());
}

TEST(PhysicsTeleport_RefusesBadPlaces) {
    TeleportWorld world;
    REQUIRE(world.started);
    const ObjectHandle wall = world.Wall();
    const ObjectHandle crate = world.Crate();
    const double nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(world.Teleport(crate, Vec3d(nan, 0.0, 0.0)).Error() == ErrorCode::InvalidArgument);
    CHECK(world.Teleport(crate, Vec3d(), Quatd(0.0, 0.0, 0.0, 0.0)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.IsAt(crate, Vec3d()));
    CHECK(world.Teleport(wall, Vec3d(0.0, 2000.0, 0.0)).Error() == ErrorCode::InvalidArgument);
    CHECK(EncroachesBlockingGeometry(world.Get(), {}, Vec3d(), Quatd::Identity()).Error() ==
          ErrorCode::StaleHandle);
    // 루트가 없으면 놓을 것도 없다.
    const auto empty = world.Get().SpawnActor<PhysicsTestActor>();
    REQUIRE(empty);
    const auto moved = world.Get().With<Actor>(empty.Value(), [](Actor& actor) noexcept {
        return actor.TeleportTo(Vec3d(1.0, 0.0, 0.0), Quatd::Identity());
    });
    CHECK(moved && !moved.Value());
}

// 막지 않는 것과 질의 충돌이 꺼진 것은 자리를 막지 않는다.
TEST(PhysicsTeleport_CountsOnlyWhatBlocks) {
    TeleportWorld world;
    REQUIRE(world.started);
    const ObjectHandle wall = world.Wall();
    const ObjectHandle crate = world.Crate();
    const auto blocked = [&]() noexcept {
        const auto found = EncroachesBlockingGeometry(world.Get(), world.OwnerOf(crate),
                                                      Vec3d(WallX, 0.0, 0.0), Quatd::Identity());
        return found && found.Value();
    };
    CHECK(blocked());
    REQUIRE(world.Get().With<BoxComponent>(wall, [](BoxComponent& box) noexcept {
        return box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap);
    }));
    CHECK(!blocked());
    REQUIRE(world.Get().With<BoxComponent>(wall, [](BoxComponent& box) noexcept {
        return box.SetCollisionResponseToAllChannels(CollisionResponse::Block);
    }));
    CHECK(blocked());
    REQUIRE(world.Get().With<BoxComponent>(crate, [](BoxComponent& box) noexcept {
        return box.SetCollisionEnabled(CollisionEnabled::NoCollision);
    }));
    CHECK(!blocked());
}

} // namespace physics_teleport_tests_file
