// Physics 모듈 PH9e6a 장면 시험이다(Docs/Design/PhysicsModule 9.9.5절): body별 물리 끔 — 끈 body는
// 시뮬레이션·질의에서 빠지고 다른 body가 지나가며, 켜면 돌아온다. 끈 동안 속도는 남고 힘·깨우기는
// 무시하며 속도 setter·transform은 값만 바꾼다. 끄기·켜기는 깨움·잠듦 이벤트가 없다. joint는 끝점
// body가 꺼지면 꺼지고, 끊기지 않았고 두 body가 켜졌을 때만 다시 켜진다(Chaos EnableParticle). 끈
// body에 만든 constraint는 꺼진 채 생긴다. 없는 handle은 StaleHandle이다. Jolt 구속 켜짐을 직접
// 읽으므로 Monolithic 시험(EngineTests)에서만 돈다(BuildTargets 3.8절 BD29 시험 실행 파일 예외).
#include "../Private/JoltPhysicsScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/PhysicsConstraintDesc.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>

using namespace rocks;
namespace physics_body_disable_scene_tests_file {

namespace {

constexpr float StepSeconds = 1.0f / 60.0f;
constexpr int FallSteps = 90;
constexpr int HoldSteps = 60;
constexpr int GlideSteps = 30;
// 끈 동안 매단 body가 떨어지는 step 수다(약 14 cm — 다시 켜면 Locked joint가 끌어 올린다).
constexpr int LooseSteps = 10;
constexpr uint32 TestMaxBodies = 64;
constexpr uint32 TestMaxBodyPairs = 256;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr double SphereRadius = 20.0;
constexpr double BodySpacing = 500.0; // cm(body끼리 닿지 않는 간격)
constexpr double BodyHeight = 200.0;  // cm
constexpr double DropHeight = 100.0;  // cm(끈 body 위에서 떨어뜨리는 높이)
constexpr double HangDistance = 100.0;
constexpr double ShelfHalfExtent = 100.0;
constexpr double ShelfHalfHeight = 10.0;
// 선반 위 구가 자리 잡고 잠들기에 넉넉한 step 수다(Jolt 기본 mTimeBeforeSleep 0.5초의 네 배).
constexpr int SettleSteps = 120;
constexpr double TraceHalfLength = 50.0;
constexpr double Speed = 100.0; // cm/s
constexpr double TeleportDistance = 50.0;
constexpr double ImpulseValue = 1.0e5; // kg·cm/s
constexpr double ForceValue = 1.0e7;   // kg·cm/s²
constexpr double Spin = 2.0;           // rad/s
constexpr double GrownScale = 1.5;
constexpr double FellAtLeast = 50.0;      // cm(1.5초 자유 낙하는 1000 cm 넘게)
constexpr double LooseFallAtLeast = 5.0;  // cm
constexpr double HoldTolerance = 1.0;     // cm(solver 오차)
constexpr double StillTolerance = 1.0e-3; // cm
constexpr double VelocityTolerance = 1.0e-3;
// 다시 켠 뒤 30 step 활주의 최소 이동이다(예상 50 cm의 절반 — 감쇠 없음).
constexpr double GlideAtLeast = Speed * GlideSteps * StepSeconds * 0.5;
// 한 번에 끊기는 문턱이다(매단 무게보다 훨씬 작다).
constexpr double TinyBreakThreshold = 1.0;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
// 만든 적 없는 칸 번호다(StaleHandle).
constexpr uint32 MissingIndex = 40;

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool Near(const Vec3d& value, const Vec3d& expected, double tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

Transform At(const Vec3d& translation) noexcept {
    return Transform(Quatd::Identity(), translation, Vec3d::One());
}

struct DisableScene {
    DisableScene() noexcept : falling(allocator), floating(allocator) {
        floating.enableGravity = false;
        floating.linearDamping = 0.0f;
        floating.angularDamping = 0.0f;
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    PhysicsBodyHandle Body(const Vec3d& location, const BodySettings& settings,
                           BodyMotion motion = BodyMotion::Dynamic) noexcept {
        return Body(BodyShapeElement::Sphere(SphereRadius), location, settings, motion);
    }

    PhysicsBodyHandle
    Body(const BodyShapeElement& element, const Vec3d& location, const BodySettings& settings,
         BodyMotion motion,
         CollisionEnabled collisionEnabled = CollisionEnabled::QueryAndPhysics) noexcept {
        BodyCreateDesc desc;
        desc.component = Component(++tags);
        desc.actor = desc.component;
        desc.geometry = Span<const BodyShapeElement>(&element, 1);
        desc.worldTransform.translation = location;
        desc.motion = motion;
        desc.collision.collisionEnabled = collisionEnabled;
        desc.settings = &settings;
        desc.startAwake = settings.startAwake;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // 떨어져 놓인 구 하나다(column번째 자리).
    PhysicsBodyHandle Sphere(int column, const BodySettings& settings,
                             BodyMotion motion = BodyMotion::Dynamic) noexcept {
        return Body(Location(column), settings, motion);
    }

    static Vec3d Location(int column) noexcept {
        return Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight);
    }

    static ObjectHandle Component(uint32 tag) noexcept {
        return ObjectHandle{FakeRegistry, tag, FakeGeneration};
    }

    // child 원점을 parent(null이면 월드)에 묶는다(frame = 지금 child 자리).
    PhysicsConstraintHandle Join(PhysicsBodyHandle child, PhysicsBodyHandle parent,
                                 const ConstraintBreakSettings& breaking = {}) noexcept {
        PhysicsConstraintDesc desc;
        desc.child = child;
        desc.parent = parent;
        const Vec3d pivot = Read(child).location;
        desc.parentFrame = At(parent.IsNull() ? pivot : pivot - Read(parent).location);
        desc.breaking = breaking;
        auto created = scene->CreateConstraint(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsConstraintHandle{};
    }

    bool Disabled(PhysicsBodyHandle body) noexcept {
        auto read = scene->IsBodyPhysicsDisabled(body);
        CHECK(read);
        return read && read.Value();
    }

    void SetDisabled(PhysicsBodyHandle body, bool disabled) noexcept {
        CHECK(scene->SetBodyPhysicsDisabled(body, disabled));
    }

    void Steps(int count) noexcept {
        for (int step = 0; step < count; ++step) {
            CHECK(scene->Step(StepSeconds));
        }
    }

    BodyKinematics Read(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value() : BodyKinematics{};
    }

    // at을 위아래로 지나는 line trace가 맞힌 컴포넌트다(없으면 null).
    ObjectHandle TraceThrough(const Vec3d& at) noexcept {
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
        HitResult hit;
        auto traced = scene->TraceLine(at + Vec3d(0.0, 0.0, TraceHalfLength),
                                       at - Vec3d(0.0, 0.0, TraceHalfLength), filter, {},
                                       TraceMode::First, &hit, nullptr);
        CHECK(traced);
        return traced && traced.Value() ? hit.component : ObjectHandle{};
    }

    // 켜진 Jolt 구속 수다(자유도 구속 없음 — 이 시험의 구속은 모두 joint).
    usize EnabledJoints() noexcept {
        usize count = 0;
        for (const JPH::Ref<JPH::Constraint>& constraint : scene->System().GetConstraints()) {
            if (constraint->GetEnabled()) {
                ++count;
            }
        }

        return count;
    }

    usize WakeEvents() noexcept {
        return scene->TakeWakeEvents().Size();
    }

    SystemAllocator allocator;
    BodySettings falling;
    BodySettings floating;
    UniquePtr<physics::JoltPhysicsScene> scene;
    uint32 tags = 0;
};

} // namespace

// 끈 Dynamic은 떨어지지 않고 질의에 나오지 않으며, 위에서 떨어진 body가 그 자리를 지나간다. 다시
// 켜면 질의에 나오고 떨어진다. 같은 값은 무동작 성공이다.
TEST(Physics_DisabledBodyLeavesSimulationAndQueries) {
    DisableScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle ball = world.Sphere(0, world.falling);
    const Vec3d start = world.Read(ball).location;
    CHECK(!world.Disabled(ball));
    CHECK(world.TraceThrough(start) == DisableScene::Component(1));

    world.SetDisabled(ball, true);
    CHECK(world.Disabled(ball));
    world.SetDisabled(ball, true);
    CHECK(world.Disabled(ball));
    CHECK(world.TraceThrough(start).IsNull());
    const PhysicsBodyHandle dropper =
        world.Body(start + Vec3d(0.0, 0.0, DropHeight), world.falling);
    world.Steps(FallSteps);
    CHECK(Near(world.Read(ball).location, start, StillTolerance));
    // 끈 Dynamic은 깨어 있다고 읽힌다(UE IsInstanceAwake — Chaos는 잠듦 상태를 바꾸지 않는다).
    CHECK(world.Read(ball).awake);
    // 끈 body에 막히지 않고 아래로 지나갔다.
    CHECK(world.Read(dropper).location.z < start.z - FellAtLeast);
    CHECK(world.TraceThrough(start).IsNull());

    world.SetDisabled(ball, false);
    CHECK(!world.Disabled(ball));
    world.SetDisabled(ball, false);
    CHECK(world.TraceThrough(start) == DisableScene::Component(1));
    CHECK(world.Read(ball).awake);
    world.Steps(FallSteps);
    CHECK(world.Read(ball).location.z < start.z - FellAtLeast);
}

// 끈 body에 얹혀 잠든 body는 깨어나 떨어진다(Chaos RemoveParticle이 island를 깨운다 — 공중에 잠든
// 채 남지 않는다).
TEST(Physics_DisabledBodyWakesRestingBodies) {
    DisableScene world;
    REQUIRE(world.scene);
    const Vec3d shelfAt = DisableScene::Location(0);
    const PhysicsBodyHandle shelf =
        world.Body(BodyShapeElement::Box(Vec3d(ShelfHalfExtent, ShelfHalfExtent, ShelfHalfHeight)),
                   shelfAt, world.floating, BodyMotion::Kinematic);
    const PhysicsBodyHandle resting =
        world.Body(shelfAt + Vec3d(0.0, 0.0, ShelfHalfHeight + SphereRadius), world.falling);
    // 선반 상자 안에 있지만 충돌하지 않는(질의 전용) 잠든 body다 — island가 아니라 깨지 않는다.
    BodySettings asleep(world.allocator);
    asleep.enableGravity = false;
    asleep.startAwake = false;
    const PhysicsBodyHandle ghost =
        world.Body(BodyShapeElement::Sphere(SphereRadius),
                   shelfAt + Vec3d(ShelfHalfExtent - SphereRadius, 0.0, 0.0), asleep,
                   BodyMotion::Dynamic, CollisionEnabled::QueryOnly);
    world.Steps(SettleSteps);
    REQUIRE(!world.Read(resting).awake);
    REQUIRE(!world.Read(ghost).awake);
    const double restZ = world.Read(resting).location.z;
    (void)world.WakeEvents();

    world.SetDisabled(shelf, true);
    CHECK(world.Read(resting).awake);
    CHECK(!world.Read(ghost).awake);
    // 깨움 이벤트는 깨어난 body 하나의 것이다(끈 선반은 Kinematic이라 이벤트가 없다).
    const Span<const physics::WakeEvent> events = world.scene->TakeWakeEvents();
    REQUIRE(events.Size() == 1u);
    CHECK(events[0].component == DisableScene::Component(2));
    CHECK(events[0].awake);
    world.Steps(FallSteps);
    CHECK(world.Read(resting).location.z < restZ - FellAtLeast);
    CHECK(!world.Read(ghost).awake);
}

// Static은 끄지 않는다(UE SetPhysicsDisabled는 rigid body만): 무동작 성공이고 질의에 남는다. 끄기
// 전에 쌓인 충격량·힘(한 번·고정 스텝마다)과 Kinematic 목표는 버려 다시 켠 뒤 적용되지 않는다.
TEST(Physics_DisableSkipsStaticAndDropsPending) {
    DisableScene world;
    REQUIRE(world.scene);
    const Vec3d floorAt = DisableScene::Location(0);
    const PhysicsBodyHandle floor =
        world.Body(BodyShapeElement::Box(Vec3d(ShelfHalfExtent, ShelfHalfExtent, ShelfHalfHeight)),
                   floorAt, world.floating, BodyMotion::Static);
    CHECK(world.scene->SetBodyPhysicsDisabled(floor, true));
    CHECK(!world.Disabled(floor));
    CHECK(world.TraceThrough(floorAt) == DisableScene::Component(1));

    const PhysicsBodyHandle ball = world.Sphere(1, world.floating);
    const Vec3d start = world.Read(ball).location;
    BodyForce impulse;
    impulse.kind = BodyForceKind::Impulse;
    impulse.value = Vec3d(0.0, 0.0, ImpulseValue);
    world.scene->ApplyBodyForce(ball, impulse);
    BodyForce push;
    push.kind = BodyForceKind::Force;
    push.value = Vec3d(0.0, 0.0, ForceValue);
    world.scene->ApplyBodyForce(ball, push);
    push.everyFixedStep = true;
    world.scene->ApplyBodyForce(ball, push);
    world.SetDisabled(ball, true);
    world.SetDisabled(ball, false);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(ball).location, start, StillTolerance));
    CHECK(Near(world.Read(ball).linearVelocity, Vec3d::Zero(), VelocityTolerance));

    // 목표를 준 Kinematic을 step 전에 끄면 목표가 없어진다(그 자리, 속도 0).
    const PhysicsBodyHandle mover = world.Sphere(2, world.floating, BodyMotion::Kinematic);
    const Vec3d target = DisableScene::Location(2) + Vec3d(0.0, 0.0, TeleportDistance);
    world.scene->SetBodyTransform(mover, At(target), TeleportMode::None);
    world.SetDisabled(mover, true);
    world.Steps(1);
    CHECK(Near(world.Read(mover).location, target, StillTolerance));
    CHECK(Near(world.Read(mover).linearVelocity, Vec3d::Zero(), VelocityTolerance));
    world.SetDisabled(mover, false);
    world.Steps(1);
    CHECK(Near(world.Read(mover).location, target, StillTolerance));
    CHECK(Near(world.Read(mover).linearVelocity, Vec3d::Zero(), VelocityTolerance));
}

// 끈 body에 깨우는 setter를 모두 불러도 Jolt assert가 없고(broadphase 밖 body를 깨우지 않는다)
// 시뮬레이션하지 않으며 이벤트가 없다: 충돌 응답 변경, 중력 켬, 각속도, 힘, 운동 종류 전환(깨움),
// scale 변경(형상 다시 만듦). 다시 켜면 바뀐 값(중력)으로 떨어진다.
TEST(Physics_DisabledBodyIgnoresWakingSetters) {
    DisableScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle ball = world.Sphere(0, world.floating);
    const Vec3d start = world.Read(ball).location;
    world.SetDisabled(ball, true);
    (void)world.WakeEvents();

    ResolvedCollision collision;
    collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
    collision.objectType = CollisionChannel::WorldStatic;
    world.scene->SetBodyCollision(ball, collision);
    world.scene->UpdateBodySettings(ball, world.falling, BodySettingsChange::Gravity);
    world.scene->SetBodyAngularVelocity(ball, Vec3d(0.0, 0.0, Spin), false);
    BodyForce push;
    push.kind = BodyForceKind::Force;
    push.value = Vec3d(ForceValue, 0.0, 0.0);
    world.scene->ApplyBodyForce(ball, push);
    world.scene->SetBodyMotion(ball, BodyMotion::Kinematic, true);
    world.scene->SetBodyMotion(ball, BodyMotion::Dynamic, true);
    Transform grown = At(start);
    grown.scale = Vec3d(GrownScale, GrownScale, GrownScale);
    world.scene->SetBodyTransform(ball, grown, TeleportMode::TeleportPhysics);
    world.Steps(HoldSteps);
    CHECK(world.Disabled(ball));
    CHECK(Near(world.Read(ball).location, start, StillTolerance));
    CHECK(world.WakeEvents() == 0u);
    CHECK(world.TraceThrough(start).IsNull());

    world.SetDisabled(ball, false);
    CHECK(world.TraceThrough(start) == DisableScene::Component(1));
    world.Steps(FallSteps);
    CHECK(world.Read(ball).location.z < start.z - FellAtLeast);
}

// 끈 동안 속도는 남고(다시 켜면 그 속도로 움직인다) 충격량·깨우기·재우기는 무시하며, 속도 setter와
// SetBodyTransform(None)은 값만 바꾼다(Kinematic도 목표 없이 그 자리). 끄기·켜기는 깨움·잠듦
// 이벤트가 없고 잠든 body도 켜면 깨어난다.
TEST(Physics_DisabledBodyKeepsValuesWithoutWaking) {
    DisableScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle ball = world.Sphere(0, world.floating);
    world.scene->SetBodyLinearVelocity(ball, Vec3d(Speed, 0.0, 0.0), false);
    world.Steps(1);
    (void)world.WakeEvents();

    world.SetDisabled(ball, true);
    CHECK(world.WakeEvents() == 0u);
    CHECK(Near(world.Read(ball).linearVelocity, Vec3d(Speed, 0.0, 0.0), VelocityTolerance));
    const Vec3d parked = world.Read(ball).location;
    BodyForce impulse;
    impulse.kind = BodyForceKind::Impulse;
    impulse.value = Vec3d(0.0, 0.0, ImpulseValue);
    world.scene->ApplyBodyForce(ball, impulse);
    world.scene->SetBodyAwake(ball, true);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(ball).location, parked, StillTolerance));
    CHECK(Near(world.Read(ball).linearVelocity, Vec3d(Speed, 0.0, 0.0), VelocityTolerance));
    world.scene->SetBodyAwake(ball, false);
    CHECK(world.Read(ball).awake);

    // 속도 setter는 값만 넣고 깨우지 않는다(시뮬레이션 없음). transform은 그 자리로 옮긴다.
    world.scene->SetBodyLinearVelocity(ball, Vec3d(0.0, Speed, 0.0), false);
    const Vec3d moved = parked + Vec3d(0.0, 0.0, TeleportDistance);
    world.scene->SetBodyTransform(ball, At(moved), TeleportMode::None);
    CHECK(Near(world.Read(ball).location, moved, StillTolerance));
    world.Steps(1);
    CHECK(Near(world.Read(ball).location, moved, StillTolerance));
    CHECK(world.WakeEvents() == 0u);

    world.SetDisabled(ball, false);
    CHECK(world.WakeEvents() == 0u);
    CHECK(world.Read(ball).awake);
    world.Steps(GlideSteps);
    CHECK(world.Read(ball).location.y > moved.y + GlideAtLeast);
    CHECK(Near(world.Read(ball).location.z, moved.z, StillTolerance));

    // 끈 Kinematic의 SetBodyTransform(None)은 목표 없이 그 자리이고 속도가 0이다.
    const PhysicsBodyHandle mover = world.Sphere(1, world.floating, BodyMotion::Kinematic);
    world.SetDisabled(mover, true);
    const Vec3d target = DisableScene::Location(1) + Vec3d(0.0, 0.0, TeleportDistance);
    world.scene->SetBodyTransform(mover, At(target), TeleportMode::None);
    world.Steps(1);
    CHECK(Near(world.Read(mover).location, target, StillTolerance));
    CHECK(Near(world.Read(mover).linearVelocity, Vec3d::Zero(), VelocityTolerance));
    world.SetDisabled(mover, false);
    world.Steps(1);
    CHECK(Near(world.Read(mover).location, target, StillTolerance));

    // 잠든 Dynamic도 켜면 이벤트 없이 깨어난다(Chaos EnableParticle은 island에 넣는다).
    BodySettings asleep(world.allocator);
    asleep.enableGravity = false;
    asleep.startAwake = false;
    const PhysicsBodyHandle sleeper = world.Sphere(2, asleep);
    CHECK(!world.Read(sleeper).awake);
    world.SetDisabled(sleeper, true);
    world.SetDisabled(sleeper, false);
    CHECK(world.Read(sleeper).awake);
    CHECK(world.WakeEvents() == 0u);
}

// joint 끝점 body를 끄면 joint가 꺼져 상대가 따로 움직이고, 켜면 다시 묶인다(부모·자식 모두).
TEST(Physics_DisabledBodyTurnsOffJoints) {
    DisableScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle hook = world.Sphere(0, world.floating, BodyMotion::Kinematic);
    const PhysicsBodyHandle load =
        world.Body(DisableScene::Location(0) - Vec3d(0.0, 0.0, HangDistance), world.falling);
    const Vec3d pivot = world.Read(load).location;
    const PhysicsConstraintHandle joint = world.Join(load, hook);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(load).location, pivot, HoldTolerance));
    CHECK(world.EnabledJoints() == 1u);

    for (const PhysicsBodyHandle off : {hook, load}) {
        world.SetDisabled(off, true);
        CHECK(world.EnabledJoints() == 0u);
        // 매단 body만 떨어진다(끈 쪽이 load면 제자리).
        world.Steps(LooseSteps);
        if (off == hook) {
            CHECK(world.Read(load).location.z < pivot.z - LooseFallAtLeast);
        } else {
            CHECK(Near(world.Read(load).location, pivot, HoldTolerance));
        }

        world.SetDisabled(off, false);
        CHECK(world.EnabledJoints() == 1u);
        world.Steps(HoldSteps);
        CHECK(Near(world.Read(load).location, pivot, HoldTolerance));
        CHECK(world.scene->ReadConstraint(joint).Value().attached);
    }

    world.scene->DestroyConstraint(joint);
}

// joint는 끊기지 않았고 두 body가 켜졌을 때만 켜진다: 끊긴 joint는 켜도 끊긴 채, 양쪽을 끈 뒤
// 하나만 켜면 꺼진 채다. 끈 body에 만든 constraint는 꺼진 채 생기고 켜면 켜진다.
TEST(Physics_DisabledBodyJointRules) {
    DisableScene world;
    REQUIRE(world.scene);
    ConstraintBreakSettings breaking;
    breaking.linearBreakable = true;
    breaking.linearThreshold = TinyBreakThreshold;
    const PhysicsBodyHandle fragile = world.Sphere(0, world.falling);
    const PhysicsConstraintHandle snapped = world.Join(fragile, PhysicsBodyHandle{}, breaking);
    world.Steps(1);
    REQUIRE(world.scene->ReadConstraint(snapped).Value().broken);
    CHECK(world.EnabledJoints() == 0u);
    world.SetDisabled(fragile, true);
    world.SetDisabled(fragile, false);
    CHECK(world.EnabledJoints() == 0u);
    CHECK(world.scene->ReadConstraint(snapped).Value().broken);

    const PhysicsBodyHandle first = world.Sphere(1, world.floating);
    const PhysicsBodyHandle second = world.Sphere(2, world.floating);
    const PhysicsConstraintHandle pair = world.Join(second, first);
    CHECK(world.EnabledJoints() == 1u);
    world.SetDisabled(first, true);
    world.SetDisabled(second, true);
    world.SetDisabled(first, false);
    CHECK(world.EnabledJoints() == 0u);
    world.SetDisabled(second, false);
    CHECK(world.EnabledJoints() == 1u);

    // 끈 body에 만든 constraint는 꺼진 채 생긴다(끈 body는 깨우지 않는다 — Jolt assert 없음). 다시
    // 만든 frame도 꺼진 채다.
    const PhysicsBodyHandle late = world.Sphere(3, world.falling);
    world.SetDisabled(late, true);
    const PhysicsConstraintHandle pinned = world.Join(late, PhysicsBodyHandle{});
    CHECK(world.EnabledJoints() == 1u);
    CHECK(
        world.scene->SetConstraintFrames(pinned, At(Vec3d::Zero()), At(DisableScene::Location(3))));
    CHECK(world.EnabledJoints() == 1u);
    world.SetDisabled(late, false);
    CHECK(world.EnabledJoints() == 2u);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(late).location, DisableScene::Location(3), HoldTolerance));
    for (const PhysicsConstraintHandle constraint : {snapped, pair, pinned}) {
        world.scene->DestroyConstraint(constraint);
    }
}

// 없는 handle·지운 body는 StaleHandle이다. 끈 body도 지울 수 있고 칸을 다시 쓴 body는 켜져 있다.
TEST(Physics_DisableRejectsStaleHandles) {
    DisableScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle missing{MissingIndex, FakeGeneration};
    CHECK(world.scene->SetBodyPhysicsDisabled(missing, true).Error() == ErrorCode::StaleHandle);
    CHECK(world.scene->IsBodyPhysicsDisabled(missing).Error() == ErrorCode::StaleHandle);
    CHECK(world.scene->SetBodyPhysicsDisabled(PhysicsBodyHandle{}, true).Error() ==
          ErrorCode::StaleHandle);

    const PhysicsBodyHandle ball = world.Sphere(0, world.falling);
    world.SetDisabled(ball, true);
    world.scene->DestroyBody(ball);
    CHECK(world.scene->SetBodyPhysicsDisabled(ball, false).Error() == ErrorCode::StaleHandle);
    CHECK(world.scene->IsBodyPhysicsDisabled(ball).Error() == ErrorCode::StaleHandle);
    const PhysicsBodyHandle reused = world.Sphere(0, world.falling);
    CHECK(reused.index == ball.index);
    CHECK(!world.Disabled(reused));
    CHECK(world.TraceThrough(DisableScene::Location(0)) == DisableScene::Component(2));
}

} // namespace physics_body_disable_scene_tests_file
