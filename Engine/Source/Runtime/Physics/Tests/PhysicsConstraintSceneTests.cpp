// Physics 모듈 PH8b 장면 시험이다(Docs/Design/PhysicsModule 8장): constraint 생성·파괴, 선형 축
// Locked·Limited·Free와 강등·승격, UE 축 정의(Twist X·Swing1 Z·Swing2 Y)와 상대 각도 읽기, 자식
// null frame 교환·frame 위치, 충돌 끔 쌍(쉬고 있는 접촉·같은 쌍 여럿·칸 재사용), body 삭제 뒤
// 떨어짐, 질량 중심 이동 뒤 같은 월드 frame, 생성 깨움, 오류 표. Jolt 구속 수를 직접 읽으므로
// Monolithic 시험(EngineTests)에서만 돈다(BuildTargets 3.8절 BD29 시험 실행 파일 예외).
#include "../Private/JoltPhysicsScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/PhysicsConstraintDesc.h>

using namespace rocks;
namespace physics_constraint_scene_tests_file {

namespace {

constexpr double StepSeconds = 1.0 / 60.0;
constexpr int HoldSteps = 60;
constexpr int SpinSteps = 30;
constexpr int FallSteps = 90;
constexpr uint32 TestMaxBodies = 64;
constexpr uint32 TestMaxBodyPairs = 256;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr double SphereRadius = 20.0;
constexpr double BodySpacing = 500.0;  // cm(body끼리 닿지 않는 간격)
constexpr double BodyHeight = 200.0;   // cm
constexpr double Spin = 2.0;           // rad/s
constexpr double HoldTolerance = 0.5;  // cm(solver 오차)
constexpr double SpinTolerance = 0.05; // rad/s
constexpr double KeptSpinAtLeast = Spin * 0.5;
constexpr double FellAtLeast = 50.0; // cm(1.5초 자유 낙하는 1000 cm 넘게)
constexpr double LimitedDrop = 50.0; // cm
constexpr double LimitedDropTolerance = 2.0;
// UE RB_MinSizeToLockDOF(0.1 cm)보다 작은 한계다(Locked 승격).
constexpr double TinyLinearLimit = 0.05;
// UE 각 하한(0.01 rad ≈ 0.57°)보다 작은 hard 한계다(Locked 승격).
constexpr double TinyAngleDegrees = 0.1;
constexpr double TwistLimitDegrees = 30.0;
constexpr double TwistLimitTolerance = 0.03;  // rad
constexpr double LockedAngleTolerance = 0.01; // rad
constexpr double PivotOffset = 100.0;         // cm
constexpr double FloorHalfExtent = 500.0;
constexpr double FloorHalfThickness = 50.0;
constexpr double RestTolerance = 3.0; // cm(Jolt 침투 여유)
constexpr double CenterShift = 50.0;  // cm
constexpr double BoxHalfExtent = 20.0;
constexpr double InvalidAngleDegrees = 200.0;
constexpr double InvalidRestitution = 1.5;
// Jolt float로 넘기면 무한이 되는 값이다(검증이 거부해야 한다).
constexpr double InvalidHugeValue = 1.0e300;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
// 알려지지 않은 운동 방식 값이다(Locked 다음 — 검증이 거부해야 한다).
constexpr ConstraintMotion UnknownMotion = static_cast<ConstraintMotion>(7);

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

Transform At(const Vec3d& translation) noexcept {
    return Transform(Quatd::Identity(), translation, Vec3d::One());
}

struct ConstraintScene {
    ConstraintScene() noexcept : falling(allocator), floating(allocator) {
        floating.enableGravity = false;
        floating.linearDamping = 0.0f;
        floating.angularDamping = 0.0f;
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    PhysicsBodyHandle Body(const BodyShapeElement& element, const Vec3d& location,
                           const BodySettings& settings,
                           BodyMotion motion = BodyMotion::Dynamic) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = Span<const BodyShapeElement>(&element, 1);
        desc.worldTransform.translation = location;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // 떨어져 놓인 구 하나다(column번째 자리).
    PhysicsBodyHandle Sphere(int column, const BodySettings& settings,
                             BodyMotion motion = BodyMotion::Dynamic) noexcept {
        return Body(BodyShapeElement::Sphere(SphereRadius), Location(column), settings, motion);
    }

    static Vec3d Location(int column) noexcept {
        return Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight);
    }

    // body를 지금 자리에서 월드에 묶는다(frame = body 원점).
    PhysicsConstraintHandle Anchor(PhysicsBodyHandle body,
                                   const ConstraintLimits& limits) noexcept {
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.parentFrame = At(Read(body).location);
        desc.limits = limits;
        auto created = scene->CreateConstraint(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsConstraintHandle{};
    }

    void Steps(int count) noexcept {
        for (int step = 0; step < count; ++step) {
            CHECK(scene->Step(static_cast<float>(StepSeconds)));
        }
    }

    BodyKinematics Read(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value() : BodyKinematics{};
    }

    ConstraintState State(PhysicsConstraintHandle constraint) noexcept {
        auto read = scene->ReadConstraint(constraint);
        CHECK(read);
        return read ? read.Value() : ConstraintState{};
    }

    usize JoltConstraints() noexcept {
        return scene->System().GetConstraints().size();
    }

    SystemAllocator allocator;
    BodySettings falling;
    BodySettings floating;
    UniquePtr<physics::JoltPhysicsScene> scene;
    uint32 tags = 0;
};

ConstraintLimits LinearZ(ConstraintMotion motion, double limit) noexcept {
    ConstraintLimits limits;
    limits.linearZ = motion;
    limits.linearLimit = limit;
    return limits;
}

} // namespace

// 기본 한계(선형 Locked, 각 Free)는 중력을 이기고 제자리에 둔다. Jolt 구속 하나가 생기고 지우면
// 없다.
TEST(Physics_ConstraintLockedHoldsAgainstGravity) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0, world.falling);
    const Vec3d start = world.Read(body).location;
    const PhysicsConstraintHandle constraint = world.Anchor(body, ConstraintLimits{});
    CHECK(world.JoltConstraints() == 1);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(body).location.z, start.z, HoldTolerance));
    CHECK(world.State(constraint).attached);

    world.scene->DestroyConstraint(constraint);
    CHECK(world.JoltConstraints() == 0);
    CHECK(world.scene->ReadConstraint(constraint).Error() == ErrorCode::StaleHandle);
    // 지운 칸을 다시 쓰면 세대가 달라 옛 handle은 계속 낡았다.
    const PhysicsConstraintHandle again = world.Anchor(body, ConstraintLimits{});
    CHECK(again.index == constraint.index);
    CHECK(again.generation != constraint.generation);
    CHECK(world.scene->ReadConstraint(constraint).Error() == ErrorCode::StaleHandle);
    world.scene->DestroyConstraint(again);
}

// Z축만 Free면 떨어지고, Limited 50 cm면 50 cm 아래에서 멈추고 X·Y는 그대로다. 0.1 cm보다 작은
// 한계는 Locked로 오르고, stiffness·damping이 0인 soft 한계는 Free로 내린다(UE ConstraintTypes
// 강등·승격).
TEST(Physics_ConstraintLinearMotionAndPromotion) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle free = world.Sphere(0, world.falling);
    const PhysicsBodyHandle limited = world.Sphere(1, world.falling);
    const PhysicsBodyHandle tiny = world.Sphere(2, world.falling);
    const PhysicsBodyHandle skipped = world.Sphere(3, world.falling);
    world.Anchor(free, LinearZ(ConstraintMotion::Free, 0.0));
    world.Anchor(limited, LinearZ(ConstraintMotion::Limited, LimitedDrop));
    world.Anchor(tiny, LinearZ(ConstraintMotion::Limited, TinyLinearLimit));
    ConstraintLimits soft = LinearZ(ConstraintMotion::Limited, LimitedDrop);
    soft.linearSoft = ConstraintSoftLimit{true, 0.0, 0.0, 0.0};
    world.Anchor(skipped, soft);
    world.Steps(FallSteps);

    CHECK(world.Read(free).location.z < BodyHeight - FellAtLeast);
    const Vec3d stopped = world.Read(limited).location;
    CHECK(Near(stopped.z, BodyHeight - LimitedDrop, LimitedDropTolerance));
    CHECK(Near(stopped.x, ConstraintScene::Location(1).x, HoldTolerance));
    CHECK(Near(stopped.y, 0.0, HoldTolerance));
    CHECK(Near(world.Read(tiny).location.z, BodyHeight, HoldTolerance));
    CHECK(world.Read(skipped).location.z < BodyHeight - LimitedDrop - FellAtLeast);
}

// 선형 soft 한계의 spring은 Limited 축에만 걸린다: Z가 Locked이고 X가 soft Limited여도 Z는 중력에
// 밀리지 않는다(Jolt는 고정 축에도 spring을 걸고 점 구속을 끈다 — 8.4절).
TEST(Physics_ConstraintSoftLinearKeepsLockedAxesHard) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0, world.falling);
    ConstraintLimits limits;
    limits.linearX = ConstraintMotion::Limited;
    limits.linearLimit = LimitedDrop;
    limits.linearSoft = ConstraintSoftLimit{true, DefaultConstraintSoftStiffness,
                                            DefaultConstraintSoftDamping, 0.0};
    world.Anchor(body, limits);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(body).location.z, BodyHeight, HoldTolerance));
}

// UE 축 정의: Twist = frame X축 회전, Swing1 = Z축 회전, Swing2 = Y축 회전이다. Locked 축의 회전은
// 멈추고 Free 축의 회전은 남는다(frame·body가 항등이라 frame 축 = 월드 축).
TEST(Physics_ConstraintAngularAxesFollowUe) {
    ConstraintScene world;
    REQUIRE(world.scene);
    struct Case {
        ConstraintMotion twist;
        ConstraintMotion swing1;
        ConstraintMotion swing2;
        Vec3d spin;
        bool stops;
    };
    const Case cases[] = {
        {ConstraintMotion::Locked, ConstraintMotion::Free, ConstraintMotion::Free,
         Vec3d(Spin, 0.0, 0.0), true},
        {ConstraintMotion::Free, ConstraintMotion::Locked, ConstraintMotion::Free,
         Vec3d(0.0, 0.0, Spin), true},
        {ConstraintMotion::Free, ConstraintMotion::Free, ConstraintMotion::Locked,
         Vec3d(0.0, Spin, 0.0), true},
        {ConstraintMotion::Free, ConstraintMotion::Locked, ConstraintMotion::Locked,
         Vec3d(Spin, 0.0, 0.0), false},
        {ConstraintMotion::Locked, ConstraintMotion::Free, ConstraintMotion::Locked,
         Vec3d(0.0, 0.0, Spin), false},
        {ConstraintMotion::Locked, ConstraintMotion::Locked, ConstraintMotion::Free,
         Vec3d(0.0, Spin, 0.0), false},
    };
    PhysicsBodyHandle bodies[sizeof(cases) / sizeof(cases[0])];
    int column = 0;
    for (const Case& test : cases) {
        const PhysicsBodyHandle body = world.Sphere(column, world.floating);
        ConstraintLimits limits;
        limits.twist = test.twist;
        limits.swing1 = test.swing1;
        limits.swing2 = test.swing2;
        world.Anchor(body, limits);
        world.scene->SetBodyAngularVelocity(body, test.spin, false);
        bodies[column++] = body;
    }

    world.Steps(SpinSteps);
    for (int index = 0; index < column; ++index) {
        const Vec3d spin = world.Read(bodies[index]).angularVelocityRadians;
        const double along = cases[index].spin.x != 0.0   ? spin.x
                             : cases[index].spin.y != 0.0 ? spin.y
                                                          : spin.z;
        if (cases[index].stops) {
            CHECK(math::Abs(along) < SpinTolerance);
        } else {
            CHECK(along > KeptSpinAtLeast);
        }
    }
}

// hard twist 한계 30°에서 X축으로 돌리면 30°에서 멈추고 ReadConstraint가 양의 twist와 0 swing을
// 준다. 0.01 rad보다 작은 hard 한계는 Locked다. 기본 soft twist(UE 기본 강성 — 약 356 Hz)는 60 Hz
// step에서 hard와 거의 같다.
TEST(Physics_ConstraintTwistLimitAndRead) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle hard = world.Sphere(0, world.floating);
    const PhysicsBodyHandle tiny = world.Sphere(1, world.floating);
    const PhysicsBodyHandle soft = world.Sphere(2, world.floating);
    ConstraintLimits limits;
    limits.twist = ConstraintMotion::Limited;
    limits.twistLimitDegrees = TwistLimitDegrees;
    limits.twistSoft.soft = false;
    const PhysicsConstraintHandle hardConstraint = world.Anchor(hard, limits);
    ConstraintLimits tinyLimits = limits;
    tinyLimits.twistLimitDegrees = TinyAngleDegrees;
    const PhysicsConstraintHandle tinyConstraint = world.Anchor(tiny, tinyLimits);
    ConstraintLimits softLimits = limits;
    softLimits.twistSoft = ConstraintLimits{}.twistSoft;
    const PhysicsConstraintHandle softConstraint = world.Anchor(soft, softLimits);
    for (const PhysicsBodyHandle body : {hard, tiny, soft}) {
        world.scene->SetBodyAngularVelocity(body, Vec3d(Spin, 0.0, 0.0), false);
    }

    world.Steps(HoldSteps);
    const double limit = math::DegreesToRadians(TwistLimitDegrees);
    for (const PhysicsConstraintHandle constraint : {hardConstraint, softConstraint}) {
        const ConstraintState state = world.State(constraint);
        CHECK(state.attached);
        CHECK(Near(state.twistRadians, limit, TwistLimitTolerance));
        CHECK(math::Abs(state.swing1Radians) < LockedAngleTolerance);
        CHECK(math::Abs(state.swing2Radians) < LockedAngleTolerance);
    }

    CHECK(math::Abs(world.State(tinyConstraint).twistRadians) < LockedAngleTolerance);

    // 실행 중 한계 변경: twist를 Free로 풀면 다시 돈다.
    limits.twist = ConstraintMotion::Free;
    CHECK(world.scene->SetConstraintLimits(hardConstraint, limits));
    world.scene->SetBodyAngularVelocity(hard, Vec3d(Spin, 0.0, 0.0), false);
    world.Steps(SpinSteps);
    CHECK(world.Read(hard).angularVelocityRadians.x > KeptSpinAtLeast);
}

// hard swing 한계 30°: Z축으로 돌리면 Swing1, Y축으로 돌리면 Swing2가 양의 30°에서 멈추고 나머지
// 각은 0이다(UE Swing1 = Z, Swing2 = Y).
TEST(Physics_ConstraintSwingLimitAndRead) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle yaw = world.Sphere(0, world.floating);
    const PhysicsBodyHandle pitch = world.Sphere(1, world.floating);
    ConstraintLimits limits;
    limits.swing1 = limits.swing2 = ConstraintMotion::Limited;
    limits.swing1LimitDegrees = limits.swing2LimitDegrees = TwistLimitDegrees;
    limits.swingSoft.soft = false;
    const PhysicsConstraintHandle yawConstraint = world.Anchor(yaw, limits);
    const PhysicsConstraintHandle pitchConstraint = world.Anchor(pitch, limits);
    world.scene->SetBodyAngularVelocity(yaw, Vec3d(0.0, 0.0, Spin), false);
    world.scene->SetBodyAngularVelocity(pitch, Vec3d(0.0, Spin, 0.0), false);
    world.Steps(HoldSteps);
    const double limit = math::DegreesToRadians(TwistLimitDegrees);
    const ConstraintState yawState = world.State(yawConstraint);
    CHECK(Near(yawState.swing1Radians, limit, TwistLimitTolerance));
    CHECK(math::Abs(yawState.swing2Radians) < LockedAngleTolerance);
    CHECK(math::Abs(yawState.twistRadians) < LockedAngleTolerance);
    const ConstraintState pitchState = world.State(pitchConstraint);
    CHECK(Near(pitchState.swing2Radians, limit, TwistLimitTolerance));
    CHECK(math::Abs(pitchState.swing1Radians) < LockedAngleTolerance);
    CHECK(math::Abs(pitchState.twistRadians) < LockedAngleTolerance);
}

// 실행 중 선형 한계 변경: Locked였던 Z를 Free로 풀면 떨어진다(setter는 깨우지 않는다 — PMU7).
TEST(Physics_ConstraintLinearLimitChangeAtRuntime) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0, world.falling);
    const PhysicsConstraintHandle constraint = world.Anchor(body, ConstraintLimits{});
    world.Steps(SpinSteps);
    CHECK(Near(world.Read(body).location.z, BodyHeight, HoldTolerance));
    CHECK(world.scene->SetConstraintLimits(constraint, LinearZ(ConstraintMotion::Free, 0.0)));
    world.scene->SetBodyAwake(body, true);
    world.Steps(HoldSteps);
    CHECK(world.Read(body).location.z < BodyHeight - FellAtLeast);
}

// 자식이 null이면 둘을 바꿔 있는 body를 자식으로 둔다. frame 위치는 body 원점 공간이다: 회전 중심을
// body 위 100 cm에 두어도 매달린 자리를 지킨다.
TEST(Physics_ConstraintChildNullSwapsAndFrameOffset) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle swapped = world.Sphere(0, world.falling);
    const PhysicsBodyHandle hanging = world.Sphere(1, world.falling);
    PhysicsConstraintDesc desc;
    desc.parent = swapped;
    desc.childFrame = At(ConstraintScene::Location(0));
    auto created = world.scene->CreateConstraint(desc);
    REQUIRE(created);

    PhysicsConstraintDesc pivot;
    pivot.child = hanging;
    pivot.childFrame = At(Vec3d(0.0, 0.0, PivotOffset));
    pivot.parentFrame = At(ConstraintScene::Location(1) + Vec3d(0.0, 0.0, PivotOffset));
    auto pivoted = world.scene->CreateConstraint(pivot);
    REQUIRE(pivoted);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(swapped).location.z, BodyHeight, HoldTolerance));
    CHECK(Near(world.Read(hanging).location.z, BodyHeight, HoldTolerance));
    CHECK(Near(world.Read(hanging).location.x, ConstraintScene::Location(1).x, HoldTolerance));

    // frame 변경: 회전 중심을 옆으로 옮기면 그 점에 묶인다(다시 만든 Jolt 구속).
    CHECK(world.scene->SetConstraintFrames(
        pivoted.Value(), At(Vec3d::Zero()),
        At(ConstraintScene::Location(1) + Vec3d(0.0, 0.0, PivotOffset))));
    CHECK(world.JoltConstraints() == 2);
    // 매달려 쉬던 body는 잠들었다 — setter의 깨움은 PH8c에서 정한다(PMU7).
    world.scene->SetBodyAwake(hanging, true);
    world.Steps(HoldSteps);
    CHECK(Near(world.Read(hanging).location.z, BodyHeight + PivotOffset, HoldTolerance));
}

// 충돌 끔: 바닥과 묶은 구가 바닥을 지나 떨어진다. 같은 쌍 constraint 둘 중 하나를 지워도 끔이 남고,
// 둘 다 지우면 다시 닿는다. 쉬고 있는 접촉에서 켜도 바로 듣는다(접촉 cache 앞 판정 — 8.4절).
TEST(Physics_ConstraintDisableCollision) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle floor = world.Body(
        BodyShapeElement::Box(Vec3d(FloorHalfExtent * 4.0, FloorHalfExtent, FloorHalfThickness)),
        Vec3d(FloorHalfExtent, 0.0, 0.0), world.floating, BodyMotion::Kinematic);
    const double restZ = FloorHalfThickness + SphereRadius;
    ConstraintLimits unbound;
    unbound.linearX = unbound.linearY = unbound.linearZ = ConstraintMotion::Free;
    auto link = [&](PhysicsBodyHandle body, bool disable) noexcept {
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.parent = floor;
        desc.limits = unbound;
        desc.disableCollision = disable;
        auto created = world.scene->CreateConstraint(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsConstraintHandle{};
    };

    const PhysicsBodyHandle through = world.Sphere(0, world.falling);
    const PhysicsConstraintHandle first = link(through, true);
    link(through, true);
    world.scene->DestroyConstraint(first);
    const PhysicsBodyHandle rests = world.Sphere(1, world.falling);
    world.scene->DestroyConstraint(link(rests, true));
    world.scene->DestroyConstraint(link(rests, true));
    const PhysicsBodyHandle toggled = world.Sphere(2, world.falling);
    const PhysicsConstraintHandle toggle = link(toggled, false);
    world.Steps(FallSteps);
    CHECK(world.Read(through).location.z < 0.0);
    CHECK(Near(world.Read(rests).location.z, restZ, RestTolerance));
    CHECK(Near(world.Read(toggled).location.z, restZ, RestTolerance));

    CHECK(world.scene->SetConstraintDisableCollision(toggle, true));
    world.scene->SetBodyAwake(toggled, true);
    world.Steps(HoldSteps);
    CHECK(world.Read(toggled).location.z < restZ - FellAtLeast);
}

// body를 지우면 constraint가 떨어진다(attached 거짓, Jolt 구속 없음). setter는 값만 저장하고
// 성공한다. 칸을 다시 쓴 새 body에 충돌 끔이 남지 않는다.
TEST(Physics_ConstraintBodyDestroyDetaches) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle floor = world.Body(
        BodyShapeElement::Box(Vec3d(FloorHalfExtent, FloorHalfExtent, FloorHalfThickness)),
        Vec3d::Zero(), world.floating, BodyMotion::Kinematic);
    const PhysicsBodyHandle body = world.Body(BodyShapeElement::Sphere(SphereRadius),
                                              Vec3d(0.0, 0.0, BodyHeight), world.falling);
    PhysicsConstraintDesc desc;
    desc.child = body;
    desc.parent = floor;
    desc.limits.linearZ = ConstraintMotion::Free;
    desc.disableCollision = true;
    auto created = world.scene->CreateConstraint(desc);
    REQUIRE(created);
    const PhysicsConstraintHandle constraint = created.Value();

    world.scene->DestroyBody(body);
    CHECK(world.JoltConstraints() == 0);
    CHECK(!world.State(constraint).attached);
    CHECK(world.scene->SetConstraintLimits(constraint, ConstraintLimits{}));
    CHECK(world.scene->SetConstraintFrames(constraint, At(Vec3d::Zero()), At(Vec3d::Zero())));
    CHECK(world.scene->SetConstraintDisableCollision(constraint, false));
    CHECK(world.JoltConstraints() == 0);

    const PhysicsBodyHandle reused = world.Body(BodyShapeElement::Sphere(SphereRadius),
                                                Vec3d(0.0, 0.0, BodyHeight), world.falling);
    CHECK(reused.index == body.index);
    // 새 body도 충돌 끔 group을 갖게 한다(먼 body와 묶은 끔) — 바닥 쌍 표가 남았다면 지나 떨어진다.
    const PhysicsBodyHandle partner = world.Sphere(4, world.floating);
    PhysicsConstraintDesc loose;
    loose.child = reused;
    loose.parent = partner;
    loose.limits.linearX = loose.limits.linearY = loose.limits.linearZ = ConstraintMotion::Free;
    loose.disableCollision = true;
    REQUIRE(world.scene->CreateConstraint(loose));
    world.Steps(FallSteps);
    CHECK(Near(world.Read(reused).location.z, FloorHalfThickness + SphereRadius, RestTolerance));
    world.scene->DestroyConstraint(constraint);
}

// 형상이 바뀌어 질량 중심이 옮겨져도 frame은 body 원점 기준 그대로다(Jolt NotifyShapeChanged
// — 8.3절).
TEST(Physics_ConstraintCenterOfMassShiftKeepsFrame) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Body(BodyShapeElement::Box(Vec3d::One() * BoxHalfExtent),
                                              ConstraintScene::Location(0), world.falling);
    ConstraintLimits locked;
    locked.twist = locked.swing1 = locked.swing2 = ConstraintMotion::Locked;
    world.Anchor(body, locked);
    BodyShapeElement shifted = BodyShapeElement::Box(Vec3d::One() * BoxHalfExtent);
    shifted.center = Vec3d(CenterShift, 0.0, 0.0);
    CHECK(world.scene->SetBodyGeometry(body, Span<const BodyShapeElement>(&shifted, 1)));
    CHECK(Near(world.Read(body).centerOfMass.x, ConstraintScene::Location(0).x + CenterShift,
               HoldTolerance));
    world.Steps(HoldSteps);
    const Vec3d location = world.Read(body).location;
    CHECK(Near(location.x, ConstraintScene::Location(0).x, HoldTolerance));
    CHECK(Near(location.z, BodyHeight, HoldTolerance));
}

// 부모 body의 형상 변경(Jolt body 1 frame)과 질량 중심 이동 덮어쓰기(RebuildMass)도 두 body 원점
// 사이 상대 자리를 바꾸지 않는다.
TEST(Physics_ConstraintCenterOfMassShiftOnBothSides) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const Vec3d parentAt = ConstraintScene::Location(0);
    const Vec3d childAt = parentAt + Vec3d(0.0, 0.0, -PivotOffset);
    const PhysicsBodyHandle parent =
        world.Body(BodyShapeElement::Box(Vec3d::One() * BoxHalfExtent), parentAt, world.floating);
    const PhysicsBodyHandle child =
        world.Body(BodyShapeElement::Sphere(SphereRadius), childAt, world.floating);
    PhysicsConstraintDesc desc;
    desc.child = child;
    desc.parent = parent;
    desc.parentFrame = At(Vec3d(0.0, 0.0, -PivotOffset));
    desc.limits.twist = desc.limits.swing1 = desc.limits.swing2 = ConstraintMotion::Locked;
    REQUIRE(world.scene->CreateConstraint(desc));

    BodyShapeElement shifted = BodyShapeElement::Box(Vec3d::One() * BoxHalfExtent);
    shifted.center = Vec3d(CenterShift, 0.0, 0.0);
    CHECK(world.scene->SetBodyGeometry(parent, Span<const BodyShapeElement>(&shifted, 1)));
    BodySettings offset(world.allocator);
    offset.enableGravity = false;
    offset.centerOfMassOffset = Vec3d(0.0, CenterShift, 0.0);
    world.scene->UpdateBodySettings(child, offset, BodySettingsChange::Mass);
    CHECK(Near(world.Read(child).centerOfMass.y, CenterShift, HoldTolerance));
    world.scene->SetBodyAwake(parent, true);
    world.scene->SetBodyAwake(child, true);
    world.Steps(HoldSteps);
    const Vec3d relative = world.Read(child).location - world.Read(parent).location;
    CHECK(Near(relative.x, 0.0, HoldTolerance));
    CHECK(Near(relative.y, 0.0, HoldTolerance));
    CHECK(Near(relative.z, -PivotOffset, HoldTolerance));
}

// 생성 깨움: 둘 다 잠든 Dynamic이면 그대로, 아니면 깨운다(UE ConstraintInstance.cpp:631–663).
TEST(Physics_ConstraintCreateWakeRule) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle sleepA = world.Sphere(0, world.floating);
    const PhysicsBodyHandle sleepB = world.Sphere(1, world.floating);
    const PhysicsBodyHandle awake = world.Sphere(2, world.floating);
    const PhysicsBodyHandle sleeper = world.Sphere(3, world.floating);
    for (const PhysicsBodyHandle body : {sleepA, sleepB, sleeper}) {
        world.scene->SetBodyAwake(body, false);
    }

    world.scene->SetBodyAwake(awake, true);
    PhysicsConstraintDesc desc;
    desc.limits.linearX = desc.limits.linearY = desc.limits.linearZ = ConstraintMotion::Free;
    desc.child = sleepA;
    desc.parent = sleepB;
    REQUIRE(world.scene->CreateConstraint(desc));
    CHECK(!world.Read(sleepA).awake);
    CHECK(!world.Read(sleepB).awake);
    desc.child = sleeper;
    desc.parent = awake;
    REQUIRE(world.scene->CreateConstraint(desc));
    CHECK(world.Read(sleeper).awake);

    // 월드·Static 상대는 "잠듦"이 아니라 묶인 Dynamic body가 깨어난다(UE AreAllSleeping 거짓).
    const PhysicsBodyHandle anchored = world.Sphere(4, world.floating);
    const PhysicsBodyHandle onStatic = world.Sphere(5, world.floating);
    const PhysicsBodyHandle fixed = world.Sphere(6, world.floating, BodyMotion::Static);
    world.scene->SetBodyAwake(anchored, false);
    world.scene->SetBodyAwake(onStatic, false);
    desc.child = anchored;
    desc.parent = PhysicsBodyHandle{};
    REQUIRE(world.scene->CreateConstraint(desc));
    CHECK(world.Read(anchored).awake);
    desc.child = onStatic;
    desc.parent = fixed;
    REQUIRE(world.scene->CreateConstraint(desc));
    CHECK(world.Read(onStatic).awake);
}

// 오류 표(8.2절).
TEST(Physics_ConstraintRejectsInvalid) {
    ConstraintScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0, world.floating);
    const PhysicsBodyHandle other = world.Sphere(1, world.floating);
    const PhysicsBodyHandle fixedA = world.Sphere(2, world.floating, BodyMotion::Static);
    const PhysicsBodyHandle fixedB = world.Sphere(3, world.floating, BodyMotion::Static);
    const PhysicsBodyHandle gone = world.Sphere(4, world.floating);
    world.scene->DestroyBody(gone);
    auto create = [&](PhysicsBodyHandle child, PhysicsBodyHandle parent,
                      auto&& adjust) noexcept -> ErrorCode {
        PhysicsConstraintDesc desc;
        desc.child = child;
        desc.parent = parent;
        adjust(desc);
        auto created = world.scene->CreateConstraint(desc);
        return created ? ErrorCode::None : created.Error();
    };
    const auto keep = [](PhysicsConstraintDesc&) noexcept {};
    CHECK(create({}, {}, keep) == ErrorCode::InvalidArgument);
    CHECK(create(body, body, keep) == ErrorCode::InvalidArgument);
    CHECK(create(fixedA, {}, keep) == ErrorCode::InvalidArgument);
    CHECK(create(fixedA, fixedB, keep) == ErrorCode::InvalidArgument);
    CHECK(create(gone, {}, keep) == ErrorCode::StaleHandle);
    CHECK(create(body, gone, keep) == ErrorCode::StaleHandle);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.childFrame.rotation = Quatd(0.0, 0.0, 0.0, 2.0);
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.parentFrame.translation.x = platform::PlatformMath::QuietNaN<double>();
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.childFrame.scale = Vec3d(2.0, 2.0, 2.0);
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.limits.linearSoft.stiffness = InvalidHugeValue;
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.limits.linearLimit = -1.0;
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.limits.swingSoft.restitution = InvalidRestitution;
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.limits.twistLimitDegrees = InvalidAngleDegrees;
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.limits.linearSoft.stiffness = -1.0;
          }) == ErrorCode::InvalidArgument);
    CHECK(create(body, {}, [](PhysicsConstraintDesc& desc) noexcept {
              desc.limits.swing1 = UnknownMotion;
          }) == ErrorCode::InvalidArgument);
    // Static과 움직이는 body는 된다.
    CHECK(create(body, fixedA, keep) == ErrorCode::None);
    CHECK(create(other, {}, keep) == ErrorCode::None);

    const PhysicsConstraintHandle stale{0, 0};
    ConstraintLimits invalid;
    invalid.linearLimit = -1.0;
    CHECK(world.scene->ReadConstraint(stale).Error() == ErrorCode::StaleHandle);
    CHECK(world.scene->SetConstraintLimits(stale, ConstraintLimits{}).Error() ==
          ErrorCode::StaleHandle);
    CHECK(world.scene->SetConstraintFrames(stale, At(Vec3d::Zero()), At(Vec3d::Zero())).Error() ==
          ErrorCode::StaleHandle);
    CHECK(world.scene->SetConstraintDisableCollision(stale, true).Error() ==
          ErrorCode::StaleHandle);
    const PhysicsConstraintHandle live = PhysicsConstraintHandle{0, 1};
    CHECK(world.scene->SetConstraintLimits(live, invalid).Error() == ErrorCode::InvalidArgument);
    CHECK(
        world.scene
            ->SetConstraintFrames(live, At(Vec3d::Zero()),
                                  Transform(Quatd(0.0, 0.0, 0.0, 2.0), Vec3d::Zero(), Vec3d::One()))
            .Error() == ErrorCode::InvalidArgument);
    world.scene->DestroyConstraint(stale);
}

} // namespace physics_constraint_scene_tests_file
