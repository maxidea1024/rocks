// Physics 모듈 PH8d World 시험이다(Docs/Design/PhysicsModule 8.5절): constraint 끊김 통지를
// PhysicsResults가 owner와 함께 한 번 부르고, 순서는 UE OnSyncBodies와 같으며(끊김 → 자세 반영 →
// 깨움 → hit), 통지 안에서 constraint를 지워도 되고 앞 통지가 지운 constraint는 부르지 않는다.
// World·장면 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <World/Physics/PhysicsConstraintDesc.h>

using namespace rocks;
namespace physics_constraint_break_world_tests_file {

using namespace physics_test_support;

namespace {

constexpr double ContactGap = 3.0; // cm(공이 몇 스텝 안에 바닥에 닿는다)
constexpr double ColumnX = 400.0;  // cm(body끼리 닿지 않는 간격)
constexpr int OrderSteps = 12;
constexpr double BreakBelowRatio = 0.5; // 문턱 = 무게 × 0.5 → 첫 스텝에 끊긴다
constexpr usize MaxEvents = 64;

enum class EventKind : uint8 {
    Broken,
    Wake,
    Hit,
};

// 통지·이벤트를 받은 순서대로 적는다(시험마다 Reset).
struct Recorder {
    static inline EventKind events[MaxEvents] = {};
    static inline usize count = 0;
    static inline int brokenCalls = 0;
    static inline ObjectHandle lastOwner;
    static inline bool readableInCallback = false;
    // 통지 때 자세를 읽을 컴포넌트와 읽은 z다(자세 반영 전인지 본다).
    static inline ObjectHandle watched;
    static inline double watchedZ = 0.0;
    // 통지가 지울 다른 constraint다(null이면 지우지 않는다 — 지우면 자기 constraint도 지운다).
    static inline PhysicsConstraintHandle destroyInCallback;

    static void Reset() noexcept {
        count = 0;
        brokenCalls = 0;
        lastOwner = {};
        readableInCallback = false;
        watched = {};
        watchedZ = 0.0;
        destroyInCallback = {};
    }

    static void Add(EventKind kind) noexcept {
        if (count < MaxEvents) {
            events[count++] = kind;
        }
    }

    // 처음 나온 kind의 자리다(없으면 count).
    static usize First(EventKind kind) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (events[index] == kind) {
                return index;
            }
        }

        return count;
    }
};

void RecordBroken(World& world, ObjectHandle owner, PhysicsConstraintHandle constraint) noexcept {
    Recorder::Add(EventKind::Broken);
    ++Recorder::brokenCalls;
    Recorder::lastOwner = owner;
    PhysicsScene& scene = *world.GetPhysicsScene();
    auto state = scene.ReadConstraint(constraint);
    Recorder::readableInCallback = state && state.Value().broken;
    (void)world.With<PrimitiveComponent>(Recorder::watched,
                                         [](PrimitiveComponent& primitive) noexcept {
                                             Recorder::watchedZ = primitive.WorldLocation().z;
                                             return Result<void>::Success();
                                         });
    if (!Recorder::destroyInCallback.IsNull()) {
        scene.DestroyConstraint(Recorder::destroyInCallback);
        scene.DestroyConstraint(constraint);
    }
}

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

// x·z에 구를 만든다. configure는 등록 전에 더 부른다.
template <class Configure>
ObjectHandle SpawnBall(BodyWorldFixture& fixture, double x, double z,
                       Configure&& configure) noexcept {
    return fixture.SpawnShape<SphereComponent>([&](SphereComponent& sphere) noexcept {
        (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
        (void)sphere.SetRelativeLocation(Vec3d(x, 0.0, z));
        sphere.SetSimulatePhysics(true);
        configure(sphere);
    });
}

// 컴포넌트 body를 지금 자리에서 월드에 매달고 무게의 BreakBelowRatio배 선형 문턱을 건다(첫 스텝에
// 끊긴다). owner는 그 컴포넌트, 통지는 RecordBroken이다.
PhysicsConstraintHandle HangBreakable(BodyWorldFixture& fixture, ObjectHandle component) noexcept {
    const BodyKinematics body = fixture.Kinematics(component);
    PhysicsConstraintDesc desc;
    desc.child = fixture.Body(component);
    desc.parentFrame = Transform(Quatd::Identity(), body.location, Vec3d::One());
    desc.breaking.linearBreakable = true;
    desc.breaking.linearThreshold = body.mass * -GravityZ * BreakBelowRatio;
    desc.owner = component;
    desc.onBroken = &RecordBroken;
    auto created = fixture.world->GetPhysicsScene()->CreateConstraint(desc);
    CHECK(created);
    return created ? created.Value() : PhysicsConstraintHandle{};
}

} // namespace

// 끊김 통지는 PhysicsResults가 owner와 함께 한 번 부르고, 자세 반영·깨움·hit보다 먼저다(UE
// OnSyncBodies — joint proxy를 당기며 끊김 위임, 그 뒤 PendingTransforms의 이동·깨움, 그 뒤
// DispatchEvents의 hit). 통지 안에서 constraint를 읽을 수 있고, 장면은 끊긴 constraint를 지우지
// 않는다.
TEST(PhysicsConstraint_BrokenNotifiedBeforeMoveWakeHit) {
    Recorder::Reset();
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    REQUIRE(!fixture.SpawnFloor().IsNull());
    const ObjectHandle ball =
        SpawnBall(fixture, 0.0, SphereRadius + ContactGap, [](SphereComponent& sphere) noexcept {
            sphere.SetNotifyRigidBodyCollision(true);
            (void)sphere.componentHit.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
                   WeakObjectRef<PrimitiveComponent>, Vec3d,
                   const HitResult&) noexcept { Recorder::Add(EventKind::Hit); });
        });
    const ObjectHandle sleeper =
        SpawnBall(fixture, ColumnX, DropHeight, [](SphereComponent& sphere) noexcept {
            sphere.SetEnableGravity(false);
            sphere.SetGenerateWakeEvents(true);
            (void)sphere.componentWake.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent>) noexcept { Recorder::Add(EventKind::Wake); });
        });
    const ObjectHandle hanging =
        SpawnBall(fixture, -ColumnX, DropHeight, [](SphereComponent&) noexcept {});
    REQUIRE(!ball.IsNull());
    REQUIRE(!sleeper.IsNull());
    REQUIRE(!hanging.IsNull());
    auto* physics = world.GetSubsystem<PhysicsWorldSubsystem>();
    REQUIRE(physics != nullptr);
    PhysicsScene& scene = *world.GetPhysicsScene();

    // 이벤트 없이 재우고(UE PutRigidBodyToSleep) 쌓인 결과를 비운 뒤, 힘으로 깨워 깨움 이벤트
    // 하나를 남긴다(SetBodyAwake·WakeRigidBody는 이벤트가 없다 — 7.1.19절).
    scene.SetBodyAwake(fixture.Body(sleeper), false);
    REQUIRE(physics->SimulateStep(StepSeconds));
    REQUIRE(physics->ApplyResults(world));
    Recorder::Reset();
    REQUIRE(Apply<PrimitiveComponent>(world, sleeper, [](PrimitiveComponent& sphere) noexcept {
        sphere.AddForce(Vec3d::Zero());
    }));
    const PhysicsConstraintHandle constraint = HangBreakable(fixture, hanging);
    Recorder::watched = hanging;
    const double hangingZ = fixture.ComponentPose(hanging).translation.z;

    for (int step = 0; step < OrderSteps; ++step) {
        REQUIRE(physics->SimulateStep(StepSeconds));
    }

    REQUIRE(physics->ApplyResults(world));
    REQUIRE(Recorder::count >= 3);
    CHECK(Recorder::events[0] == EventKind::Broken);
    CHECK(Recorder::brokenCalls == 1);
    CHECK(Recorder::lastOwner == hanging);
    CHECK(Recorder::readableInCallback);
    CHECK(Recorder::First(EventKind::Wake) < Recorder::First(EventKind::Hit));
    CHECK(Recorder::First(EventKind::Hit) < Recorder::count);
    // 통지 때는 아직 자세 반영 전이고(끊긴 뒤 떨어진 body의 자세가 컴포넌트에 없다) 반영 뒤에는
    // 있다.
    CHECK(Recorder::watchedZ == hangingZ);
    CHECK(fixture.ComponentPose(hanging).translation.z < hangingZ);
    auto state = scene.ReadConstraint(constraint);
    REQUIRE(state);
    CHECK(state.Value().broken);

    // 한 번만 통지한다.
    REQUIRE(physics->SimulateStep(StepSeconds));
    REQUIRE(physics->ApplyResults(world));
    CHECK(Recorder::brokenCalls == 1);
}

// 같은 스텝에 끊긴 둘 중 앞 통지(칸 번호 순)가 뒤 constraint와 자기 constraint를 지우면 뒤 통지는
// 부르지 않는다.
TEST(PhysicsConstraint_BrokenNotificationMayDestroyConstraints) {
    Recorder::Reset();
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const ObjectHandle first =
        SpawnBall(fixture, -ColumnX, DropHeight, [](SphereComponent&) noexcept {});
    const ObjectHandle second =
        SpawnBall(fixture, ColumnX, DropHeight, [](SphereComponent&) noexcept {});
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    auto* physics = world.GetSubsystem<PhysicsWorldSubsystem>();
    REQUIRE(physics != nullptr);
    const PhysicsConstraintHandle firstConstraint = HangBreakable(fixture, first);
    const PhysicsConstraintHandle secondConstraint = HangBreakable(fixture, second);
    REQUIRE(firstConstraint.index < secondConstraint.index);
    Recorder::destroyInCallback = secondConstraint;

    REQUIRE(physics->SimulateStep(StepSeconds));
    REQUIRE(physics->ApplyResults(world));
    CHECK(Recorder::brokenCalls == 1);
    CHECK(Recorder::lastOwner == first);
    CHECK(Recorder::readableInCallback);
    PhysicsScene& scene = *world.GetPhysicsScene();
    CHECK(scene.ReadConstraint(firstConstraint).Error() == ErrorCode::StaleHandle);
    CHECK(scene.ReadConstraint(secondConstraint).Error() == ErrorCode::StaleHandle);
}

} // namespace physics_constraint_break_world_tests_file
