// Physics 모듈 PH8c 장면 시험이다(Docs/Design/PhysicsModule 8장): constraint drive — 위치 drive
// 수렴, 속도 drive 정상 속도(가속도 방식은 질량 무관, 힘 방식은 질량에 따름), 목표 공간(선형 부모
// frame, SLERP 각속도 부모 frame·TwistAndSwing 각속도 자식 frame), 자세 목표, 실효 Locked 축 motor
// 꺼짐, 최대 힘(가속도 방식은 Rocks Jolt 수정의 유효 질량 한도), solverValues, setter가 깨우지
// 않음, 오류 표, PhysicsHandle anchor body. Jolt motor 상태를 직접 읽으므로 Monolithic
// 시험(EngineTests)에서만 돈다.
#include "../Private/JoltPhysicsScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/PhysicsConstraintDesc.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>

using namespace rocks;
namespace physics_constraint_drive_tests_file {

namespace {

constexpr double StepSeconds = 1.0 / 60.0;
constexpr int SettleSteps = 180;
constexpr int SecondSteps = 60;
constexpr int HalfSecondSteps = 30;
constexpr int EarlySteps = 15;
constexpr int SolverValueSteps = 6;
constexpr uint32 TestMaxBodies = 64;
constexpr uint32 TestMaxBodyPairs = 256;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr double SphereRadius = 20.0;
constexpr double HeavySphereRadius = 40.0; // 질량 8배
constexpr double BodySpacing = 500.0;      // cm(body끼리 닿지 않는 간격)
constexpr double BodyHeight = 200.0;       // cm
constexpr double TargetOffset = 50.0;      // cm
constexpr double TargetSpeed = 100.0;      // cm/s
constexpr double TargetRevolutions = 0.25; // rev/s(= π/2 rad/s)
// 임계 감쇠 근처 drive 값이다(가속도 방식 1/s²·1/s).
constexpr double DriveStiffness = 100.0;
constexpr double DriveDamping = 20.0;
constexpr double PositionTolerance = 1.0;       // cm
constexpr double SpeedTolerance = 1.0;          // cm/s
constexpr double AngularSpeedTolerance = 0.02;  // rad/s
constexpr double AngleTolerance = 0.02;         // rad
constexpr double SameTrajectoryTolerance = 0.2; // cm(가속도 방식은 질량과 무관)
constexpr double HeavyLagsAtLeast = 1.0;        // cm(힘 방식의 무거운 body는 처진다)
constexpr double StillTolerance = 0.5;          // cm
constexpr double OrientationYawDegrees = 45.0;
constexpr double OrientationRollDegrees = 30.0;
constexpr double OrientationSwingDegrees = 30.0;
constexpr double PitchUpDegrees = 90.0;  // frame X → 월드 위(Rotator 규약)
constexpr double YawRightDegrees = 90.0; // frame X → 월드 +Y
constexpr double RollAwayDegrees = 90.0; // 목표 축(Z)과 다른 X축 회전
// 최대 힘 시험: 큰 drive를 한도가 묶는다.
constexpr double StrongStiffness = 1.0e4;
constexpr double StrongDamping = 1.0e3;
constexpr double FarTarget = 1000.0;              // cm
constexpr double LinearAccelerationLimit = 100.0; // cm/s²
constexpr double AngularAccelerationLimit = 2.0;  // rad/s²
constexpr double ForceLimit = 2000.0;    // kg·cm/s²(= 20 N — 속도가 잠듦 문턱 3 cm/s를 넘게)
constexpr double FastRevolutions = 10.0; // rev/s
constexpr double LimitRelativeTolerance = 0.05;
// 힘 방식 시험의 질량 정규화 감쇠율(1/s — c = rate·m, 각은 c·1.5 = rate·I)이다.
constexpr double ForceModeRate = 2.0;
// 팔 길이 시험: 구 반지름(20 cm)보다 긴 팔이면 r²/I가 1/m보다 커 유효 질량이 절반 아래로 준다.
constexpr double LeverArm = 30.0; // cm
constexpr double LeverArmRelativeTolerance = 1.0e-3;
constexpr double LeverArmSmallerThan = 0.5;
constexpr double MetersPerCentimeterForTest = 0.01;
constexpr double SquareMetersPerSquareCentimeterForTest = 1.0e-4;
// solverValues 시험: 작은 damping의 implicit 속도 drive(v_n = ω(1 − (1 + h·c)^−n)).
constexpr double WeakDamping = 2.0;
constexpr double AngularDriveScale = 1.5;
constexpr double SolverRelativeTolerance = 0.03;
// PhysicsHandle 기본값(UE PhysicsHandleComponent — solver 값 그대로).
constexpr double HandleStiffness = 750.0;
constexpr double HandleDamping = 200.0;
constexpr double HandleMove = 100.0;    // cm
constexpr double HandleTolerance = 3.0; // cm(중력 처짐 g/k ≈ 1.3 cm 포함)
constexpr double RayReach = 100.0;      // cm
constexpr int QueryColumn = 5;
constexpr double BlockerDisturbance = 0.01; // cm
constexpr double InvalidHugeValue = 1.0e300;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
constexpr AngularDriveMode UnknownDriveMode = static_cast<AngularDriveMode>(7);

using JointAxis = JPH::SixDOFConstraintSettings::EAxis;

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

bool NearRelative(double value, double expected, double relative) noexcept {
    return math::Abs(value - expected) <= math::Abs(expected) * relative;
}

Transform Frame(const Vec3d& translation, const Quatd& rotation = Quatd::Identity()) noexcept {
    return Transform(rotation, translation, Vec3d::One());
}

// 위치·속도 drive를 함께 켠 drive다.
ConstraintDrive PositionVelocity(double stiffness, double damping) noexcept {
    ConstraintDrive drive;
    drive.stiffness = stiffness;
    drive.damping = damping;
    drive.positionDrive = true;
    drive.velocityDrive = true;
    return drive;
}

ConstraintDrive VelocityOnly(double damping) noexcept {
    ConstraintDrive drive;
    drive.damping = damping;
    drive.velocityDrive = true;
    return drive;
}

// 선형 축 하나만 Free인 한계다(각은 기본 Free).
ConstraintLimits FreeLinearAxis(int axis) noexcept {
    ConstraintLimits limits;
    (axis == 0   ? limits.linearX
     : axis == 1 ? limits.linearY
                 : limits.linearZ) = ConstraintMotion::Free;
    return limits;
}

struct DriveScene {
    DriveScene() noexcept : falling(allocator), floating(allocator) {
        floating.enableGravity = false;
        floating.linearDamping = 0.0f;
        floating.angularDamping = 0.0f;
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    PhysicsBodyHandle Sphere(int column, const BodySettings& settings,
                             double radius = SphereRadius) noexcept {
        const BodyShapeElement element = BodyShapeElement::Sphere(radius);
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = Span<const BodyShapeElement>(&element, 1);
        desc.worldTransform.translation = Location(column);
        desc.motion = BodyMotion::Dynamic;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    static Vec3d Location(int column) noexcept {
        return Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight);
    }

    // body를 지금 자리에서 월드에 묶는다(두 frame 회전은 rotation, 자리는 body 원점).
    PhysicsConstraintHandle Anchor(PhysicsBodyHandle body, const ConstraintLimits& limits,
                                   const ConstraintDrives& drives,
                                   const Quatd& parentRotation = Quatd::Identity(),
                                   const Quatd& childRotation = Quatd::Identity()) noexcept {
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.childFrame = Frame(Vec3d::Zero(), childRotation);
        desc.parentFrame = Frame(Read(body).location, parentRotation);
        desc.limits = limits;
        desc.drives = drives;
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

    // 만든 순서 index번째 Jolt 구속이다(지우지 않은 시험에서만).
    const JPH::SixDOFConstraint& Joint(usize index) noexcept {
        return *static_cast<const JPH::SixDOFConstraint*>(
            scene->System().GetConstraints()[index].GetPtr());
    }

    SystemAllocator allocator;
    BodySettings falling;
    BodySettings floating;
    UniquePtr<physics::JoltPhysicsScene> scene;
    uint32 tags = 0;
};

} // namespace

// 위치 drive는 목표로 수렴한다. 가속도 방식(UE 기본)은 질량과 무관해 가벼운·무거운 body의 궤적이
// 같고, 힘 방식은 무거운 body가 처진다.
TEST(Physics_ConstraintPositionDriveConvergesMassIndependent) {
    DriveScene world;
    REQUIRE(world.scene);
    ConstraintDrives drives;
    drives.linearZ = PositionVelocity(DriveStiffness, DriveDamping);
    drives.positionTarget = Vec3d(0.0, 0.0, TargetOffset);
    ConstraintDrives forceDrives = drives;
    forceDrives.linearAccelerationMode = false;
    const PhysicsBodyHandle light = world.Sphere(0, world.floating);
    const PhysicsBodyHandle heavy = world.Sphere(1, world.floating, HeavySphereRadius);
    const PhysicsBodyHandle forceLight = world.Sphere(2, world.floating);
    const PhysicsBodyHandle forceHeavy = world.Sphere(3, world.floating, HeavySphereRadius);
    for (const PhysicsBodyHandle body : {light, heavy}) {
        world.Anchor(body, FreeLinearAxis(2), drives);
    }

    for (const PhysicsBodyHandle body : {forceLight, forceHeavy}) {
        world.Anchor(body, FreeLinearAxis(2), forceDrives);
    }

    world.Steps(EarlySteps);
    const double lightRise = world.Read(light).location.z - BodyHeight;
    const double heavyRise = world.Read(heavy).location.z - BodyHeight;
    CHECK(lightRise > 0.0);
    CHECK(Near(heavyRise, lightRise, SameTrajectoryTolerance));
    CHECK(world.Read(forceHeavy).location.z - BodyHeight <
          world.Read(forceLight).location.z - BodyHeight - HeavyLagsAtLeast);

    world.Steps(SettleSteps);
    CHECK(Near(world.Read(light).location.z, BodyHeight + TargetOffset, PositionTolerance));
    CHECK(Near(world.Read(heavy).location.z, BodyHeight + TargetOffset, PositionTolerance));
    // Locked X·Y는 그대로다.
    CHECK(Near(world.Read(light).location.x, DriveScene::Location(0).x, StillTolerance));
    CHECK(Near(world.Read(light).location.y, 0.0, StillTolerance));
}

// 속도 drive(damping만)는 목표 속도에 머문다. 위치만 drive는 damping을 쓰지 않고 속도만 drive는
// stiffness를 쓰지 않는다(UE) — 속도만 drive는 목표 위치를 무시한다.
TEST(Physics_ConstraintVelocityDriveSteadySpeed) {
    DriveScene world;
    REQUIRE(world.scene);
    ConstraintDrives drives;
    drives.linearX = VelocityOnly(DriveDamping);
    drives.linearX.stiffness = DriveStiffness; // 위치 drive가 꺼져 있어 쓰이지 않는다
    drives.velocityTarget = Vec3d(TargetSpeed, 0.0, 0.0);
    drives.positionTarget = Vec3d(-FarTarget, 0.0, 0.0);
    const PhysicsBodyHandle body = world.Sphere(0, world.floating);
    world.Anchor(body, FreeLinearAxis(0), drives);
    CHECK(world.Joint(0).GetMotorState(JointAxis::TranslationX) ==
          JPH::EMotorState::PositionAndVelocity);
    world.Steps(SecondSteps);
    CHECK(Near(world.Read(body).linearVelocity.x, TargetSpeed, SpeedTolerance));
    world.Steps(SecondSteps);
    CHECK(Near(world.Read(body).linearVelocity.x, TargetSpeed, SpeedTolerance));
}

// 선형 목표는 부모 frame 축이다: 부모 frame만 yaw 90°(X → 월드 +Y)로 두면(자식 frame은 그대로) X
// 목표가 월드 +Y로 옮긴다.
TEST(Physics_ConstraintLinearTargetInParentFrame) {
    DriveScene world;
    REQUIRE(world.scene);
    ConstraintDrives drives;
    drives.linearX = PositionVelocity(DriveStiffness, DriveDamping);
    drives.positionTarget = Vec3d(TargetOffset, 0.0, 0.0);
    const Quatd yawRight = Rotator<double>(0.0, YawRightDegrees, 0.0).ToQuaternion();
    const PhysicsBodyHandle body = world.Sphere(0, world.floating);
    world.Anchor(body, FreeLinearAxis(0), drives, yawRight, Quatd::Identity());
    world.Steps(SettleSteps);
    const Vec3d at = world.Read(body).location;
    CHECK(Near(at.x, DriveScene::Location(0).x, PositionTolerance));
    CHECK(Near(at.y, TargetOffset, PositionTolerance));
    CHECK(Near(at.z, BodyHeight, PositionTolerance));
}

// 각속도 목표: SLERP는 부모 frame 축(자식 frame을 pitch 90°로 돌려 두어도 월드 Z로 돈다),
// TwistAndSwing은 자식 frame 축(twist = 자식 X = 월드 위)이다. rev/s → rad/s. SLERP body를 목표
// 축과 다른 X축으로 90° 순간 이동해 자식 축을 바꾼 뒤에도 월드 Z로 돈다(스텝마다 자식 축으로 다시
// 돌려 넣는다 — 목표 축 둘레 회전만으로는 q⁻¹ω가 변하지 않아 확인되지 않는다).
TEST(Physics_ConstraintAngularVelocityTargetSpaces) {
    DriveScene world;
    REQUIRE(world.scene);
    const Quatd pitchUp = Rotator<double>(PitchUpDegrees, 0.0, 0.0).ToQuaternion();
    const double radiansPerSecond = TargetRevolutions * math::TwoPi<double>;

    ConstraintDrives slerp;
    slerp.slerp = VelocityOnly(DriveDamping);
    slerp.angularVelocityTarget = Vec3d(0.0, 0.0, TargetRevolutions);
    const PhysicsBodyHandle slerpBody = world.Sphere(0, world.floating);
    world.Anchor(slerpBody, ConstraintLimits{}, slerp, Quatd::Identity(), pitchUp);

    ConstraintDrives twist;
    twist.angularMode = AngularDriveMode::TwistAndSwing;
    twist.twist = VelocityOnly(DriveDamping);
    twist.angularVelocityTarget = Vec3d(TargetRevolutions, 0.0, 0.0);
    const PhysicsBodyHandle twistBody = world.Sphere(1, world.floating);
    world.Anchor(twistBody, ConstraintLimits{}, twist, Quatd::Identity(), pitchUp);

    for (int second = 0; second < 3; ++second) {
        if (second == 1) {
            const BodyKinematics read = world.Read(slerpBody);
            const Quatd rolled =
                Rotator<double>(0.0, 0.0, RollAwayDegrees).ToQuaternion() * read.rotation;
            world.scene->SetBodyTransform(slerpBody, Frame(read.location, rolled),
                                          TeleportMode::TeleportPhysics);
        }

        world.Steps(SecondSteps);
        const Vec3d slerpSpin = world.Read(slerpBody).angularVelocityRadians;
        CHECK(Near(slerpSpin.x, 0.0, AngularSpeedTolerance));
        CHECK(Near(slerpSpin.y, 0.0, AngularSpeedTolerance));
        CHECK(Near(slerpSpin.z, radiansPerSecond, AngularSpeedTolerance));
        const Vec3d twistSpin = world.Read(twistBody).angularVelocityRadians;
        CHECK(Near(twistSpin.x, 0.0, AngularSpeedTolerance));
        CHECK(Near(twistSpin.y, 0.0, AngularSpeedTolerance));
        CHECK(Near(twistSpin.z, radiansPerSecond, AngularSpeedTolerance));
    }
}

// 자세 목표(UE FRotator): SLERP yaw 45°는 Swing1(Z축) 45°, TwistAndSwing roll 30°는 twist
// −30°(Rotator roll은 −X축 회전 — UE 식), swing drive의 yaw 30°는 Swing1 30°다.
TEST(Physics_ConstraintOrientationTarget) {
    DriveScene world;
    REQUIRE(world.scene);
    ConstraintDrives slerp;
    slerp.slerp = PositionVelocity(DriveStiffness, DriveDamping);
    slerp.orientationTarget = Rotator<double>(0.0, OrientationYawDegrees, 0.0);
    const PhysicsConstraintHandle slerpConstraint =
        world.Anchor(world.Sphere(0, world.floating), ConstraintLimits{}, slerp);

    ConstraintDrives twist;
    twist.angularMode = AngularDriveMode::TwistAndSwing;
    twist.twist = PositionVelocity(DriveStiffness, DriveDamping);
    twist.orientationTarget = Rotator<double>(0.0, 0.0, OrientationRollDegrees);
    const PhysicsConstraintHandle twistConstraint =
        world.Anchor(world.Sphere(1, world.floating), ConstraintLimits{}, twist);

    ConstraintDrives swing;
    swing.angularMode = AngularDriveMode::TwistAndSwing;
    swing.swing = PositionVelocity(DriveStiffness, DriveDamping);
    swing.orientationTarget = Rotator<double>(0.0, OrientationSwingDegrees, 0.0);
    const PhysicsConstraintHandle swingConstraint =
        world.Anchor(world.Sphere(2, world.floating), ConstraintLimits{}, swing);

    world.Steps(SettleSteps);
    const ConstraintState slerpState = world.State(slerpConstraint);
    CHECK(Near(slerpState.swing1Radians, math::DegreesToRadians(OrientationYawDegrees),
               AngleTolerance));
    CHECK(Near(slerpState.swing2Radians, 0.0, AngleTolerance));
    CHECK(Near(slerpState.twistRadians, 0.0, AngleTolerance));
    const ConstraintState twistState = world.State(twistConstraint);
    CHECK(Near(twistState.twistRadians, -math::DegreesToRadians(OrientationRollDegrees),
               AngleTolerance));
    CHECK(Near(twistState.swing1Radians, 0.0, AngleTolerance));
    const ConstraintState swingState = world.State(swingConstraint);
    CHECK(Near(swingState.swing1Radians, math::DegreesToRadians(OrientationSwingDegrees),
               AngleTolerance));
    CHECK(Near(swingState.twistRadians, 0.0, AngleTolerance));
}

// 실효 Locked 축의 drive는 끈다: 선형 Locked 축, SLERP는 회전 축 하나라도 Locked면 셋 다,
// TwistAndSwing은 Locked 축만. 한계를 풀면 drive가 켜지고 움직인다(setter는 깨우지 않는다).
TEST(Physics_ConstraintLockedAxisDriveOff) {
    DriveScene world;
    REQUIRE(world.scene);
    ConstraintDrives linear;
    linear.linearZ = PositionVelocity(DriveStiffness, DriveDamping);
    linear.positionTarget = Vec3d(0.0, 0.0, TargetOffset);
    const PhysicsBodyHandle lockedBody = world.Sphere(0, world.floating);
    const PhysicsConstraintHandle lockedConstraint =
        world.Anchor(lockedBody, ConstraintLimits{}, linear);

    ConstraintLimits twistLocked;
    twistLocked.twist = ConstraintMotion::Locked;
    ConstraintDrives slerp;
    slerp.slerp = PositionVelocity(DriveStiffness, DriveDamping);
    world.Anchor(world.Sphere(1, world.floating), twistLocked, slerp);
    ConstraintDrives twistAndSwing;
    twistAndSwing.angularMode = AngularDriveMode::TwistAndSwing;
    twistAndSwing.twist = PositionVelocity(DriveStiffness, DriveDamping);
    twistAndSwing.swing = PositionVelocity(DriveStiffness, DriveDamping);
    world.Anchor(world.Sphere(2, world.floating), twistLocked, twistAndSwing);

    CHECK(world.Joint(0).GetMotorState(JointAxis::TranslationZ) == JPH::EMotorState::Off);
    for (const JointAxis axis :
         {JointAxis::RotationX, JointAxis::RotationY, JointAxis::RotationZ}) {
        CHECK(world.Joint(1).GetMotorState(axis) == JPH::EMotorState::Off);
    }

    CHECK(world.Joint(2).GetMotorState(JointAxis::RotationX) == JPH::EMotorState::Off);
    CHECK(world.Joint(2).GetMotorState(JointAxis::RotationY) ==
          JPH::EMotorState::PositionAndVelocity);
    CHECK(world.Joint(2).GetMotorState(JointAxis::RotationZ) ==
          JPH::EMotorState::PositionAndVelocity);
    world.Steps(SecondSteps);
    CHECK(Near(world.Read(lockedBody).location.z, BodyHeight, StillTolerance));

    // 0.1 cm보다 작은 Limited 한계는 Locked로 올라 drive가 꺼진 채다(UE 승격 뒤 값으로 판정).
    ConstraintLimits tiny = FreeLinearAxis(2);
    tiny.linearZ = ConstraintMotion::Limited;
    tiny.linearLimit = 0.05;
    CHECK(world.scene->SetConstraintLimits(lockedConstraint, tiny));
    CHECK(world.Joint(0).GetMotorState(JointAxis::TranslationZ) == JPH::EMotorState::Off);
    CHECK(world.scene->SetConstraintLimits(lockedConstraint, FreeLinearAxis(2)));
    CHECK(world.Joint(0).GetMotorState(JointAxis::TranslationZ) ==
          JPH::EMotorState::PositionAndVelocity);
    world.scene->SetBodyAwake(lockedBody, true);
    world.Steps(SettleSteps);
    CHECK(Near(world.Read(lockedBody).location.z, BodyHeight + TargetOffset, PositionTolerance));
}

// 최대 힘: 가속도 방식은 cm/s²·rad/s² 한도로 질량과 무관하게 같은 가속도(유효 질량을 곱한다 — Rocks
// Jolt 수정), 힘 방식은 kg·cm/s² 한도를 질량으로 나눈 가속도다.
TEST(Physics_ConstraintDriveMaxForce) {
    DriveScene world;
    REQUIRE(world.scene);
    ConstraintDrives linear;
    linear.linearX = PositionVelocity(StrongStiffness, StrongDamping);
    linear.linearX.maxForce = LinearAccelerationLimit;
    linear.positionTarget = Vec3d(FarTarget, 0.0, 0.0);
    const PhysicsBodyHandle light = world.Sphere(0, world.floating);
    const PhysicsBodyHandle heavy = world.Sphere(1, world.floating, HeavySphereRadius);
    world.Anchor(light, FreeLinearAxis(0), linear);
    world.Anchor(heavy, FreeLinearAxis(0), linear);

    ConstraintDrives force = linear;
    force.linearAccelerationMode = false;
    force.linearX.maxForce = ForceLimit;
    const PhysicsBodyHandle forced = world.Sphere(2, world.floating);
    world.Anchor(forced, FreeLinearAxis(0), force);

    ConstraintDrives angular;
    angular.angularMode = AngularDriveMode::TwistAndSwing;
    angular.twist = VelocityOnly(StrongDamping);
    angular.twist.maxForce = AngularAccelerationLimit;
    angular.angularVelocityTarget = Vec3d(FastRevolutions, 0.0, 0.0);
    const PhysicsBodyHandle spinLight = world.Sphere(3, world.floating);
    const PhysicsBodyHandle spinHeavy = world.Sphere(4, world.floating, HeavySphereRadius);
    world.Anchor(spinLight, ConstraintLimits{}, angular);
    world.Anchor(spinHeavy, ConstraintLimits{}, angular);

    world.Steps(HalfSecondSteps);
    const double seconds = HalfSecondSteps * StepSeconds;
    const double limitedSpeed = LinearAccelerationLimit * seconds;
    CHECK(NearRelative(world.Read(light).linearVelocity.x, limitedSpeed, LimitRelativeTolerance));
    CHECK(NearRelative(world.Read(heavy).linearVelocity.x, limitedSpeed, LimitRelativeTolerance));
    const BodyKinematics forcedRead = world.Read(forced);
    REQUIRE(forcedRead.mass > 0.0);
    CHECK(NearRelative(forcedRead.linearVelocity.x, ForceLimit / forcedRead.mass * seconds,
                       LimitRelativeTolerance));
    const double limitedSpin = AngularAccelerationLimit * seconds;
    CHECK(NearRelative(world.Read(spinLight).angularVelocityRadians.x, limitedSpin,
                       LimitRelativeTolerance));
    CHECK(NearRelative(world.Read(spinHeavy).angularVelocityRadians.x, limitedSpin,
                       LimitRelativeTolerance));
}

// 각 drive는 Chaos 배율 ×1.5를 곱하고 solverValues면 그대로 넣는다: 작은 damping의 속도 drive는
// implicit 식 ω(1 − (1 + h·c)^−n)를 따른다.
TEST(Physics_ConstraintSolverValuesSkipAngularScale) {
    DriveScene world;
    REQUIRE(world.scene);
    ConstraintDrives scaled;
    scaled.angularMode = AngularDriveMode::TwistAndSwing;
    scaled.twist = VelocityOnly(WeakDamping);
    scaled.angularVelocityTarget = Vec3d(1.0, 0.0, 0.0);
    ConstraintDrives raw = scaled;
    raw.solverValues = true;
    const PhysicsBodyHandle scaledBody = world.Sphere(0, world.floating);
    const PhysicsBodyHandle rawBody = world.Sphere(1, world.floating);
    world.Anchor(scaledBody, ConstraintLimits{}, scaled);
    world.Anchor(rawBody, ConstraintLimits{}, raw);
    world.Steps(SolverValueSteps);
    const auto expected = [](double damping) noexcept {
        double remaining = 1.0;
        for (int step = 0; step < SolverValueSteps; ++step) {
            remaining /= 1.0 + StepSeconds * damping;
        }

        return math::TwoPi<double> * (1.0 - remaining);
    };
    CHECK(NearRelative(world.Read(scaledBody).angularVelocityRadians.x,
                       expected(WeakDamping * AngularDriveScale), SolverRelativeTolerance));
    CHECK(NearRelative(world.Read(rawBody).angularVelocityRadians.x, expected(WeakDamping),
                       SolverRelativeTolerance));
}

// setter는 잠든 body를 깨우지 않는다(UE — PMU7). 떨어진 constraint(body 삭제)에도 값을 저장한다.
// 오류: 낡은 handle, 음수·비유한·너무 큰 값, 모르는 각 drive 방식.
TEST(Physics_ConstraintDrivesSetterRules) {
    DriveScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0, world.floating);
    const PhysicsConstraintHandle constraint =
        world.Anchor(body, FreeLinearAxis(2), ConstraintDrives{});
    world.scene->SetBodyAwake(body, false);
    ConstraintDrives drives;
    drives.linearZ = PositionVelocity(DriveStiffness, DriveDamping);
    drives.positionTarget = Vec3d(0.0, 0.0, TargetOffset);
    CHECK(world.scene->SetConstraintDrives(constraint, drives));
    CHECK(!world.Read(body).awake);
    world.Steps(SecondSteps);
    CHECK(Near(world.Read(body).location.z, BodyHeight, StillTolerance));
    world.scene->SetBodyAwake(body, true);
    world.Steps(SettleSteps);
    CHECK(Near(world.Read(body).location.z, BodyHeight + TargetOffset, PositionTolerance));
    // frame을 바꿔 Jolt 구속을 다시 만들어도 drive는 그대로다.
    CHECK(world.scene->SetConstraintFrames(constraint, Frame(Vec3d::Zero()),
                                           Frame(DriveScene::Location(0))));
    CHECK(world.Joint(0).GetMotorState(JointAxis::TranslationZ) ==
          JPH::EMotorState::PositionAndVelocity);

    const auto rejects = [&](void (*mutate)(ConstraintDrives&) noexcept) noexcept {
        ConstraintDrives bad;
        mutate(bad);
        return world.scene->SetConstraintDrives(constraint, bad).Error() ==
               ErrorCode::InvalidArgument;
    };
    CHECK(rejects([](ConstraintDrives& bad) noexcept { bad.linearX.stiffness = -1.0; }));
    CHECK(rejects([](ConstraintDrives& bad) noexcept { bad.twist.damping = -1.0; }));
    CHECK(rejects([](ConstraintDrives& bad) noexcept { bad.slerp.maxForce = -1.0; }));
    CHECK(rejects([](ConstraintDrives& bad) noexcept { bad.swing.stiffness = InvalidHugeValue; }));
    CHECK(rejects([](ConstraintDrives& bad) noexcept {
        bad.positionTarget.x = platform::PlatformMath::QuietNaN<double>();
    }));
    CHECK(rejects([](ConstraintDrives& bad) noexcept {
        bad.velocityTarget.y = platform::PlatformMath::Infinity<double>();
    }));
    CHECK(rejects([](ConstraintDrives& bad) noexcept {
        bad.orientationTarget.yaw = platform::PlatformMath::Infinity<double>();
    }));
    CHECK(rejects(
        [](ConstraintDrives& bad) noexcept { bad.angularVelocityTarget.z = InvalidHugeValue; }));
    CHECK(rejects([](ConstraintDrives& bad) noexcept { bad.angularMode = UnknownDriveMode; }));

    PhysicsConstraintDesc invalid;
    invalid.child = body;
    invalid.parentFrame = Frame(world.Read(body).location);
    invalid.drives.linearY.damping = -1.0;
    CHECK(world.scene->CreateConstraint(invalid).Error() == ErrorCode::InvalidArgument);

    world.scene->DestroyBody(body);
    CHECK(world.scene->SetConstraintDrives(constraint, drives));
    world.scene->DestroyConstraint(constraint);
    CHECK(world.scene->SetConstraintDrives(constraint, drives).Error() == ErrorCode::StaleHandle);
}

// PhysicsHandle(UE 기본값 — 선형 Free·위치·속도 drive 750·200 solver 값, 충돌 끔, body 1 = anchor):
// 움직이는 anchor가 잠든 body를 깨워 끌고 간다. anchor는 질의·접촉에 나오지 않는다.
TEST(Physics_ConstraintAnchorBodyDragsGrabbed) {
    DriveScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle grabbed = world.Sphere(0, world.falling);
    const Vec3d start = world.Read(grabbed).location;
    auto anchor = world.scene->CreateAnchorBody(Frame(start));
    REQUIRE(anchor);
    CHECK(world.scene->CreateAnchorBody(Transform(Quatd::Identity(), start, Vec3d(2.0, 2.0, 2.0)))
              .Error() == ErrorCode::InvalidArgument);

    PhysicsConstraintDesc desc;
    desc.child = anchor.Value();
    desc.parent = grabbed;
    desc.limits.linearX = desc.limits.linearY = desc.limits.linearZ = ConstraintMotion::Free;
    desc.drives.linearX = desc.drives.linearY = desc.drives.linearZ =
        PositionVelocity(HandleStiffness, HandleDamping);
    desc.drives.solverValues = true;
    desc.disableCollision = true;
    auto handle = world.scene->CreateConstraint(desc);
    REQUIRE(handle);
    world.scene->SetBodyAwake(grabbed, false);
    CHECK(!world.Read(grabbed).awake);

    // anchor는 질의에 나오지 않는다(object type WorldStatic이어도 참여 bit가 없다 — 다른 body가
    // 없는 자리의 anchor로 본다).
    const Vec3d lonely = DriveScene::Location(QueryColumn);
    auto probe = world.scene->CreateAnchorBody(Frame(lonely));
    REQUIRE(probe);
    const QueryFilter filter =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
    HitResult hit;
    auto traced = world.scene->TraceLine(lonely + Vec3d(0.0, -RayReach, 0.0),
                                         lonely + Vec3d(0.0, RayReach, 0.0), filter, {},
                                         TraceMode::First, &hit, nullptr);
    CHECK(traced && !traced.Value());
    world.scene->DestroyBody(probe.Value());

    // 목표를 +X로 옮기며 끈다(kinematic 목표 — TeleportMode::None).
    const Vec3d target = start + Vec3d(HandleMove, 0.0, 0.0);
    for (int step = 0; step < SecondSteps; ++step) {
        const double alpha = static_cast<double>(step + 1) / SecondSteps;
        world.scene->SetBodyTransform(anchor.Value(), Frame(start + (target - start) * alpha),
                                      TeleportMode::None);
        world.Steps(1);
    }

    world.Steps(SecondSteps);
    const Vec3d at = world.Read(grabbed).location;
    CHECK(Near(at.x, target.x, HandleTolerance));
    CHECK(Near(at.y, target.y, HandleTolerance));
    CHECK(Near(at.z, target.z, HandleTolerance));

    // anchor는 접촉하지 않는다: 놓은 뒤(constraint 지움) 지나가는 길의 body를 밀지 않는다.
    world.scene->DestroyConstraint(handle.Value());
    const PhysicsBodyHandle blocker = world.Sphere(1, world.floating);
    const Vec3d blockerAt = world.Read(blocker).location;
    for (int step = 0; step < SecondSteps; ++step) {
        const double alpha = static_cast<double>(step + 1) / SecondSteps;
        world.scene->SetBodyTransform(anchor.Value(), Frame(target + (blockerAt - target) * alpha),
                                      TeleportMode::None);
        world.Steps(1);
    }

    CHECK(Near(world.Read(blocker).location.x, blockerAt.x, BlockerDisturbance));
    world.scene->DestroyBody(anchor.Value());
}

// 힘 방식 값의 단위: 선형 damping kg/s는 SI 그대로(c/m), 각 damping kg·cm²/s는 ×1e-4에 ×1.5
// 배율이라 Rocks 관성(kg·cm²)으로 나누면 c·1.5/I다. 각 토크 한도 kg·cm²/s²는 T/I 가속도다.
TEST(Physics_ConstraintForceModeDriveUnits) {
    DriveScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle linearBody = world.Sphere(0, world.floating);
    const PhysicsBodyHandle angularBody = world.Sphere(1, world.floating);
    const PhysicsBodyHandle limitedBody = world.Sphere(2, world.floating);
    const BodyKinematics body = world.Read(linearBody);
    REQUIRE(body.mass > 0.0);
    REQUIRE(body.inertia.x > 0.0);

    ConstraintDrives linear;
    linear.linearAccelerationMode = false;
    linear.linearX = VelocityOnly(ForceModeRate * body.mass);
    linear.velocityTarget = Vec3d(TargetSpeed, 0.0, 0.0);
    world.Anchor(linearBody, FreeLinearAxis(0), linear);

    ConstraintDrives angular;
    angular.angularMode = AngularDriveMode::TwistAndSwing;
    angular.angularAccelerationMode = false;
    angular.twist = VelocityOnly(ForceModeRate * body.inertia.x / AngularDriveScale);
    angular.angularVelocityTarget = Vec3d(1.0, 0.0, 0.0);
    world.Anchor(angularBody, ConstraintLimits{}, angular);

    ConstraintDrives limited = angular;
    limited.twist = VelocityOnly(StrongDamping * body.inertia.x);
    limited.twist.maxForce = AngularAccelerationLimit * body.inertia.x;
    limited.angularVelocityTarget = Vec3d(FastRevolutions, 0.0, 0.0);
    world.Anchor(limitedBody, ConstraintLimits{}, limited);

    world.Steps(SolverValueSteps);
    double remaining = 1.0;
    for (int step = 0; step < SolverValueSteps; ++step) {
        remaining /= 1.0 + StepSeconds * ForceModeRate;
    }

    CHECK(NearRelative(world.Read(linearBody).linearVelocity.x, TargetSpeed * (1.0 - remaining),
                       SolverRelativeTolerance));
    CHECK(NearRelative(world.Read(angularBody).angularVelocityRadians.x,
                       math::TwoPi<double> * (1.0 - remaining), SolverRelativeTolerance));
    CHECK(NearRelative(world.Read(limitedBody).angularVelocityRadians.x,
                       AngularAccelerationLimit * SolverValueSteps * StepSeconds,
                       LimitRelativeTolerance));
}

// 가속도 방식 최대 힘은 Jolt motor 축의 유효 질량(팔 길이 포함 — 1/(1/m + r²/I))을 곱한
// 한도다(Rocks Jolt 수정). 질량 중심에서 팔 r만큼 떨어진 frame의 X drive가 한 스텝에 쓴 충격량이
// dt·a·m_eff다.
TEST(Physics_ConstraintMaxForceUsesLeverArmEffectiveMass) {
    DriveScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0, world.floating);
    const BodyKinematics read = world.Read(body);
    REQUIRE(read.mass > 0.0);
    const Vec3d arm(0.0, LeverArm, 0.0);
    PhysicsConstraintDesc desc;
    desc.child = body;
    desc.childFrame = Frame(arm);
    desc.parentFrame = Frame(read.location + arm);
    desc.limits = FreeLinearAxis(0);
    desc.drives.linearX = PositionVelocity(StrongStiffness, StrongDamping);
    desc.drives.linearX.maxForce = LinearAccelerationLimit;
    desc.drives.positionTarget = Vec3d(FarTarget, 0.0, 0.0);
    REQUIRE(world.scene->CreateConstraint(desc));
    world.Steps(1);
    // SI: m(kg), r(m), I(kg·m²), a(m/s²).
    const double armMeters = LeverArm * MetersPerCentimeterForTest;
    const double inertia = read.inertia.z * SquareMetersPerSquareCentimeterForTest;
    const double effectiveMass = 1.0 / (1.0 / read.mass + armMeters * armMeters / inertia);
    const double expected =
        StepSeconds * LinearAccelerationLimit * MetersPerCentimeterForTest * effectiveMass;
    const double impulse = math::Abs(world.Joint(0).GetTotalLambdaMotorTranslation().GetX());
    CHECK(NearRelative(impulse, expected, LeverArmRelativeTolerance));
    // 팔이 없을 때(질량 m)와 분명히 다르다.
    CHECK(impulse < StepSeconds * LinearAccelerationLimit * MetersPerCentimeterForTest * read.mass *
                        LeverArmSmallerThan);
}

} // namespace physics_constraint_drive_tests_file
