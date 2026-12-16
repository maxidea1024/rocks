// WorldSettings WT5c 시험이다(Docs/Design/WorldSettings 3.4.4·3.4.6절): Actor 판정(KillZ 아래
// FellOutOfWorld, 경계 검사 끔 — 필드·CVar, root 없음, 파괴 대기, 경계 밖), 발사체·경로 이동의 자기
// 판정(Tick 시작·막는 hit, checkIfStillInWorld, 경계 밖 StopSimulating), 물리 결과 반영 뒤 판정
// (body 여럿인 Actor도 한 번). World·컴포넌트 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/PathMoverComponent.generated.h>
#include <World/Movement/PathMoverComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/SphereComponent.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSettingsValues.h>

using namespace rocks;
namespace physics_kill_z_tests_file {

using namespace physics_test_support;

namespace {

// 설정 문맥(CVar world.bounds.disable_checks)을 만들려고 얹는 profile 층이다. 시험 형상은 모두
// 이 profile(막음)을 쓴다.
constexpr const char* KillZProfileLayer = R"({ "Collision": { "profiles": [
    { "name": "KillZBlock", "collisionEnabled": "QueryAndPhysics",
      "objectTypeName": "WorldStatic" } ] } })";
constexpr StringView KillZProfile = "KillZBlock";
constexpr StringView DisableChecksName = "world.bounds.disable_checks";
constexpr double TestKillZ = -100.0;
constexpr double BelowKillZ = -200.0;
constexpr double BoxHalf = 10.0;
// 월드 경계 밖 거리(cm — HalfWorldMax보다 1 km 멀다)와 경계 안쪽 거리다.
constexpr double OutsideDistance = HalfWorldMax + 100000.0;
constexpr double InsideDistance = HalfWorldMax - 100000.0;
constexpr double ShotRadius = 10.0;
constexpr double ShotSpeed = 600.0;
// 막는 hit 판정: 바닥 윗면 −50에 반경 10 구가 닿으면 중심 z −40이다. KillZ −30은 시작 z 20보다
// 아래고 닿은 자리보다 위다. 한 프레임 100 cm(6000 cm/s)로 첫 프레임에 바닥에 닿는다.
constexpr double HitFloorTop = -50.0;
constexpr double HitKillZ = -30.0;
constexpr double HitStartZ = 20.0;
constexpr double HitDropSpeed = 6000.0;
// 경로 이동은 0.1초(최소 시간 — 6 프레임)에 400 cm 내려가 한 프레임 약 67 cm로 첫 프레임에
// 바닥(60 cm 아래)에 닿는다.
constexpr double PathDrop = 400.0;
constexpr float PathDropSeconds = PathMoverComponent::MinDuration;
// 떨어지는 body가 KillZ −100을 지날 만큼(약 27 프레임)보다 넉넉한 프레임이다.
constexpr int FallFrames = 60;

// FellOutOfWorld·OutsideWorldBounds 호출을 세는 Actor다. keepOnOutside·keepOnFell이면 파괴하지
// 않아 뒤 상태를 보거나 한 프레임 안의 호출 수를 셀 수 있다(기록은 시험 하나 안에서만 쓴다).
class KillZActor final : public Actor {
    ROCKS_NATIVE_TYPE(KillZActor, Actor, 0x6d2f84c1a9e35b07ull, 0x93a1e6d04f7b28c5ull)

public:
    explicit KillZActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void FellOutOfWorld() noexcept override {
        ++fell;
        if (!keepOnFell) {
            Actor::FellOutOfWorld();
        }
    }

    void OutsideWorldBounds() noexcept override {
        ++outside;
        if (!keepOnOutside) {
            Actor::OutsideWorldBounds();
        }
    }

    static void Reset() noexcept {
        fell = 0;
        outside = 0;
        keepOnOutside = false;
        keepOnFell = false;
    }

    static inline int fell = 0;
    static inline int outside = 0;
    static inline bool keepOnOutside = false;
    static inline bool keepOnFell = false;
};

// 경계 밖 Warning 수를 센다.
class BoundsWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (StringView(event.message)
                .Contains("is outside the world bounds", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 설정 문맥과 기록 Actor 클래스를 둔 시작한 World다. 경계 CVar는 World::Initialize가 직접 만든
// 문맥에도 등록한다(3.4.4절 — 등록 없이 판정이 읽어도 Fatal이 아님을 함께 본다).
struct KillZWorld {
    explicit KillZWorld(bool withPhysics = true) noexcept
        : fixture(withPhysics, WorldKind::Game, nullptr, KillZProfileLayer) {
        auto token = RegisterNativeClass<KillZActor>(fixture.types);
        registered = token.IsOk();
        if (token) {
            actorToken = token.Value();
        }

        KillZActor::Reset();
        started = fixture.registered && registered && fixture.world &&
                  fixture.world->Initialize().IsOk() && fixture.world->BeginPlay().IsOk();
    }

    ~KillZWorld() {
        if (fixture.world) {
            (void)fixture.world->Shutdown();
        }

        if (registered) {
            CHECK(fixture.types.Unregister(actorToken).IsOk());
        }

        KillZActor::Reset();
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    // killZ·enableWorldBoundsChecks를 쓰고 바로 다시 읽는다.
    bool SetKillZ(double killZ, bool checks = true) noexcept {
        auto written =
            GetWorld().WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
                settings.killZ = killZ;
                settings.enableWorldBoundsChecks = checks;
            });
        GetWorld().RefreshWorldSettingsValues();
        return written.IsOk();
    }

    // CVar world.bounds.disable_checks를 Session 층에 쓴다.
    bool DisableChecks(bool disable) noexcept {
        config::ConfigContext& context = fixture.settingsFixture.Context();
        return context
                   .AddAssignment(config::ConfigLayer::Session, "test", DisableChecksName,
                                  disable ? "true" : "false")
                   .IsOk() &&
               context.Sync().IsOk();
    }

    // 반폭 10 상자 하나를 root로 가진 기록 Actor를 at에 둔다. simulate면 중력 없이 시뮬레이션한다
    // (gravity면 중력도 받는다).
    ObjectHandle Box(const Vec3d& at, ObjectHandle* component = nullptr, bool simulate = false,
                     bool gravity = false) noexcept {
        const ObjectHandle box =
            fixture.SpawnShapeOn<KillZActor, BoxComponent>([&](BoxComponent& shape) noexcept {
                (void)shape.SetCollisionProfileName(KillZProfile);
                (void)shape.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
                (void)shape.SetRelativeLocation(at);
                if (simulate) {
                    shape.SetEnableGravity(gravity);
                    shape.SetSimulatePhysics(true);
                }
            });
        if (component != nullptr) {
            *component = box;
        }

        const ObjectHandle owner = OwnerOf(box);
        return MakeRoot(owner, box) ? owner : ObjectHandle{};
    }

    // component를 owner의 root로 둔다(AddComponent는 root를 정하지 않는다 — 판정은 root를 본다).
    bool MakeRoot(ObjectHandle owner, ObjectHandle component) noexcept {
        return GetWorld()
            .With<Actor>(
                owner,
                [component](Actor& actor) noexcept { return actor.SetRootComponent(component); })
            .IsOk();
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        auto owner = GetWorld().With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    // 구(root)와 이동 컴포넌트 T를 가진 기록 Actor다. configure는 등록 전에 부른다.
    template <class T, class Configure>
    ObjectHandle Mover(const Vec3d& at, ObjectHandle& movement, Configure&& configure) noexcept {
        World& world = GetWorld();
        auto actor = world.SpawnActorDeferred<KillZActor>();
        if (!actor) {
            return {};
        }

        auto sphere = world.AddComponent<SphereComponent>(actor.Value());
        auto mover = world.AddComponent<T>(actor.Value());
        if (!sphere || !mover) {
            return {};
        }

        (void)world.With<SphereComponent>(sphere.Value(), [&](SphereComponent& shape) noexcept {
            (void)shape.SetCollisionProfileName(KillZProfile);
            (void)shape.SetSphereRadius(static_cast<float>(ShotRadius));
            (void)shape.SetRelativeLocation(at);
        });
        auto set = world.With<T>(mover.Value(), [&](T& value) noexcept {
            value.SetAutoRegisterUpdatedComponent(false);
            configure(value);
            return value.SetUpdatedComponent(sphere.Value());
        });
        if (!set || !MakeRoot(actor.Value(), sphere.Value()) ||
            !world.FinishSpawning(actor.Value())) {
            return {};
        }

        movement = mover.Value();
        return actor.Value();
    }

    // 윗면이 top인 정적 바닥이다.
    ObjectHandle Floor(double top) noexcept {
        return fixture.SpawnShape<BoxComponent>([&](BoxComponent& floor) noexcept {
            floor.SetMobility(ComponentMobility::Static);
            (void)floor.SetCollisionProfileName(KillZProfile);
            (void)floor.SetBoxExtent(Vec3d(FloorHalfExtent, FloorHalfExtent, FloorHalfThickness));
            (void)floor.SetRelativeLocation(Vec3d(0.0, 0.0, top - FloorHalfThickness));
        });
    }

    BodyWorldFixture fixture;
    TypeRegistrationToken actorToken;
    bool registered = false;
    bool started = false;
};

// actor의 CheckStillInWorld 결과다(빌리기 실패는 거짓).
bool StillInWorld(World& world, ObjectHandle actor) noexcept {
    auto checked =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.CheckStillInWorld(); });
    return checked && checked.Value();
}

// 파괴 대기거나 이미 정리됐다.
bool Gone(World& world, ObjectHandle actor) noexcept {
    return !world.With<Actor>(actor, [](Actor&) noexcept {}).IsOk() ||
           world.IsPendingDestroy(actor);
}

bool Hidden(World& world, ObjectHandle actor) noexcept {
    auto hidden = world.With<Actor>(actor, [](Actor& value) noexcept { return value.IsHidden(); });
    return hidden && hidden.Value();
}

bool Simulating(World& world, ObjectHandle box) noexcept {
    auto simulating = world.With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { return value.GetBodySettings().simulatePhysics; });
    return simulating && simulating.Value();
}

void ConfigureDrop(PathMoverComponent& path, double drop) noexcept {
    CHECK(path.AddControlPoint(Vec3d(), true));
    CHECK(path.AddControlPoint(Vec3d(0.0, 0.0, -drop), true));
    CHECK(path.SetDuration(PathDropSeconds));
    CHECK(path.SetBehaviour(PathMoverBehaviour::OneShot));
}

} // namespace

// 3.4.4절 Actor 판정: KillZ 위는 참, 아래는 FellOutOfWorld(시뮬레이션 끔·숨김·충돌 끔·파괴)와
// 거짓, 파괴 대기면 hook 없이 거짓이다.
TEST(KillZ_ActorBelowKillZFallsOut) {
    KillZWorld scene;
    REQUIRE(scene.started);
    World& world = scene.GetWorld();
    REQUIRE(scene.SetKillZ(TestKillZ));
    ObjectHandle box;
    const ObjectHandle actor = scene.Box(Vec3d(), &box, true);
    REQUIRE(!actor.IsNull());
    CHECK(Simulating(world, box));
    CHECK(StillInWorld(world, actor));
    CHECK(KillZActor::fell == 0);

    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, BelowKillZ));
    }));
    CHECK(!StillInWorld(world, actor));
    CHECK(KillZActor::fell == 1 && KillZActor::outside == 0);
    CHECK(world.IsPendingDestroy(actor));
    CHECK(Hidden(world, actor));
    CHECK(!world.IsActorCollisionEnabled(actor));
    CHECK(!Simulating(world, box));
    // 파괴 대기는 1항에서 끝난다.
    CHECK(!StillInWorld(world, actor));
    CHECK(KillZActor::fell == 1);
}

// 3.4.4절: 경계 검사 끔(필드 enableWorldBoundsChecks·CVar world.bounds.disable_checks 각각)이면
// 참, root 없는 Actor는 KillZ가 위에 있어도 참이다.
TEST(KillZ_ChecksOffAndRootless) {
    KillZWorld scene;
    REQUIRE(scene.started);
    World& world = scene.GetWorld();
    CHECK(world.AreWorldBoundsChecksEnabled());
    const ObjectHandle actor = scene.Box(Vec3d(0.0, 0.0, BelowKillZ));
    REQUIRE(!actor.IsNull());

    REQUIRE(scene.SetKillZ(TestKillZ, false));
    CHECK(!world.AreWorldBoundsChecksEnabled());
    CHECK(StillInWorld(world, actor));
    REQUIRE(scene.SetKillZ(TestKillZ, true));
    REQUIRE(scene.DisableChecks(true));
    CHECK(!world.AreWorldBoundsChecksEnabled());
    CHECK(StillInWorld(world, actor));
    CHECK(KillZActor::fell == 0 && !world.IsPendingDestroy(actor));
    REQUIRE(scene.DisableChecks(false));
    CHECK(world.AreWorldBoundsChecksEnabled());

    auto bare = world.SpawnActor<KillZActor>();
    REQUIRE(bare);
    REQUIRE(scene.SetKillZ(-TestKillZ));
    CHECK(StillInWorld(world, bare.Value()));
    CHECK(KillZActor::fell == 0);
    CHECK(!StillInWorld(world, actor));
    CHECK(KillZActor::fell == 1);
}

// 3.4.4절 5항: root 경계가 어느 축이든 ±HalfWorldMax를 넘으면 Warning 한 번 → OutsideWorldBounds →
// 충돌 끔 → 시뮬레이션 끔 → 거짓이다. 기본 OutsideWorldBounds는 파괴한다. 경계 안은 참이다.
TEST(KillZ_OutsideWorldBounds) {
    BoundsWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    // 큰 좌표는 물리 장면 없이 본다(시뮬레이션 끔은 필드 값으로 본다).
    KillZWorld scene(false);
    REQUIRE(scene.started);
    World& world = scene.GetWorld();
    KillZActor::keepOnOutside = true;
    ObjectHandle box;
    const ObjectHandle kept = scene.Box(Vec3d(OutsideDistance, 0.0, 0.0), &box, true);
    REQUIRE(!kept.IsNull());
    CHECK(!StillInWorld(world, kept));
    CHECK(KillZActor::outside == 1 && KillZActor::fell == 0);
    CHECK(!world.IsActorCollisionEnabled(kept));
    CHECK(!Simulating(world, box));
    CHECK(!world.IsPendingDestroy(kept));
    (void)logs.Pump();
    CHECK(warnings.count == 1u);

    KillZActor::keepOnOutside = false;
    const ObjectHandle outsides[] = {scene.Box(Vec3d(-OutsideDistance, 0.0, 0.0)),
                                     scene.Box(Vec3d(0.0, OutsideDistance, 0.0)),
                                     scene.Box(Vec3d(0.0, 0.0, OutsideDistance))};
    for (const ObjectHandle actor : outsides) {
        REQUIRE(!actor.IsNull());
        CHECK(!StillInWorld(world, actor));
        CHECK(world.IsPendingDestroy(actor));
    }

    CHECK(KillZActor::outside == 4);
    const ObjectHandle inside = scene.Box(Vec3d(InsideDistance, InsideDistance, InsideDistance));
    REQUIRE(!inside.IsNull());
    CHECK(StillInWorld(world, inside));
    CHECK(KillZActor::outside == 4);
    (void)logs.Pump();
    CHECK(warnings.count == 4u);
}

// 3.4.4절 발사체: Tick 시작 판정(KillZ 아래 소유 Actor FellOutOfWorld)과 막는 hit 처리 시작 판정
// (Tick 시작은 KillZ 위, 바닥에 닿은 자리는 아래 — 멈추지 않고 소유가 떨어진다). KillZ가 닿은 자리
// 아래면 바닥에서 멈춘다(대조).
TEST(KillZ_ProjectileTickStartAndHit) {
    {
        KillZWorld scene;
        REQUIRE(scene.started);
        World& world = scene.GetWorld();
        REQUIRE(scene.SetKillZ(TestKillZ));
        ObjectHandle shot;
        const ObjectHandle actor = scene.Mover<ProjectileMovementComponent>(
            Vec3d(0.0, 0.0, BelowKillZ), shot, [](ProjectileMovementComponent& p) noexcept {
                CHECK(p.SetVelocity(Vec3d(ShotSpeed, 0.0, 0.0)));
            });
        REQUIRE(!actor.IsNull());
        scene.fixture.Step(1);
        CHECK(KillZActor::fell == 1);
        CHECK(Gone(world, actor));
    }

    for (const double killZ : {HitKillZ, TestKillZ}) {
        KillZWorld scene;
        REQUIRE(scene.started);
        World& world = scene.GetWorld();
        REQUIRE(!scene.Floor(HitFloorTop).IsNull());
        REQUIRE(scene.SetKillZ(killZ));
        ObjectHandle shot;
        const ObjectHandle actor = scene.Mover<ProjectileMovementComponent>(
            Vec3d(0.0, 0.0, HitStartZ), shot, [](ProjectileMovementComponent& p) noexcept {
                CHECK(p.SetVelocity(Vec3d(0.0, 0.0, -HitDropSpeed)));
            });
        REQUIRE(!actor.IsNull());
        scene.fixture.Step(1);
        if (killZ == HitKillZ) {
            CHECK(KillZActor::fell == 1);
            CHECK(Gone(world, actor));
        } else {
            CHECK(KillZActor::fell == 0);
            CHECK(!Gone(world, actor));
            auto stopped = world.With<ProjectileMovementComponent>(
                shot,
                [](ProjectileMovementComponent& p) noexcept { return p.HasStoppedSimulation(); });
            CHECK(stopped && stopped.Value());
        }
    }
}

// 3.4.4절 경로 이동: Tick 시작·벽 충돌 처리 시작 판정, checkIfStillInWorld가 거짓이면 판정하지
// 않는다.
TEST(KillZ_PathMoverTickStartHitAndOptOut) {
    for (const bool check : {true, false}) {
        KillZWorld scene;
        REQUIRE(scene.started);
        World& world = scene.GetWorld();
        REQUIRE(scene.SetKillZ(TestKillZ));
        ObjectHandle mover;
        const ObjectHandle actor = scene.Mover<PathMoverComponent>(
            Vec3d(0.0, 0.0, BelowKillZ), mover, [check](PathMoverComponent& path) noexcept {
                ConfigureDrop(path, PathDrop);
                path.SetCheckIfStillInWorld(check);
            });
        REQUIRE(!actor.IsNull());
        scene.fixture.Step(1);
        CHECK(KillZActor::fell == (check ? 1 : 0));
        CHECK(Gone(world, actor) == check);
    }

    KillZWorld scene;
    REQUIRE(scene.started);
    World& world = scene.GetWorld();
    REQUIRE(!scene.Floor(HitFloorTop).IsNull());
    REQUIRE(scene.SetKillZ(HitKillZ));
    ObjectHandle mover;
    const ObjectHandle actor = scene.Mover<PathMoverComponent>(
        Vec3d(0.0, 0.0, HitStartZ), mover,
        [](PathMoverComponent& path) noexcept { ConfigureDrop(path, PathDrop); });
    REQUIRE(!actor.IsNull());
    scene.fixture.Step(1);
    CHECK(KillZActor::fell == 1);
    CHECK(Gone(world, actor));
}

// 3.4.4절 6항: 대상 경계가 월드 밖이면 Warning·소유 Actor OutsideWorldBounds·충돌 끔과 자기
// StopSimulating(발사체·경로 이동 각각 정지 알림 한 번)이다.
TEST(KillZ_MoversOutsideWorldBoundsStop) {
    BoundsWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    static int shotStops = 0;
    static int pathStops = 0;
    shotStops = 0;
    pathStops = 0;
    KillZWorld scene(false);
    REQUIRE(scene.started);
    World& world = scene.GetWorld();
    KillZActor::keepOnOutside = true;
    ObjectHandle shot;
    const ObjectHandle shooter = scene.Mover<ProjectileMovementComponent>(
        Vec3d(OutsideDistance, 0.0, 0.0), shot, [](ProjectileMovementComponent& p) noexcept {
            CHECK(p.SetVelocity(Vec3d(ShotSpeed, 0.0, 0.0)));
            CHECK(p.projectileStopped.TryAddLambda([](const HitResult&) noexcept { ++shotStops; }));
        });
    ObjectHandle mover;
    const ObjectHandle walker = scene.Mover<PathMoverComponent>(
        Vec3d(0.0, OutsideDistance, 0.0), mover, [](PathMoverComponent& path) noexcept {
            ConfigureDrop(path, PathDrop);
            CHECK(path.pathStopped.TryAddLambda(
                [](const HitResult&, float) noexcept { ++pathStops; }));
        });
    REQUIRE(!shooter.IsNull() && !walker.IsNull());
    scene.fixture.Step(2);
    CHECK(KillZActor::outside == 2 && KillZActor::fell == 0);
    CHECK(shotStops == 1 && pathStops == 1);
    (void)logs.Pump();
    CHECK(warnings.count == 2u);
    CHECK(!world.IsActorCollisionEnabled(shooter) && !world.IsActorCollisionEnabled(walker));
    auto stopped = world.With<ProjectileMovementComponent>(
        shot, [](ProjectileMovementComponent& p) noexcept { return p.HasStoppedSimulation(); });
    CHECK(stopped && stopped.Value());
    auto released = world.With<PathMoverComponent>(
        mover, [](PathMoverComponent& path) noexcept { return path.UpdatedComponent().IsNull(); });
    CHECK(released && released.Value());
}

// 3.4.4절 물리 body: 결과를 받은 body의 소유 Actor를 결과 반영 뒤 본다. 따로 움직이는 body 둘을
// 가진 Actor도 한 프레임에 한 번만 본다(파괴하지 않는 기록으로 센다 — 중복이면 둘). KillZ 위에서
// 떨어지는 동안은 부르지 않는다.
TEST(KillZ_PhysicsBodiesFallOutOnce) {
    KillZWorld scene;
    REQUIRE(scene.started);
    World& world = scene.GetWorld();
    REQUIRE(scene.SetKillZ(TestKillZ));
    KillZActor::keepOnFell = true;
    auto actor = world.SpawnActorDeferred<KillZActor>();
    REQUIRE(actor);
    ObjectHandle boxes[2];
    usize made = 0;
    for (const double x : {0.0, BoxHalf * 5.0}) {
        auto box = world.AddComponent<BoxComponent>(actor.Value());
        REQUIRE(box);
        REQUIRE(world.With<BoxComponent>(box.Value(), [x](BoxComponent& shape) noexcept {
            (void)shape.SetCollisionProfileName(KillZProfile);
            (void)shape.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
            (void)shape.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
            shape.SetSimulatePhysics(true);
        }));
        if (x == 0.0) {
            REQUIRE(scene.MakeRoot(actor.Value(), box.Value()));
        }

        boxes[made++] = box.Value();
    }

    REQUIRE(world.FinishSpawning(actor.Value()));
    // 두 body는 따로다(weld되지 않았다).
    const PhysicsBodyHandle first = scene.fixture.Body(boxes[0]);
    const PhysicsBodyHandle second = scene.fixture.Body(boxes[1]);
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK(!(first == second));
    int frames = 0;
    while (KillZActor::fell == 0 && frames < FallFrames) {
        scene.fixture.Step(1);
        ++frames;
    }

    CHECK(frames > 1);
    CHECK(KillZActor::fell == 1);
    CHECK(!Gone(world, actor.Value()));
}

} // namespace physics_kill_z_tests_file
