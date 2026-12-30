// Physics 모듈 PH8d 장면 시험이다(Docs/Design/PhysicsModule 8장): constraint 힘·토크 읽기(공간·부호
// — 매단 무게 = 중력, 측면 축, 팔 토크, 점·축별·Euler·swing twist(한계 양쪽 끝)·선형·회전 motor
// 부분), 끊김 문턱(넘으면 끊김·한 번 통지, 넘지 않으면 유지, 잠든 구속은 보지 않음), 끊긴 뒤 setter
// WrongContext·충돌 끔 유지, 오류 표. 끊김 통지 목록(TakeBrokenConstraints)을 직접 읽으므로
// Monolithic 시험(EngineTests)에서만 돈다. 통지 호출·순서는 PhysicsConstraintBreakWorldTests.cpp가
// 본다.
#include "../Private/JoltPhysicsScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/PhysicsConstraintDesc.h>

using namespace rocks;
namespace physics_constraint_break_tests_file {

namespace {

constexpr double StepSeconds = 1.0 / 60.0;
constexpr int SettleSteps = 120;
constexpr int FallSteps = 30;
constexpr int SleepSteps = 240;
// 정지에서 시작한 팔 토크가 정적 값의 절반을 넘는 데 넉넉한 스텝 수다(warm start 수렴).
constexpr int TorqueConvergeSteps = 5;
constexpr uint32 TestMaxBodies = 64;
constexpr uint32 TestMaxBodyPairs = 256;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr double SphereRadius = 20.0;
constexpr double BodySpacing = 500.0; // cm(body끼리 닿지 않는 간격)
constexpr double BodyHeight = 200.0;  // cm
constexpr double GravityZ = -980.0;   // cm/s²(PhysicsSettings 기본값)
// 팔 토크 시험: 구속점이 질량 중심에서 +X로 떨어진 거리다.
constexpr double LeverArm = 50.0; // cm
// 매단 무게 drive(가속도 방식 — 처짐 g/k ≈ 9.8 cm)다.
constexpr double HoldStiffness = 100.0;
constexpr double HoldDamping = 20.0;
constexpr double DriveSagAtLeast = 1.0; // cm
// 측면 힘 시험의 힘 크기(무게 대비)다.
constexpr double LateralPushRatio = 0.3;
// 회전 motor 시험: 처짐 각이 1°쯤인 단단한 SLERP drive(가속도 방식 1/s²·1/s)다.
constexpr double MotorStiffness = 1.0e4;
constexpr double MotorDamping = 200.0;
// swing 한계 시험의 한계 각과 각도 허용 오차(rad)다.
constexpr double SwingLimitDegrees = 10.0;
constexpr double SwingAngleTolerance = 0.02;
constexpr double ForceRelativeTolerance = 0.02;
constexpr double TorqueRelativeTolerance = 0.03;
// 힘이 없어야 하는 성분의 허용 오차(m·g 대비 비율)다.
constexpr double CrossTalkRatio = 0.01;
constexpr double BreakBelowRatio = 0.5;   // 문턱 = 하중 × 0.5 → 끊긴다
constexpr double HoldAboveRatio = 2.0;    // 문턱 = 하중 × 2 → 끊기지 않는다
constexpr double FreeFallTolerance = 1.0; // cm
constexpr double FreeFallRelativeTolerance = 0.1;
// 끊긴 뒤 겹친 Static 상자를 그대로 지나 떨어지는지 보는 상자 반폭이다(구를 덮는다).
constexpr double OverlapBoxHalf = 40.0;
constexpr double InvalidHugeValue = 1.0e300;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;
constexpr uint64 OwnerTag = 77;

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

Transform Frame(const Vec3d& translation) noexcept {
    return Transform(Quatd::Identity(), translation, Vec3d::One());
}

ConstraintLimits AllLocked() noexcept {
    ConstraintLimits limits;
    limits.swing1 = ConstraintMotion::Locked;
    limits.swing2 = ConstraintMotion::Locked;
    limits.twist = ConstraintMotion::Locked;
    return limits;
}

// body와 그 constraint 한 쌍이다(같은 기대를 여러 구성에 돌린다).
struct Pair {
    PhysicsBodyHandle body;
    PhysicsConstraintHandle constraint;
};

// 시험이 끊김 통지 함수 포인터로 쓰는 빈 함수다(장면 시험은 통지 목록만 본다).
void IgnoreBroken(World&, ObjectHandle, PhysicsConstraintHandle) noexcept {
}

struct BreakScene {
    BreakScene() noexcept : falling(allocator) {
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    PhysicsBodyHandle Sphere(int column, BodyMotion motion = BodyMotion::Dynamic) noexcept {
        return Body(BodyShapeElement::Sphere(SphereRadius), Location(column), motion);
    }

    PhysicsBodyHandle Body(const BodyShapeElement& element, const Vec3d& location,
                           BodyMotion motion) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = Span<const BodyShapeElement>(&element, 1);
        desc.worldTransform.translation = location;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &falling;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    static Vec3d Location(int column) noexcept {
        return Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight);
    }

    // body를 월드에 매단다: 구속점은 body 원점에서 childOffset(body 공간)이고 월드 자리는 지금
    // 그 점이다.
    PhysicsConstraintHandle Hang(PhysicsBodyHandle body, const ConstraintLimits& limits,
                                 const ConstraintBreakSettings& breaking = {},
                                 const Vec3d& childOffset = Vec3d::Zero(),
                                 const ConstraintDrives& drives = {}) noexcept {
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.childFrame = Frame(childOffset);
        desc.parentFrame = Frame(Read(body).location + childOffset);
        desc.limits = limits;
        desc.drives = drives;
        desc.breaking = breaking;
        desc.owner = ObjectHandle{FakeRegistry, OwnerTag, FakeGeneration};
        desc.onBroken = &IgnoreBroken;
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

    // 구 하나의 무게(kg·cm/s² — 위쪽 크기)다.
    double Weight(PhysicsBodyHandle body) noexcept {
        return Read(body).mass * -GravityZ;
    }

    SystemAllocator allocator;
    BodySettings falling;
    UniquePtr<physics::JoltPhysicsScene> scene;
    uint32 tags = 0;
};

ConstraintBreakSettings LinearBreak(double threshold) noexcept {
    ConstraintBreakSettings breaking;
    breaking.linearBreakable = true;
    breaking.linearThreshold = threshold;
    return breaking;
}

ConstraintBreakSettings AngularBreak(double threshold) noexcept {
    ConstraintBreakSettings breaking;
    breaking.angularBreakable = true;
    breaking.angularThreshold = threshold;
    return breaking;
}

} // namespace

// 매단 무게의 구속 힘은 자식이 받는 쪽, 월드 축이다(UE GetConstraintForce — 위쪽 m·g): 질량 중심의
// 점 구속(Jolt 점 부분), 축별 잠금 + Free 축 위치 drive(축별 부분 + motor). 토크는 없다.
TEST(Physics_ConstraintForceReadsHangingWeight) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle point = world.Sphere(0);
    const PhysicsBodyHandle driven = world.Sphere(1);
    const PhysicsConstraintHandle pointConstraint = world.Hang(point, ConstraintLimits{});
    ConstraintLimits freeZ;
    freeZ.linearZ = ConstraintMotion::Free;
    ConstraintDrives hold;
    hold.linearZ.stiffness = HoldStiffness;
    hold.linearZ.damping = HoldDamping;
    hold.linearZ.positionDrive = true;
    hold.linearZ.velocityDrive = true;
    const PhysicsConstraintHandle drivenConstraint =
        world.Hang(driven, freeZ, ConstraintBreakSettings{}, Vec3d::Zero(), hold);
    world.Steps(SettleSteps);

    for (const auto& [body, constraint] :
         {Pair{point, pointConstraint}, Pair{driven, drivenConstraint}}) {
        const double weight = world.Weight(body);
        REQUIRE(weight > 0.0);
        const ConstraintState state = world.State(constraint);
        CHECK(state.attached);
        CHECK(!state.broken);
        CHECK(Near(state.linearForce.z, weight, weight * ForceRelativeTolerance));
        CHECK(Near(state.linearForce.x, 0.0, weight * CrossTalkRatio));
        CHECK(Near(state.linearForce.y, 0.0, weight * CrossTalkRatio));
        CHECK(state.angularTorque.Length() <= weight * CrossTalkRatio);
    }

    // drive가 받친 body는 g/k만큼 처져 있다(motor가 힘을 낸다).
    CHECK(world.Read(driven).location.z < BodyHeight - DriveSagAtLeast);
}

// 구속점이 질량 중심에서 +X로 d 떨어진 고정 구속: 선형 힘 F = +m·g Z가 팔 토크 r×F = (0, −d·m·g,
// 0)을 만드므로 각 구속 토크는 (0, +d·m·g, 0)이다(각 부분만 — UE). Euler 부분(모두 Locked)과 swing
// twist 부분(twist Free)이 같다.
TEST(Physics_ConstraintTorqueReadsLeverArm) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle euler = world.Sphere(0);
    const PhysicsBodyHandle swingTwist = world.Sphere(1);
    const Vec3d arm(LeverArm, 0.0, 0.0);
    const PhysicsConstraintHandle eulerConstraint =
        world.Hang(euler, AllLocked(), ConstraintBreakSettings{}, arm);
    ConstraintLimits twistFree = AllLocked();
    twistFree.twist = ConstraintMotion::Free;
    const PhysicsConstraintHandle swingConstraint =
        world.Hang(swingTwist, twistFree, ConstraintBreakSettings{}, arm);
    world.Steps(SettleSteps);

    for (const auto& [body, constraint] :
         {Pair{euler, eulerConstraint}, Pair{swingTwist, swingConstraint}}) {
        const double weight = world.Weight(body);
        const double torque = weight * LeverArm;
        const ConstraintState state = world.State(constraint);
        CHECK(Near(state.linearForce.z, weight, weight * ForceRelativeTolerance));
        CHECK(Near(state.angularTorque.y, torque, torque * TorqueRelativeTolerance));
        CHECK(Near(state.angularTorque.x, 0.0, torque * CrossTalkRatio));
        CHECK(Near(state.angularTorque.z, 0.0, torque * CrossTalkRatio));
    }
}

// 축 성분: 매단 구에 측면 힘 (A, −2A, 0)을 스텝마다 주면 점 구속이 자식에 주는 힘은 (−A, 2A, m·g)다
// (Jolt → Rocks 축 재배치·부호 — X·Y가 바뀌거나 뒤집히면 드러난다).
TEST(Physics_ConstraintForceReadsLateralAxes) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    const PhysicsConstraintHandle constraint = world.Hang(body, ConstraintLimits{});
    const double weight = world.Weight(body);
    const double push = weight * LateralPushRatio;
    BodyForce force;
    force.kind = BodyForceKind::Force;
    force.value = Vec3d(push, -2.0 * push, 0.0);
    // EndFrame을 부르지 않으므로 모든 스텝에 작용한다(7.1.17절).
    force.everyFixedStep = true;
    world.scene->ApplyBodyForce(body, force);
    world.Steps(SettleSteps);

    const ConstraintState state = world.State(constraint);
    CHECK(Near(state.linearForce.x, -push, weight * ForceRelativeTolerance));
    CHECK(Near(state.linearForce.y, 2.0 * push, weight * ForceRelativeTolerance));
    CHECK(Near(state.linearForce.z, weight, weight * ForceRelativeTolerance));
}

// 회전 motor 부분: 회전이 모두 Free이고 SLERP 위치 drive가 받친 팔 d의 구는 각 토크 (0, d·m·g, 0)을
// motor에서 받는다(Jolt mRotationAxis 항).
TEST(Physics_ConstraintTorqueReadsRotationMotor) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    ConstraintDrives drives;
    drives.slerp.stiffness = MotorStiffness;
    drives.slerp.damping = MotorDamping;
    drives.slerp.positionDrive = true;
    drives.slerp.velocityDrive = true;
    const PhysicsConstraintHandle constraint = world.Hang(
        body, ConstraintLimits{}, ConstraintBreakSettings{}, Vec3d(LeverArm, 0.0, 0.0), drives);
    world.Steps(SettleSteps);

    const double weight = world.Weight(body);
    const double torque = weight * LeverArm;
    const ConstraintState state = world.State(constraint);
    CHECK(Near(state.linearForce.z, weight, weight * ForceRelativeTolerance));
    CHECK(Near(state.angularTorque.y, torque, torque * TorqueRelativeTolerance));
    CHECK(Near(state.angularTorque.x, 0.0, torque * CrossTalkRatio));
    CHECK(Near(state.angularTorque.z, 0.0, torque * CrossTalkRatio));
}

// swing 한계 부분: 팔이 +X·−X인 두 구가 swing2(Y축) 한계 10°의 양쪽 끝(Jolt가 min 쪽 축을
// 뒤집는다)에 기대 멈추면 각 토크는 (0, ±d·m·g·cos 10°, 0)이다.
TEST(Physics_ConstraintTorqueReadsSwingLimitBothSides) {
    BreakScene world;
    REQUIRE(world.scene);
    ConstraintLimits limits = AllLocked();
    limits.swing2 = ConstraintMotion::Limited;
    limits.swing2LimitDegrees = SwingLimitDegrees;
    const double sides[] = {1.0, -1.0};
    Pair pairs[2];
    for (int index = 0; index < 2; ++index) {
        pairs[index].body = world.Sphere(index);
        pairs[index].constraint = world.Hang(pairs[index].body, limits, ConstraintBreakSettings{},
                                             Vec3d(sides[index] * LeverArm, 0.0, 0.0));
    }

    world.Steps(SettleSteps);
    const double limitRadians = math::DegreesToRadians(SwingLimitDegrees);
    double swingSigns[2] = {};
    for (int index = 0; index < 2; ++index) {
        const double weight = world.Weight(pairs[index].body);
        const double torque = weight * LeverArm * math::Cos(limitRadians);
        const ConstraintState state = world.State(pairs[index].constraint);
        CHECK(Near(math::Abs(state.swing2Radians), limitRadians, SwingAngleTolerance));
        swingSigns[index] = state.swing2Radians;
        CHECK(Near(state.angularTorque.y, sides[index] * torque, torque * TorqueRelativeTolerance));
        CHECK(Near(state.angularTorque.x, 0.0, torque * CrossTalkRatio));
        CHECK(Near(state.angularTorque.z, 0.0, torque * CrossTalkRatio));
    }

    // 두 구는 한계의 서로 다른 끝에 있다.
    CHECK(swingSigns[0] * swingSigns[1] < 0.0);
}

// 문턱을 넘는 하중이면 끊긴다: 더는 받치지 않아 자유 낙하하고, 통지는 한 번(칸·owner·함수 그대로,
// 스텝 순서·칸 번호 순)이며, 끊긴 스텝의 힘을 둔다. 통지 함수가 없으면 끊기되 통지를 쌓지 않는다.
// 장면은 끊긴 constraint를 지우지 않는다. 선형 하중은 첫 스텝에 넘는다. 팔 토크는 정지에서 시작한
// 첫 스텝에 Gauss-Seidel이 덜 수렴해 정적 값보다 작고(warm start로 몇 스텝 안에 다다른다) 그 뒤
// 스텝에 끊긴다.
TEST(Physics_ConstraintBreaksUnderLoadNotifiedOnce) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle linear = world.Sphere(0);
    const PhysicsBodyHandle angular = world.Sphere(1);
    const PhysicsBodyHandle silent = world.Sphere(2);
    const double weight = world.Weight(linear);
    const PhysicsConstraintHandle linearConstraint =
        world.Hang(linear, ConstraintLimits{}, LinearBreak(weight * BreakBelowRatio));
    const PhysicsConstraintHandle angularConstraint =
        world.Hang(angular, AllLocked(), AngularBreak(weight * LeverArm * BreakBelowRatio),
                   Vec3d(LeverArm, 0.0, 0.0));
    PhysicsConstraintDesc silentDesc;
    silentDesc.child = silent;
    silentDesc.parentFrame = Frame(world.Read(silent).location);
    silentDesc.breaking = LinearBreak(weight * BreakBelowRatio);
    auto silentConstraint = world.scene->CreateConstraint(silentDesc);
    REQUIRE(silentConstraint);
    const PhysicsBodyHandle later = world.Sphere(3);
    const PhysicsConstraintHandle laterConstraint =
        world.Hang(later, ConstraintLimits{}, LinearBreak(weight * BreakBelowRatio));

    world.Steps(1);
    {
        const Span<const physics::ConstraintBrokenNotice> notices =
            world.scene->TakeBrokenConstraints();
        REQUIRE(notices.Size() == 2);
        CHECK(notices[0].constraint == linearConstraint);
        CHECK(notices[1].constraint == laterConstraint);
        for (const physics::ConstraintBrokenNotice& notice : notices) {
            CHECK(notice.owner == (ObjectHandle{FakeRegistry, OwnerTag, FakeGeneration}));
            CHECK(notice.onBroken == &IgnoreBroken);
        }
    }

    const ConstraintState broken = world.State(linearConstraint);
    CHECK(broken.broken);
    CHECK(Near(broken.linearForce.z, weight, weight * ForceRelativeTolerance));
    CHECK(world.State(silentConstraint.Value()).broken);
    CHECK(!world.State(angularConstraint).broken);
    CHECK(world.scene->HasConstraint(linearConstraint));

    world.Steps(TorqueConvergeSteps);
    {
        const Span<const physics::ConstraintBrokenNotice> notices =
            world.scene->TakeBrokenConstraints();
        REQUIRE(notices.Size() == 1);
        CHECK(notices[0].constraint == angularConstraint);
    }

    CHECK(world.State(angularConstraint).broken);
    CHECK(world.State(angularConstraint).angularTorque.y > weight * LeverArm * BreakBelowRatio);
    world.Steps(FallSteps - TorqueConvergeSteps);
    CHECK(world.scene->TakeBrokenConstraints().IsEmpty());
    // 끊긴 스텝 뒤로는 받치지 않는다: 1 + FallSteps 스텝 중 첫 스텝만 받쳤다.
    const double fallSeconds = static_cast<double>(FallSteps) * StepSeconds;
    const double drop = 0.5 * -GravityZ * fallSeconds * fallSeconds;
    CHECK(Near(world.Read(linear).location.z, BodyHeight - drop,
               drop * FreeFallRelativeTolerance + FreeFallTolerance));
    // 힘은 끊긴 스텝 값 그대로다(UE BreakConstraint는 충격량을 지우지 않는다).
    CHECK(world.State(linearConstraint).linearForce == broken.linearForce);
}

// 문턱 아래 하중은 끊기지 않는다(선형·각 둘 다 켜도). 문턱은 다음 스텝부터 보고, 잠든 구속은 풀지
// 않으므로 문턱을 낮춰도 끊기지 않고 마지막 힘을 둔다 — 깨우면 그 스텝에 끊긴다. setter는 깨우지
// 않는다.
TEST(Physics_ConstraintHoldsBelowThresholdAndSleepingIsNotChecked) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    const double weight = world.Weight(body);
    ConstraintBreakSettings strong = LinearBreak(weight * HoldAboveRatio);
    strong.angularBreakable = true;
    strong.angularThreshold = weight * LeverArm * HoldAboveRatio;
    const PhysicsConstraintHandle constraint =
        world.Hang(body, AllLocked(), strong, Vec3d(LeverArm, 0.0, 0.0));
    world.Steps(SleepSteps);
    CHECK(!world.State(constraint).broken);
    CHECK(world.scene->TakeBrokenConstraints().IsEmpty());
    REQUIRE(!world.Read(body).awake);
    const Vec3d heldForce = world.State(constraint).linearForce;
    CHECK(Near(heldForce.z, weight, weight * ForceRelativeTolerance));

    REQUIRE(world.scene->SetConstraintBreak(constraint, LinearBreak(weight * BreakBelowRatio)));
    world.Steps(1);
    CHECK(!world.Read(body).awake);
    CHECK(!world.State(constraint).broken);
    CHECK(world.State(constraint).linearForce == heldForce);

    world.scene->SetBodyAwake(body, true);
    world.Steps(1);
    CHECK(world.State(constraint).broken);
    CHECK(world.scene->TakeBrokenConstraints().Size() == 1);
}

// 끊긴 constraint의 setter는 WrongContext이고 값을 바꾸지 않는다(UE는 조용히 무시). 읽기·지우기는
// 된다. 충돌 끔 쌍은 남아 끊긴 뒤에도 겹친 Static 상자를 그대로 지나 떨어진다.
TEST(Physics_ConstraintBrokenSetterRules) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    const PhysicsBodyHandle box =
        world.Body(BodyShapeElement::Box(Vec3d(OverlapBoxHalf, OverlapBoxHalf, OverlapBoxHalf)),
                   BreakScene::Location(0) - Vec3d(0.0, 0.0, OverlapBoxHalf), BodyMotion::Static);
    const double weight = world.Weight(body);
    PhysicsConstraintDesc desc;
    desc.child = body;
    desc.parent = box;
    desc.parentFrame = Frame(Vec3d(0.0, 0.0, OverlapBoxHalf));
    desc.breaking = LinearBreak(weight * BreakBelowRatio);
    desc.disableCollision = true;
    auto created = world.scene->CreateConstraint(desc);
    REQUIRE(created);
    const PhysicsConstraintHandle constraint = created.Value();
    world.Steps(1);
    REQUIRE(world.State(constraint).broken);

    CHECK(world.scene->SetConstraintLimits(constraint, AllLocked()).Error() ==
          ErrorCode::WrongContext);
    CHECK(world.scene->SetConstraintDrives(constraint, ConstraintDrives{}).Error() ==
          ErrorCode::WrongContext);
    CHECK(world.scene->SetConstraintFrames(constraint, Frame(Vec3d::Zero()), Frame(Vec3d::Zero()))
              .Error() == ErrorCode::WrongContext);
    CHECK(world.scene->SetConstraintDisableCollision(constraint, false).Error() ==
          ErrorCode::WrongContext);
    CHECK(world.scene->SetConstraintBreak(constraint, ConstraintBreakSettings{}).Error() ==
          ErrorCode::WrongContext);
    // 잘못된 값이어도 끊김을 먼저 알린다.
    CHECK(world.scene->SetConstraintBreak(constraint, LinearBreak(-1.0)).Error() ==
          ErrorCode::WrongContext);

    const double startZ = world.Read(body).location.z;
    world.Steps(FallSteps);
    const double fallSeconds = static_cast<double>(FallSteps) * StepSeconds;
    // 받친 첫 스텝 뒤 정지에서 자유 낙하한다 — 상자에 막히지 않는다.
    const double drop = 0.5 * -GravityZ * fallSeconds * fallSeconds;
    CHECK(Near(world.Read(body).location.z, startZ - drop,
               drop * FreeFallRelativeTolerance + FreeFallTolerance));

    world.scene->DestroyConstraint(constraint);
    CHECK(!world.scene->HasConstraint(constraint));
    CHECK(world.scene->ReadConstraint(constraint).Error() == ErrorCode::StaleHandle);
}

// 끊김 값 오류 표: 음수·비유한 문턱은 생성·setter 모두 InvalidArgument, 지운 handle은 StaleHandle.
TEST(Physics_ConstraintBreakErrors) {
    BreakScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    const double infinity = platform::PlatformMath::Infinity<double>();
    for (const double bad : {-1.0, nan, infinity, -InvalidHugeValue}) {
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.parentFrame = Frame(BreakScene::Location(0));
        desc.breaking.linearThreshold = bad;
        CHECK(world.scene->CreateConstraint(desc).Error() == ErrorCode::InvalidArgument);
        desc.breaking = ConstraintBreakSettings{};
        desc.breaking.angularThreshold = bad;
        CHECK(world.scene->CreateConstraint(desc).Error() == ErrorCode::InvalidArgument);
    }

    const PhysicsConstraintHandle constraint = world.Hang(body, ConstraintLimits{});
    CHECK(world.scene->SetConstraintBreak(constraint, LinearBreak(nan)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.scene->SetConstraintBreak(constraint, AngularBreak(-1.0)).Error() ==
          ErrorCode::InvalidArgument);
    // 문턱 0은 된다(조금이라도 힘을 받으면 끊긴다).
    CHECK(world.scene->SetConstraintBreak(constraint, LinearBreak(0.0)));
    world.scene->DestroyConstraint(constraint);
    CHECK(world.scene->SetConstraintBreak(constraint, ConstraintBreakSettings{}).Error() ==
          ErrorCode::StaleHandle);
}

} // namespace physics_constraint_break_tests_file
