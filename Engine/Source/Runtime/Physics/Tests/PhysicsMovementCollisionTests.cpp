// 이동 컴포넌트 충돌 시험이다(Docs/Design/EngineRuntime 34장 CM12a·CM12b): 월드 중력, 미끄러짐
// 도우미(ComputeSlideVector·TwoWallAdjust·SlideAlongSurface), 발사체 충돌(멈춤·bounce·임계
// 정지·바닥 미끄러짐·박힌 채 시작·시뮬레이션 대상), 회전 이동의 sweep 없음, PathMover 충돌(OneShot
// 정지· PingPong 반전·LoopReset·pauseOnImpact 대기), SpringArm probe. World·컴포넌트 공개 API만
// 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Collision/CollisionShape.h>
#include <World/Camera/SpringArmComponent.generated.h>
#include <World/Camera/SpringArmComponent.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Movement/PathMoverComponent.generated.h>
#include <World/Movement/PathMoverComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

using namespace rocks;
namespace physics_movement_collision_tests_file {

using namespace physics_test_support;

namespace {

// 이동 구(반경 10)와 벽(x 방향 반폭 10, 원점 — 면 x = 10)이다. 구 중심이 벽에 닿는 x는 20이다.
constexpr double MoverRadius = 10.0;
constexpr double WallHalf = 10.0;
constexpr double WallSpan = 200.0;
constexpr double ContactX = WallHalf + MoverRadius;
// 시작 x다. 프레임당 10 cm 발사체가 정확히 맞닿는 자리(x 20)에 멈추지 않게 5 cm 어긋난다(맞닿음은
// 다음 프레임에 시작 겹침이 된다).
constexpr double StartX = 105.0;
// sweep이 멈춘 자리 허용 오차(cm — pullback·Jolt float)다.
constexpr double StopTolerance = 1.5;
constexpr double ExactTolerance = 1.0e-6;
// WorldSettings 중력 override 시험 값(cm/s²)이다.
constexpr double OverrideGravityZ = -300.0;
// 한 프레임 10 cm(600 cm/s × 1/60 s)로 벽까지 8 프레임이다. 넉넉히 돈다.
constexpr double ProjectileSpeed = 600.0;
constexpr double ProjectileSideSpeed = 300.0;
constexpr int HitFrames = 20;
// bounce 계수다(손계산 34.3절: v = (−600, 300) → 접선 (0, 300) × (1 − 0.2) + 법선 600 × 0.5).
constexpr double TestBounciness = 0.5;
constexpr double TestFriction = 0.2;
// 바닥 미끄러짐: 시작 높이(중심 z)·수평 속도·마찰, 멈출 때까지 넉넉한 프레임(3초)이다.
constexpr double SlideStartZ = 30.0;
constexpr double SlideSpeed = 500.0;
constexpr double SlideFriction = 0.5;
constexpr int SlideFrames = 180;
// PathMover: 시작 x 105에서 상대 −200까지 1초(프레임당 3.3 cm) — 벽에 닿는 경로 시간은 0.425다.
constexpr double PathLength = 200.0;
constexpr float PathDuration = 1.0f;
constexpr float PathContactTime = 0.425f;
constexpr float PathTimeTolerance = 0.02f;
constexpr int PathHitFrames = 40;
// SpringArm: 팔 길이 300(끝 x −300), 벽 면 x −140, probe 반경 12 → 막힌 끝 x −128.
constexpr double ArmLength = 300.0;
constexpr double ArmWallX = -150.0;
constexpr double ArmBlockedX = ArmWallX + WallHalf + SpringArmComponent::DefaultProbeSize;
constexpr double ArmTolerance = 1.0;
// 소유 Actor의 상자(무시돼야 한다 — 무시하지 않으면 x −38에서 막힌다)다.
constexpr double OwnerBoxX = -60.0;

// 이벤트 기록이다(람다가 포인터로 잡는다).
struct MoveRecord {
    int32 stops = 0;
    int32 bounces = 0;
    int32 reverses = 0;
    int32 resets = 0;
    int32 waitBegins = 0;
    int32 waitEnds = 0;
    HitResult firstHit;
    bool haveHit = false;
    float firstTime = -1.0f;
    Vec3d impactVelocity;

    void Note(const HitResult& hit, float time) noexcept {
        if (!haveHit) {
            firstHit = hit;
            firstTime = time;
            haveHit = true;
        }
    }
};

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

// 벽·이동 구 World다. 이동 구 Actor에 이동 컴포넌트를 붙이고 갱신 대상을 구로 둔다.
struct MoveWorld {
    explicit MoveWorld(bool withPhysics = true) noexcept : fixture(withPhysics) {
        started = fixture.registered && fixture.world && fixture.world->Initialize() &&
                  fixture.world->BeginPlay();
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    // 정적 상자다(반폭 halfExtent).
    ObjectHandle Wall(const Vec3d& at, const Vec3d& halfExtent) noexcept {
        return fixture.SpawnShape<BoxComponent>([&](BoxComponent& box) noexcept {
            box.SetMobility(ComponentMobility::Static);
            (void)box.SetBoxExtent(halfExtent);
            (void)box.SetRelativeLocation(at);
        });
    }

    // 원점의 벽(면 x = 10)이다.
    ObjectHandle DefaultWall() noexcept {
        return Wall(Vec3d(), Vec3d(WallHalf, WallSpan, WallSpan));
    }

    // 이동 구와 그 Actor의 이동 컴포넌트(T)를 만든다. configure는 등록 전에 부른다.
    template <class T, class Configure>
    bool Mover(const Vec3d& at, ObjectHandle& sphere, ObjectHandle& movement, Configure&& configure,
               bool simulate = false) noexcept {
        World& world = GetWorld();
        auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
        if (!actor) {
            return false;
        }

        auto made = world.AddComponent<SphereComponent>(actor.Value());
        auto mover = world.AddComponent<T>(actor.Value());
        if (!made || !mover) {
            return false;
        }

        (void)world.With<SphereComponent>(made.Value(), [&](SphereComponent& shape) noexcept {
            (void)shape.SetSphereRadius(static_cast<float>(MoverRadius));
            (void)shape.SetRelativeLocation(at);
            if (simulate) {
                shape.SetSimulatePhysics(true);
            }
        });
        auto set = world.With<T>(mover.Value(), [&](T& value) noexcept {
            value.SetAutoRegisterUpdatedComponent(false);
            configure(value);
            return value.SetUpdatedComponent(made.Value());
        });
        if (!set || !world.FinishSpawning(actor.Value())) {
            return false;
        }

        sphere = made.Value();
        movement = mover.Value();
        return true;
    }

    Vec3d Location(ObjectHandle component) noexcept {
        return fixture.ComponentPose(component).translation;
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        auto owner = GetWorld().With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    BodyWorldFixture fixture;
    bool started = false;
};

// 발사체를 구독한다(멈춤·bounce).
bool WatchProjectile(ProjectileMovementComponent& projectile, MoveRecord* record) noexcept {
    return projectile.projectileStopped
               .TryAddLambda([record](const HitResult& hit) noexcept {
                   ++record->stops;
                   record->Note(hit, 0.0f);
               })
               .IsOk() &&
           projectile.projectileBounced
               .TryAddLambda([record](const HitResult& hit, Vec3d velocity) noexcept {
                   ++record->bounces;
                   record->impactVelocity = velocity;
                   record->Note(hit, 0.0f);
               })
               .IsOk();
}

// PathMover를 구독한다(멈춤·반전·처음으로·대기 시작·끝).
bool WatchPath(PathMoverComponent& path, MoveRecord* record) noexcept {
    return path.pathStopped
               .TryAddLambda([record](const HitResult& hit, float time) noexcept {
                   ++record->stops;
                   record->Note(hit, time);
               })
               .IsOk() &&
           path.pathReversed
               .TryAddLambda([record](const HitResult& hit, float time) noexcept {
                   ++record->reverses;
                   record->Note(hit, time);
               })
               .IsOk() &&
           path.pathReset
               .TryAddLambda([record](const HitResult& hit, float time) noexcept {
                   ++record->resets;
                   record->Note(hit, time);
               })
               .IsOk() &&
           path.pathWaitBegan
               .TryAddLambda([record](const HitResult& hit, float time) noexcept {
                   ++record->waitBegins;
                   record->Note(hit, time);
               })
               .IsOk() &&
           path.pathWaitEnded
               .TryAddLambda([record](const HitResult&, float) noexcept { ++record->waitEnds; })
               .IsOk();
}

// 상대 (0, 0, 0) → (−200, 0, 0) 경로를 behaviour로 둔다.
void ConfigurePath(PathMoverComponent& path, PathMoverBehaviour behaviour) noexcept {
    CHECK(path.AddControlPoint(Vec3d(), true));
    CHECK(path.AddControlPoint(Vec3d(-PathLength, 0.0, 0.0), true));
    CHECK(path.SetDuration(PathDuration));
    CHECK(path.SetBehaviour(behaviour));
}

} // namespace

// 34.2절 ERD82: World 중력은 물리 장면 설정(기본 −980), 장면이 없으면 DefaultGravityZ, 발사체는
// scale을 곱한다. WorldSettings override(3.4.3절)가 있으면 그 값이고 발사체도 따른다.
TEST(MovementCollision_WorldGravity) {
    MoveWorld physics;
    REQUIRE(physics.started);
    REQUIRE(physics.GetWorld().GetPhysicsScene() != nullptr);
    CHECK(Near(physics.GetWorld().GravityZ(), physics.GetWorld().GetPhysicsScene()->GravityZ(),
               ExactTolerance));
    CHECK(Near(physics.GetWorld().GravityZ(), GravityZ, ExactTolerance));
    ObjectHandle sphere;
    ObjectHandle shot;
    // 벽에서 멀어지는 +x로 쏜다(낙하만 본다).
    REQUIRE(physics.Mover<ProjectileMovementComponent>(
        Vec3d(StartX, 0.0, 0.0), sphere, shot, [](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetProjectileGravityScale(0.5));
            CHECK(p.SetVelocity(Vec3d(ProjectileSpeed, 0.0, 0.0)));
        }));
    CHECK(Apply<ProjectileMovementComponent>(
        physics.GetWorld(), shot, [](ProjectileMovementComponent& p) noexcept {
            CHECK(Near(p.GravityZ(), 0.5 * GravityZ, ExactTolerance));
        }));
    REQUIRE(
        physics.GetWorld().WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
            settings.overrideWorldGravity = true;
            settings.globalGravityZ = OverrideGravityZ;
        }));
    physics.GetWorld().RefreshWorldSettingsValues();
    CHECK(Near(physics.GetWorld().GravityZ(), OverrideGravityZ, ExactTolerance));
    CHECK(Apply<ProjectileMovementComponent>(
        physics.GetWorld(), shot, [](ProjectileMovementComponent& p) noexcept {
            CHECK(Near(p.GravityZ(), 0.5 * OverrideGravityZ, ExactTolerance));
        }));
    // 실제 낙하: 시작한 뒤 한 프레임의 속도 Z 변화가 override 중력 × 0.5 × 프레임 시간이다.
    physics.fixture.Step(1);
    double before = 0.0;
    double after = 0.0;
    auto readZ = [&](double& out) noexcept {
        return Apply<ProjectileMovementComponent>(
            physics.GetWorld(), shot,
            [&](ProjectileMovementComponent& p) noexcept { out = p.Velocity().z; });
    };
    CHECK(readZ(before));
    physics.fixture.Step(1);
    CHECK(readZ(after));
    CHECK(Near(after - before, 0.5 * OverrideGravityZ * StepSeconds, ExactTolerance));

    MoveWorld bare(false);
    REQUIRE(bare.started);
    CHECK(bare.GetWorld().GetPhysicsScene() == nullptr);
    CHECK(Near(bare.GetWorld().GravityZ(), DefaultGravityZ, ExactTolerance));
}

// 34.2절: ComputeSlideVector(평면 제약 유무)·TwoWallAdjust(모서리·같은 벽 nudge·반대쪽 0).
TEST(MovementCollision_SlideHelpers) {
    MoveWorld scene;
    REQUIRE(scene.started);
    ObjectHandle sphere;
    ObjectHandle movement;
    REQUIRE(scene.Mover<MovementComponent>(Vec3d(StartX, 0.0, 0.0), sphere, movement,
                                           [](MovementComponent&) noexcept {}));
    CHECK(Apply<MovementComponent>(scene.GetWorld(), movement, [](MovementComponent& m) noexcept {
        const HitResult none;
        // 면 법선 +Y에 투영하고 time을 곱한다.
        CHECK(NearVector(
            m.ComputeSlideVector(Vec3d(10.0, -10.0, 0.0), 0.5, Vec3d(0.0, 1.0, 0.0), none),
            Vec3d(5.0, 0.0, 0.0), ExactTolerance));
        // Z 평면 제약이면 법선 (0, 1, 1)/√2를 제약 평면에 투영한 (0, 1, 0)을 쓴다.
        CHECK(m.SetPlaneConstraintAxisSetting(PlaneConstraintAxis::Z));
        m.SetConstrainToPlane(true);
        const double half = 1.0 / math::Sqrt(2.0);
        CHECK(NearVector(
            m.ComputeSlideVector(Vec3d(0.0, -10.0, 4.0), 1.0, Vec3d(0.0, half, half), none),
            Vec3d(0.0, 0.0, 4.0), ExactTolerance));
        m.SetConstrainToPlane(false);

        // 90° 모서리: 두 법선의 외적 축(0, 0, −1)으로 남은 몫만큼, 원래와 같은 쪽.
        HitResult corner;
        corner.normal = Vec3d(0.0, 1.0, 0.0);
        corner.time = 0.5;
        Vec3d delta(-5.0, -5.0, 3.0);
        m.TwoWallAdjust(delta, corner, Vec3d(1.0, 0.0, 0.0));
        CHECK(NearVector(delta, Vec3d(0.0, 0.0, 1.5), ExactTolerance));
        // 같은 벽: 벽을 따라 가고 법선 쪽으로 SameWallNudge.
        HitResult same;
        same.normal = Vec3d(1.0, 0.0, 0.0);
        same.time = 0.0;
        delta = Vec3d(-10.0, 5.0, 0.0);
        m.TwoWallAdjust(delta, same, Vec3d(1.0, 0.0, 0.0));
        CHECK(NearVector(delta, Vec3d(MovementComponent::SameWallNudge, 5.0, 0.0), ExactTolerance));
        // 벽으로 곧장 들어가면 0이다.
        delta = Vec3d(-10.0, 0.0, 0.0);
        m.TwoWallAdjust(delta, same, Vec3d(1.0, 0.0, 0.0));
        CHECK(NearVector(delta, Vec3d(), ExactTolerance));
    }));
}

// 34.2절: 벽에 비스듬히 닿은 뒤 남은 이동을 벽을 따라 간다, 모서리에서는 두 번째 벽 앞에 멈춘다.
TEST(MovementCollision_SlideAlongSurface) {
    MoveWorld scene;
    REQUIRE(scene.started);
    // 벽 A(x −10..10, y −100..100)와 벽 B(y 100..120) — 모서리가 (10, 100)이다.
    REQUIRE(!scene.Wall(Vec3d(), Vec3d(WallHalf, 100.0, 100.0)).IsNull());
    REQUIRE(!scene.Wall(Vec3d(60.0, 110.0, 0.0), Vec3d(60.0, 10.0, 100.0)).IsNull());
    ObjectHandle sphere;
    ObjectHandle movement;
    REQUIRE(scene.Mover<MovementComponent>(Vec3d(50.0, 0.0, 0.0), sphere, movement,
                                           [](MovementComponent&) noexcept {}));
    // 벽 A만: (−100, 50) 이동 → x 20에서 닿고(time 0.3) 남은 0.7을 +Y로 35 간다.
    double applied = -1.0;
    CHECK(Apply<MovementComponent>(scene.GetWorld(), movement, [&](MovementComponent& m) noexcept {
        const Vec3d delta(-100.0, 50.0, 0.0);
        HitResult hit;
        CHECK(m.SafeMoveUpdatedComponent(delta, Quatd(), true, hit, TeleportMode::None));
        CHECK(hit.IsValidBlockingHit());
        CHECK(Near(hit.time, 0.3, 0.02));
        applied = m.SlideAlongSurface(delta, 1.0 - hit.time, hit.normal, hit, true);
    }));
    CHECK(Near(applied, 1.0, ExactTolerance));
    Vec3d at = scene.Location(sphere);
    CHECK(Near(at.x, ContactX, StopTolerance));
    CHECK(Near(at.y, 50.0, StopTolerance));

    // 모서리: (0, 100) 이동이 벽 B(y 100 — 중심 y 90)에 막히고, 두 법선의 외적은 Z라 더 가지
    // 않는다.
    CHECK(Apply<MovementComponent>(scene.GetWorld(), movement, [&](MovementComponent& m) noexcept {
        HitResult hit;
        hit.blockingHit = true;
        hit.normal = Vec3d(1.0, 0.0, 0.0);
        applied = m.SlideAlongSurface(Vec3d(-50.0, 100.0, 0.0), 1.0, hit.normal, hit, true);
        CHECK(hit.IsValidBlockingHit());
        CHECK(Near(hit.normal.y, -1.0, 1.0e-3));
    }));
    CHECK(applied > 0.3 && applied < 0.5);
    at = scene.Location(sphere);
    CHECK(Near(at.x, ContactX, StopTolerance));
    CHECK(Near(at.y, 90.0, StopTolerance));

    // 막는 hit가 아니면 0이고 움직이지 않는다.
    CHECK(Apply<MovementComponent>(scene.GetWorld(), movement, [&](MovementComponent& m) noexcept {
        HitResult clear;
        applied =
            m.SlideAlongSurface(Vec3d(0.0, -10.0, 0.0), 1.0, Vec3d(1.0, 0.0, 0.0), clear, true);
    }));
    CHECK(Near(applied, 0.0, ExactTolerance));
    CHECK(NearVector(scene.Location(sphere), at, ExactTolerance));
}

// 34.3절: bounce가 아니면 벽 앞에서 멈추고 projectileStopped를 한 번 낸다(막는 hit, 대상 해제).
TEST(MovementCollision_ProjectileStopsOnWall) {
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.DefaultWall().IsNull());
    ObjectHandle sphere;
    ObjectHandle shot;
    MoveRecord record;
    REQUIRE(scene.Mover<ProjectileMovementComponent>(
        Vec3d(StartX, 0.0, 0.0), sphere, shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetVelocity(Vec3d(-ProjectileSpeed, 0.0, 0.0)));
            CHECK(p.SetProjectileGravityScale(0.0));
            CHECK(WatchProjectile(p, &record));
        }));
    scene.fixture.Step(HitFrames);
    CHECK(record.stops == 1 && record.bounces == 0);
    CHECK(record.firstHit.IsValidBlockingHit());
    CHECK(Near(record.firstHit.normal.x, 1.0, 1.0e-3));
    CHECK(Near(scene.Location(sphere).x, ContactX, StopTolerance));
    CHECK(Apply<ProjectileMovementComponent>(scene.GetWorld(), shot,
                                             [](ProjectileMovementComponent& p) noexcept {
                                                 CHECK(p.HasStoppedSimulation());
                                                 CHECK(p.UpdatedComponent().IsNull());
                                                 CHECK(NearVector(p.Velocity(), Vec3d(), 0.0));
                                             }));
}

// 34.3절: bounce 속도는 손계산과 같고 projectileBounced가 튀기 전 속도를 넘긴다. bounce 뒤 속도가
// 임계 아래면 멈춘다.
TEST(MovementCollision_ProjectileBounces) {
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.DefaultWall().IsNull());
    ObjectHandle sphere;
    ObjectHandle shot;
    MoveRecord record;
    REQUIRE(scene.Mover<ProjectileMovementComponent>(
        Vec3d(StartX, 0.0, 0.0), sphere, shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetVelocity(Vec3d(-ProjectileSpeed, ProjectileSideSpeed, 0.0)));
            CHECK(p.SetProjectileGravityScale(0.0));
            p.SetShouldBounce(true);
            CHECK(p.SetBounciness(TestBounciness));
            CHECK(p.SetFriction(TestFriction));
            CHECK(WatchProjectile(p, &record));
        }));
    scene.fixture.Step(HitFrames);
    CHECK(record.bounces == 1 && record.stops == 0);
    CHECK(NearVector(record.impactVelocity, Vec3d(-ProjectileSpeed, ProjectileSideSpeed, 0.0),
                     ExactTolerance));
    const Vec3d bounced(ProjectileSpeed * TestBounciness,
                        ProjectileSideSpeed * (1.0 - TestFriction), 0.0);
    CHECK(Apply<ProjectileMovementComponent>(
        scene.GetWorld(), shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(!p.HasStoppedSimulation());
            CHECK(!p.IsSliding());
            CHECK(NearVector(p.Velocity(), bounced, ExactTolerance));
        }));
    CHECK(scene.Location(sphere).x > ContactX + StopTolerance);

    // 반발 0·마찰 1이면 bounce 속도가 0이라 임계 아래 — 튄 뒤 멈춘다.
    MoveWorld dead;
    REQUIRE(dead.started);
    REQUIRE(!dead.DefaultWall().IsNull());
    MoveRecord deadRecord;
    REQUIRE(dead.Mover<ProjectileMovementComponent>(
        Vec3d(StartX, 0.0, 0.0), sphere, shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetVelocity(Vec3d(-ProjectileSpeed, ProjectileSideSpeed, 0.0)));
            CHECK(p.SetProjectileGravityScale(0.0));
            p.SetShouldBounce(true);
            CHECK(p.SetBounciness(0.0));
            CHECK(p.SetFriction(1.0));
            CHECK(WatchProjectile(p, &deadRecord));
        }));
    dead.fixture.Step(HitFrames);
    CHECK(deadRecord.bounces == 1 && deadRecord.stops == 1);
    CHECK(Near(dead.Location(sphere).x, ContactX, StopTolerance));
}

// 34.3절: 중력으로 바닥에 떨어진 발사체(반발 0)는 바닥을 따라 미끄러지며 마찰로 멈춘다 — 바닥을
// 뚫지 않는다.
TEST(MovementCollision_ProjectileSlidesToRest) {
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.fixture.SpawnFloor().IsNull());
    ObjectHandle sphere;
    ObjectHandle shot;
    MoveRecord record;
    REQUIRE(scene.Mover<ProjectileMovementComponent>(
        Vec3d(0.0, 0.0, SlideStartZ), sphere, shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetVelocity(Vec3d(SlideSpeed, 0.0, 0.0)));
            p.SetShouldBounce(true);
            CHECK(p.SetBounciness(0.0));
            CHECK(p.SetFriction(SlideFriction));
            CHECK(WatchProjectile(p, &record));
        }));
    double lowest = SlideStartZ;
    bool slid = false;
    for (int frame = 0; frame < SlideFrames; ++frame) {
        scene.fixture.Step(1);
        lowest = math::Min(lowest, scene.Location(sphere).z);
        (void)Apply<ProjectileMovementComponent>(
            scene.GetWorld(), shot,
            [&](ProjectileMovementComponent& p) noexcept { slid = slid || p.IsSliding(); });
    }

    CHECK(slid);
    CHECK(record.stops == 1);
    CHECK(record.bounces >= 1);
    CHECK(lowest > MoverRadius - StopTolerance);
    const Vec3d rest = scene.Location(sphere);
    CHECK(Near(rest.z, MoverRadius, StopTolerance));
    CHECK(rest.x > 0.0 && Near(rest.y, 0.0, ExactTolerance));
}

// 34.3절: 박힌 채 시작하면 bounce가 아닐 때 그 시작 겹침으로 멈추고, bounce면 빠져나와 간다.
TEST(MovementCollision_ProjectileStartsPenetrating) {
    constexpr double StuckX = 15.0;
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.DefaultWall().IsNull());
    ObjectHandle sphere;
    ObjectHandle shot;
    MoveRecord record;
    REQUIRE(scene.Mover<ProjectileMovementComponent>(
        Vec3d(StuckX, 0.0, 0.0), sphere, shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetVelocity(Vec3d(ProjectileSpeed, 0.0, 0.0)));
            CHECK(p.SetProjectileGravityScale(0.0));
            CHECK(WatchProjectile(p, &record));
        }));
    scene.fixture.Step(1);
    CHECK(record.stops == 1);
    CHECK(record.firstHit.startPenetrating);

    MoveWorld bounce;
    REQUIRE(bounce.started);
    REQUIRE(!bounce.DefaultWall().IsNull());
    MoveRecord bounceRecord;
    REQUIRE(bounce.Mover<ProjectileMovementComponent>(
        Vec3d(StuckX, 0.0, 0.0), sphere, shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetVelocity(Vec3d(ProjectileSpeed, 0.0, 0.0)));
            CHECK(p.SetProjectileGravityScale(0.0));
            p.SetShouldBounce(true);
            CHECK(WatchProjectile(p, &bounceRecord));
        }));
    bounce.fixture.Step(2);
    CHECK(bounceRecord.stops == 0);
    CHECK(bounce.Location(sphere).x > ContactX);
}

// 34.3절: 물리 시뮬레이션 중인 대상은 움직이지 않는다(속도 적분도 없다).
TEST(MovementCollision_ProjectileSkipsSimulatingTarget) {
    MoveWorld scene;
    REQUIRE(scene.started);
    ObjectHandle sphere;
    ObjectHandle shot;
    const Vec3d start(ProjectileSpeed, 0.0, 0.0);
    REQUIRE(scene.Mover<ProjectileMovementComponent>(
        Vec3d(StartX, 0.0, SideOffset), sphere, shot,
        [&](ProjectileMovementComponent& p) noexcept { CHECK(p.SetVelocity(start)); }, true));
    scene.fixture.Step(3);
    CHECK(Apply<ProjectileMovementComponent>(
        scene.GetWorld(), shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(!p.HasStoppedSimulation());
            CHECK(NearVector(p.Velocity(), start, ExactTolerance));
        }));
}

// 34.2절: 회전 이동은 sweep하지 않는다(벽 안에서도 돈다).
TEST(MovementCollision_RotatingDoesNotSweep) {
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.DefaultWall().IsNull());
    ObjectHandle sphere;
    ObjectHandle spin;
    // 벽 안(x 15)에서 pivot (20, 0, 0)으로 돈다 — sweep이면 벽에 막혀 위치가 그대로다.
    REQUIRE(scene.Mover<RotatingMovementComponent>(
        Vec3d(15.0, 0.0, 0.0), sphere, spin, [](RotatingMovementComponent& r) noexcept {
            CHECK(r.SetRotationRate(Rotator<double>(0.0, 90.0, 0.0)));
            CHECK(r.SetPivotTranslation(Vec3d(20.0, 0.0, 0.0)));
        }));
    const Vec3d before = scene.Location(sphere);
    scene.fixture.Step(10);
    const Vec3d after = scene.Location(sphere);
    CHECK((after - before).Length() > 1.0);
}

// 34.4절: OneShot은 벽에서 한 번 멈춘다(경로 시간 0.425, 막는 hit, 대상 해제 — ERD84).
TEST(MovementCollision_PathStopsOnWall) {
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.DefaultWall().IsNull());
    ObjectHandle sphere;
    ObjectHandle mover;
    MoveRecord record;
    REQUIRE(scene.Mover<PathMoverComponent>(Vec3d(StartX, 0.0, 0.0), sphere, mover,
                                            [&](PathMoverComponent& path) noexcept {
                                                ConfigurePath(path, PathMoverBehaviour::OneShot);
                                                CHECK(WatchPath(path, &record));
                                            }));
    scene.fixture.Step(PathHitFrames);
    CHECK(record.stops == 1 && record.reverses == 0);
    CHECK(record.firstHit.IsValidBlockingHit());
    CHECK(Near(record.firstTime, PathContactTime, PathTimeTolerance));
    CHECK(Near(scene.Location(sphere).x, ContactX, StopTolerance));
    CHECK(Apply<PathMoverComponent>(scene.GetWorld(), mover, [](PathMoverComponent& path) noexcept {
        CHECK(path.IsStopped());
        CHECK(path.UpdatedComponent().IsNull());
    }));
}

// 34.4절: PingPong은 벽에서 그 hit로 반전하고 되돌아간다. LoopReset은 그 hit로 처음으로 간다.
TEST(MovementCollision_PathReversesAndResets) {
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.DefaultWall().IsNull());
    ObjectHandle sphere;
    ObjectHandle mover;
    MoveRecord record;
    REQUIRE(scene.Mover<PathMoverComponent>(Vec3d(StartX, 0.0, 0.0), sphere, mover,
                                            [&](PathMoverComponent& path) noexcept {
                                                ConfigurePath(path, PathMoverBehaviour::PingPong);
                                                CHECK(WatchPath(path, &record));
                                            }));
    scene.fixture.Step(PathHitFrames);
    CHECK(record.reverses >= 1 && record.stops == 0);
    CHECK(record.firstHit.IsValidBlockingHit());
    CHECK(Near(record.firstTime, PathContactTime, PathTimeTolerance));
    // 반전 뒤 시작 쪽으로 간다.
    CHECK(scene.Location(sphere).x > ContactX + StopTolerance);

    MoveWorld loop;
    REQUIRE(loop.started);
    REQUIRE(!loop.DefaultWall().IsNull());
    MoveRecord loopRecord;
    REQUIRE(loop.Mover<PathMoverComponent>(Vec3d(StartX, 0.0, 0.0), sphere, mover,
                                           [&](PathMoverComponent& path) noexcept {
                                               ConfigurePath(path, PathMoverBehaviour::LoopReset);
                                               CHECK(WatchPath(path, &loopRecord));
                                           }));
    loop.fixture.Step(PathHitFrames);
    CHECK(loopRecord.resets >= 1 && loopRecord.stops == 0);
    CHECK(loopRecord.firstHit.IsValidBlockingHit());
    CHECK(Near(loopRecord.firstTime, 0.0f, ExactTolerance));
}

// 34.4절: pauseOnImpact면 막힌 동안 시간이 멈춘 채 기다리고(대기 시작 한 번), 막은 것이 사라지면
// 이어 간다(대기 끝).
TEST(MovementCollision_PathWaitsOnImpact) {
    MoveWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle wall = scene.DefaultWall();
    REQUIRE(!wall.IsNull());
    ObjectHandle sphere;
    ObjectHandle mover;
    MoveRecord record;
    REQUIRE(scene.Mover<PathMoverComponent>(Vec3d(StartX, 0.0, 0.0), sphere, mover,
                                            [&](PathMoverComponent& path) noexcept {
                                                ConfigurePath(path, PathMoverBehaviour::OneShot);
                                                path.SetPauseOnImpact(true);
                                                CHECK(WatchPath(path, &record));
                                            }));
    scene.fixture.Step(PathHitFrames);
    float frozen = -1.0f;
    CHECK(
        Apply<PathMoverComponent>(scene.GetWorld(), mover, [&](PathMoverComponent& path) noexcept {
            CHECK(path.IsWaiting() && !path.IsStopped());
            frozen = path.CurrentTime();
        }));
    CHECK(record.waitBegins == 1 && record.waitEnds == 0 && record.stops == 0);
    CHECK(record.firstHit.IsValidBlockingHit());
    CHECK(Near(frozen, PathContactTime, PathTimeTolerance));
    scene.fixture.Step(5);
    CHECK(
        Apply<PathMoverComponent>(scene.GetWorld(), mover, [&](PathMoverComponent& path) noexcept {
            CHECK(path.CurrentTime() == frozen);
        }));
    CHECK(record.waitBegins == 1);

    // 벽을 치우면 이어 간다.
    CHECK(scene.GetWorld().DestroyActor(scene.OwnerOf(wall)));
    scene.fixture.Step(3);
    CHECK(record.waitEnds == 1);
    CHECK(
        Apply<PathMoverComponent>(scene.GetWorld(), mover, [&](PathMoverComponent& path) noexcept {
            CHECK(!path.IsWaiting());
            CHECK(path.CurrentTime() > frozen);
        }));
    CHECK(scene.Location(sphere).x < ContactX);
}

// 34.5절: probe가 벽 앞에서 팔을 줄인다(소유 Actor 무시), 시험을 끄거나 채널을 무시하면 원래 끝.
TEST(MovementCollision_SpringArmProbe) {
    MoveWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle wall = scene.Wall(Vec3d(ArmWallX, 0.0, 0.0), Vec3d(WallHalf, 100.0, 100.0));
    REQUIRE(!wall.IsNull());
    World& world = scene.GetWorld();
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    REQUIRE(actor);
    auto arm = world.AddComponent<SpringArmComponent>(actor.Value());
    auto ownerBox = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(arm && ownerBox);
    CHECK(world.With<BoxComponent>(ownerBox.Value(), [](BoxComponent& box) noexcept {
        (void)box.SetBoxExtent(Vec3d(WallHalf, WallHalf, WallHalf));
        return box.SetRelativeLocation(Vec3d(OwnerBoxX, 0.0, 0.0));
    }));
    CHECK(world.With<SpringArmComponent>(arm.Value(), [](SpringArmComponent& value) noexcept {
        CHECK(value.ProbeChannel() == CollisionChannel::Camera);
        return value.SetTargetArmLength(ArmLength);
    }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    scene.fixture.Step(1);
    CHECK(Apply<SpringArmComponent>(world, arm.Value(), [](SpringArmComponent& value) noexcept {
        CHECK(Near(value.RelativeSocketLocation().x, ArmBlockedX, ArmTolerance));
        CHECK(value.IsCollisionFixApplied());
        CHECK(
            NearVector(value.UnfixedCameraPosition(), Vec3d(-ArmLength, 0.0, 0.0), ExactTolerance));
        value.SetDoCollisionTest(false);
    }));
    scene.fixture.Step(1);
    CHECK(Apply<SpringArmComponent>(world, arm.Value(), [](SpringArmComponent& value) noexcept {
        CHECK(Near(value.RelativeSocketLocation().x, -ArmLength, ExactTolerance));
        CHECK(!value.IsCollisionFixApplied());
        value.SetDoCollisionTest(true);
    }));
    // 벽이 Camera 채널을 무시하면 probe가 지난다.
    CHECK(Apply<BoxComponent>(world, wall, [](BoxComponent& box) noexcept {
        CHECK(
            box.SetCollisionResponseToChannel(CollisionChannel::Camera, CollisionResponse::Ignore));
    }));
    scene.fixture.Step(1);
    CHECK(Apply<SpringArmComponent>(world, arm.Value(), [](SpringArmComponent& value) noexcept {
        CHECK(Near(value.RelativeSocketLocation().x, -ArmLength, ExactTolerance));
        CHECK(!value.IsCollisionFixApplied());
        CHECK(!value.SetProbeSize(-1.0));
    }));
    // 팔 길이 0이면 socketOffset이 벽 너머여도 trace하지 않는다(UE TargetArmLength != 0 조건).
    CHECK(Apply<BoxComponent>(world, wall, [](BoxComponent& box) noexcept {
        CHECK(
            box.SetCollisionResponseToChannel(CollisionChannel::Camera, CollisionResponse::Block));
    }));
    CHECK(Apply<SpringArmComponent>(world, arm.Value(), [](SpringArmComponent& value) noexcept {
        CHECK(value.SetTargetArmLength(0.0));
        CHECK(value.SetSocketOffset(Vec3d(-ArmLength, 0.0, 0.0)));
    }));
    scene.fixture.Step(1);
    CHECK(Apply<SpringArmComponent>(world, arm.Value(), [](SpringArmComponent& value) noexcept {
        CHECK(Near(value.RelativeSocketLocation().x, -ArmLength, ExactTolerance));
        CHECK(!value.IsCollisionFixApplied());
    }));
}

namespace {

// 좁은 통로(면 x 10과 50 — 구 중심은 20..40)에서 빠른 발사체(프레임당 100 cm)가 한 Tick에 여러 번
// 튄다.
constexpr double CorridorFarWallX = 60.0;
constexpr double CorridorStartX = 30.0;
constexpr double CorridorSpeed = 6000.0;

// bounce 이벤트에서 소유 Actor를 파괴하는 기록이다.
struct DestroyOnBounce {
    World* world = nullptr;
    ObjectHandle owner;
    int32 bounces = 0;
};

bool SpawnCorridorProjectile(MoveWorld& scene, ObjectHandle& sphere, ObjectHandle& shot,
                             MoveRecord* record) noexcept {
    return !scene.DefaultWall().IsNull() &&
           !scene.Wall(Vec3d(CorridorFarWallX, 0.0, 0.0), Vec3d(WallHalf, WallSpan, WallSpan))
                .IsNull() &&
           scene.Mover<ProjectileMovementComponent>(
               Vec3d(CorridorStartX, 0.0, 0.0), sphere, shot,
               [&](ProjectileMovementComponent& p) noexcept {
                   CHECK(p.SetVelocity(Vec3d(-CorridorSpeed, 0.0, 0.0)));
                   CHECK(p.SetProjectileGravityScale(0.0));
                   p.SetShouldBounce(true);
                   CHECK(p.SetBounciness(1.0));
                   CHECK(p.SetFriction(0.0));
                   if (record != nullptr) {
                       CHECK(WatchProjectile(p, record));
                   }
               });
}

} // namespace

// 34.3절: bounceAdditionalIterations로 남은 시간을 더 써 한 Tick에 여러 번 튄다. bounce 이벤트가
// 소유 Actor를 파괴하면(파괴 대기 — UE IsValid) 같은 Tick의 나머지 시뮬레이션을 멈춘다.
TEST(MovementCollision_ProjectileBounceHandlerDestroysOwner) {
    MoveWorld scene;
    REQUIRE(scene.started);
    ObjectHandle sphere;
    ObjectHandle shot;
    MoveRecord record;
    REQUIRE(SpawnCorridorProjectile(scene, sphere, shot, &record));
    scene.fixture.Step(1);
    CHECK(record.bounces >= 2 && record.stops == 0);

    MoveWorld doomed;
    REQUIRE(doomed.started);
    DestroyOnBounce destroy;
    REQUIRE(SpawnCorridorProjectile(doomed, sphere, shot, nullptr));
    destroy.world = &doomed.GetWorld();
    destroy.owner = doomed.OwnerOf(sphere);
    REQUIRE(!destroy.owner.IsNull());
    CHECK(Apply<ProjectileMovementComponent>(
        doomed.GetWorld(), shot, [&](ProjectileMovementComponent& p) noexcept {
            CHECK(p.projectileBounced
                      .TryAddLambda([state = &destroy](const HitResult&, Vec3d) noexcept {
                          ++state->bounces;
                          CHECK(state->world->DestroyActor(state->owner));
                      })
                      .IsOk());
        }));
    doomed.fixture.Step(1);
    CHECK(destroy.bounces == 1);
}

namespace {

// componentHit이 날 때 발사체 구의 x를 적는다(알림이 언제 나는지 본다).
struct HitPlaces {
    static constexpr int MaxPlaces = 8;

    World* world = nullptr;
    int count = 0;
    double x[MaxPlaces] = {};
};

bool WatchHitPlaces(World& world, ObjectHandle sphere, HitPlaces* places) noexcept {
    places->world = &world;
    return Apply<PrimitiveComponent>(
        world, sphere, [places](PrimitiveComponent& primitive) noexcept {
            CHECK(
                primitive.componentHit
                    .TryAddLambda([places](WeakObjectRef<PrimitiveComponent> self,
                                           WeakObjectRef<Actor>, WeakObjectRef<PrimitiveComponent>,
                                           Vec3d, const HitResult&) noexcept {
                        auto x = places->world->With<SceneComponent>(
                            self.Handle(),
                            [](SceneComponent& scene) noexcept { return scene.WorldLocation().x; });
                        if (x && places->count < HitPlaces::MaxPlaces) {
                            places->x[places->count] = x.Value();
                        }

                        ++places->count;
                    })
                    .IsOk());
        });
}

} // namespace

// PhysicsModule 11.3.8절 11: simulationUseScopedMovement(UE bSimulationUseScopedMovement)가 참이면
// 한 Tick 안 여러 번 튄 막는 hit 알림이 시뮬레이션 끝에 차례로 나온다(모두 끝 자리에서). 거짓이면
// 튈 때마다 그 자리에서 나온다.
TEST(MovementCollision_ProjectileScopedSimulation) {
    constexpr double PlaceTolerance = 1.0e-6;
    MoveWorld plain;
    REQUIRE(plain.started);
    ObjectHandle sphere;
    ObjectHandle shot;
    MoveRecord record;
    REQUIRE(SpawnCorridorProjectile(plain, sphere, shot, &record));
    HitPlaces places;
    REQUIRE(WatchHitPlaces(plain.GetWorld(), sphere, &places));
    plain.fixture.Step(1);
    REQUIRE(record.bounces >= 2);
    CHECK(places.count == record.bounces);
    CHECK(Near(places.x[0], ContactX, StopTolerance));
    CHECK(Near(places.x[1], CorridorFarWallX - WallHalf - MoverRadius, StopTolerance));
    const double plainEnd = plain.Location(sphere).x;

    MoveWorld scoped;
    REQUIRE(scoped.started);
    MoveRecord scopedRecord;
    REQUIRE(SpawnCorridorProjectile(scoped, sphere, shot, &scopedRecord));
    CHECK(Apply<ProjectileMovementComponent>(scoped.GetWorld(), shot,
                                             [](ProjectileMovementComponent& p) noexcept {
                                                 CHECK(!p.SimulationUsesScopedMovement());
                                                 p.SetSimulationUseScopedMovement(true);
                                             }));
    HitPlaces scopedPlaces;
    REQUIRE(WatchHitPlaces(scoped.GetWorld(), sphere, &scopedPlaces));
    scoped.fixture.Step(1);
    REQUIRE(scopedRecord.bounces == record.bounces);
    REQUIRE(scopedPlaces.count == scopedRecord.bounces);
    const double end = scoped.Location(sphere).x;
    for (int index = 0; index < scopedPlaces.count && index < HitPlaces::MaxPlaces; ++index) {
        CHECK(Near(scopedPlaces.x[index], end, PlaceTolerance));
    }

    CHECK(Near(end, plainEnd, PlaceTolerance));
}

// 34.4절: OneShotReverse는 앞으로 가다 막히면 반전하고, 돌아오다 막히면 그 hit로 한 번 멈춘다.
TEST(MovementCollision_PathReverseThenStops) {
    constexpr int ReturnFrames = 30;
    constexpr double ReturnWallX = 80.0;
    MoveWorld scene;
    REQUIRE(scene.started);
    REQUIRE(!scene.DefaultWall().IsNull());
    ObjectHandle sphere;
    ObjectHandle mover;
    MoveRecord record;
    REQUIRE(scene.Mover<PathMoverComponent>(
        Vec3d(StartX, 0.0, 0.0), sphere, mover, [&](PathMoverComponent& path) noexcept {
            ConfigurePath(path, PathMoverBehaviour::OneShotReverse);
            CHECK(WatchPath(path, &record));
        }));
    scene.fixture.Step(ReturnFrames);
    CHECK(record.reverses == 1 && record.stops == 0);
    CHECK(record.firstHit.IsValidBlockingHit());
    // 돌아오는 길(중심 x 20 → 105)에 벽(면 x 70)을 놓는다 — 중심 x 60에서 막힌다.
    REQUIRE(
        !scene.Wall(Vec3d(ReturnWallX, 0.0, 0.0), Vec3d(WallHalf, WallSpan, WallSpan)).IsNull());
    scene.fixture.Step(ReturnFrames);
    CHECK(record.reverses == 1 && record.stops == 1);
    CHECK(Near(scene.Location(sphere).x, ReturnWallX - WallHalf - MoverRadius, StopTolerance));
    CHECK(Apply<PathMoverComponent>(scene.GetWorld(), mover, [](PathMoverComponent& path) noexcept {
        CHECK(path.IsStopped());
        CHECK(path.UpdatedComponent().IsNull());
    }));
}

// 34.4절: 끝 도달의 정지 알림은 그 이동의 hit(막지 않음, trace 끝점 있음), 방향 반전의 끝 도달은
// 빈 hit다.
TEST(MovementCollision_PathEndEventsCarryMoveHit) {
    constexpr int PastEndFrames = 70;
    MoveWorld scene;
    REQUIRE(scene.started);
    ObjectHandle sphere;
    ObjectHandle mover;
    MoveRecord record;
    REQUIRE(scene.Mover<PathMoverComponent>(Vec3d(StartX, 0.0, 0.0), sphere, mover,
                                            [&](PathMoverComponent& path) noexcept {
                                                ConfigurePath(path, PathMoverBehaviour::OneShot);
                                                CHECK(WatchPath(path, &record));
                                            }));
    scene.fixture.Step(PastEndFrames);
    CHECK(record.stops == 1);
    CHECK(!record.firstHit.blockingHit);
    CHECK((record.firstHit.traceEnd - record.firstHit.traceStart).Length() > 0.0);
    CHECK(Near(record.firstTime, 1.0f, ExactTolerance));

    MoveWorld pong;
    REQUIRE(pong.started);
    MoveRecord pongRecord;
    REQUIRE(pong.Mover<PathMoverComponent>(Vec3d(StartX, 0.0, 0.0), sphere, mover,
                                           [&](PathMoverComponent& path) noexcept {
                                               ConfigurePath(path, PathMoverBehaviour::PingPong);
                                               CHECK(WatchPath(path, &pongRecord));
                                           }));
    pong.fixture.Step(PastEndFrames);
    CHECK(pongRecord.reverses >= 1);
    CHECK(!pongRecord.firstHit.blockingHit);
    CHECK(NearVector(pongRecord.firstHit.traceStart, Vec3d(), 0.0));
    CHECK(NearVector(pongRecord.firstHit.traceEnd, Vec3d(), 0.0));
}

} // namespace physics_movement_collision_tests_file
