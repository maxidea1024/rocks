// Physics 모듈 PH8e1 장면 시험이다(Docs/Design/PhysicsModule 8.4절): soft 각 한계(swing·twist 한계
// spring — UE 가속도 방식, 강성 ×100000·감쇠 ×1000)의 정적 처짐(한계 + 토크 / (관성 × k), max·min
// 양쪽, swing 한 축·두 축), 진동 주기(√k), 스텝이 풀 수 없는 강성(ωdt ≥ π)은 hard — UE 기본 값은
// 팔이 긴 진자도 튕기지 않고 멈춤, 감쇠만 있는 damper, 구속 토크 읽기에 spring 몫, Locked·hard 축은
// 그대로, 근사 Warning 없음. Jolt 장면을 직접 만들므로 Monolithic 시험(EngineTests)에서만 돈다.
#include "../Private/JoltPhysicsScene.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/PhysicsConstraintDesc.h>

using namespace rocks;
namespace physics_constraint_soft_limit_tests_file {

namespace {

constexpr double StepSeconds = 1.0 / 60.0;
// 임계 감쇠에 가까운 spring이 정적 값에 닿는 데 넉넉한 스텝 수다(느린 모드 시간 상수 0.1초).
constexpr int SettleSteps = 240;
// 진동 시험에서 첫 한계 진입·이탈을 기다리는 최대 스텝 수다.
constexpr int OscillationMaxSteps = 240;
constexpr uint32 TestMaxBodies = 64;
constexpr uint32 TestMaxBodyPairs = 256;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr double SphereRadius = 20.0;
constexpr double BodySpacing = 500.0; // cm(body끼리 닿지 않는 간격)
constexpr double BodyHeight = 200.0;  // cm
// 균일한 구의 관성 계수다(I = 2/5 · m · r²).
constexpr double SolidSphereInertiaFactor = 0.4;
// UE 장면 배율이다(Chaos SoftAngularStiffnessScale·SoftAngularDampingScale — 시험이 기대를 직접
// 센다).
constexpr double UeAngularStiffnessScale = 100000.0;
constexpr double UeAngularDampingScale = 1000.0;
// 정적 처짐 시험: 낮은 강성(k = 200/s²)과 임계에 가까운 감쇠(c = 30/s, 임계 2√k ≈ 28)다(UE 값).
constexpr double SoftStiffness = 0.002;
constexpr double SoftDamping = 0.03;
constexpr double LimitDegrees = 10.0;
// 토크가 만드는 한계 밖 각(rad)이다.
constexpr double BeyondRadians = 0.2;
constexpr double DeflectionTolerance = 0.01;  // rad
constexpr double HardLimitTolerance = 0.03;   // rad(Baumgarte 보정 여유)
constexpr double LockedAngleTolerance = 0.01; // rad
constexpr double TorqueRelativeTolerance = 0.03;
// 진동 시험: 감쇠 없는 두 강성(k = 100/s²·400/s², 반주기 π/√k)과 한계에 들어가는 초기 각속도다.
constexpr double PeriodStiffnessLow = 0.001;
constexpr double PeriodStiffnessHigh = 0.004;
constexpr double EntrySpin = 1.0; // rad/s
// 반주기 허용 오차다(암시적 Euler spring은 ωdt만큼 주기가 늘어난다 — ωdt = 1/3에서 약 3.5%).
constexpr double HalfPeriodRelativeTolerance = 0.1;
// damper 시험: 한계 밖으로 더 간 각의 허용 오차(rad — 들어가는 스텝의 한 스텝 이동 v·dt를 덮는다)와
// 멈춘 것으로 보는 각속도 비율이다.
constexpr double DamperOvershootTolerance = 0.02;
constexpr double StoppedSpinRatio = 0.01;
// UE 기본 soft 값 시험: 부딪히는 각속도와 멈춘 각의 허용 오차(rad)다.
constexpr double ImpactSpin = 2.0; // rad/s
constexpr double StopAngleTolerance = 0.002;
// 부딪힌 뒤 멈추기를 기다리는 스텝 수다.
constexpr int StopSteps = 60;
// 스텝이 진동을 풀 수 있는 강성 경계(ωdt = π — UE 값 π²/(dt²·100000) ≈ 0.355) 양쪽의 UE 강성과
// 임계에 가까운 감쇠, 그 토크가 만드는 한계 밖 각(rad)이다.
constexpr double ResolvableStiffness = 0.3;   // ωdt ≈ 2.9 → soft
constexpr double UnresolvableStiffness = 0.4; // ωdt ≈ 3.3 → hard
constexpr double BoundaryDamping = 0.35;
constexpr double BoundaryBeyondRadians = 0.05;
// 팔이 긴 진자: 구속 점이 질량 중심에서 떨어진 거리(구속 점 기준 관성이 질량 중심 관성의 약 16배)와
// 중력이다.
constexpr double LeverArm = 50.0;   // cm
constexpr double GravityZ = -980.0; // cm/s²(PhysicsSettings 기본값)
// 되튐 판정: 한계에 닿은 뒤 한계 안으로 이만큼(rad) 넘게 돌아가면 되튄 것이다(속도 단계 spring으로
// 풀면 0.03 rad 넘게 돌아간다).
constexpr double BounceAngleTolerance = 0.01;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;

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

ConstraintSoftLimit Soft(double stiffness, double damping) noexcept {
    return ConstraintSoftLimit{true, stiffness, damping, 0.0};
}

// 시험 동안 Physics 범주 Warning 이상 기록을 센다(근사 Warning이 없어졌는지 — 8.4절).
struct PhysicsWarningCapture {
    PhysicsWarningCapture() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return sink.physics;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Warning && event.category == "Physics") {
                ++physics;
            }

            return Result<void>::Success();
        }

        uint32 physics = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

struct SoftScene {
    SoftScene() noexcept : floating(allocator) {
        floating.enableGravity = false;
        floating.linearDamping = 0.0f;
        floating.angularDamping = 0.0f;
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    // 떨어져 뜬 구 하나다(column번째 자리, 중력·감쇠 없음).
    PhysicsBodyHandle Sphere(int column) noexcept {
        const BodyShapeElement element = BodyShapeElement::Sphere(SphereRadius);
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = Span<const BodyShapeElement>(&element, 1);
        desc.worldTransform.translation =
            Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight);
        desc.motion = BodyMotion::Dynamic;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &floating;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // body를 지금 자리에서 월드에 묶는다(frame = body 원점 — 선형 Locked가 질량 중심을 잡는다).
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

    // 모든 고정 스텝에 작용하는 토크다(EndFrame을 부르지 않는다 — 7.1.17절).
    void Torque(PhysicsBodyHandle body, const Vec3d& torque) noexcept {
        BodyForce force;
        force.kind = BodyForceKind::Torque;
        force.value = torque;
        force.everyFixedStep = true;
        scene->ApplyBodyForce(body, force);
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

    // 구의 질량 중심 관성(kg·cm²)이다. 각 한계 part의 유효 관성이다(부모는 월드).
    double Inertia(PhysicsBodyHandle body) noexcept {
        return SolidSphereInertiaFactor * Read(body).mass * SphereRadius * SphereRadius;
    }

    // UE soft 강성으로 한계 밖 각 beyond를 만드는 토크 크기(kg·cm²/s²)다: τ = I · k · C(가속도
    // 방식).
    double TorqueFor(PhysicsBodyHandle body, double ueStiffness, double beyond) noexcept {
        return Inertia(body) * ueStiffness * UeAngularStiffnessScale * beyond;
    }

    SystemAllocator allocator;
    BodySettings floating;
    UniquePtr<physics::JoltPhysicsScene> scene;
    uint32 tags = 0;
};

// soft 한계에 처음 들어간 뒤 다시 나올 때까지의 시간(초)이다. 한계 안은 힘이 없으므로(감쇠 없는
// 뜬 구) 들어가기 전 각속도는 그대로다.
double SoftTwistHalfPeriod(double ueStiffness) noexcept {
    SoftScene world;
    CHECK(world.scene);
    if (!world.scene) {
        return 0.0;
    }

    const PhysicsBodyHandle body = world.Sphere(0);
    ConstraintLimits limits;
    limits.twist = ConstraintMotion::Limited;
    limits.twistLimitDegrees = LimitDegrees;
    limits.twistSoft = Soft(ueStiffness, 0.0);
    const PhysicsConstraintHandle constraint = world.Anchor(body, limits);
    world.scene->SetBodyAngularVelocity(body, Vec3d(EntrySpin, 0.0, 0.0), false);
    const double limit = math::DegreesToRadians(LimitDegrees);
    int entered = -1;
    int left = -1;
    for (int step = 1; step <= OscillationMaxSteps && left < 0; ++step) {
        world.Steps(1);
        const double twist = world.State(constraint).twistRadians;
        if (entered < 0) {
            // 한계 안에서는 각속도가 그대로다(힘 없음).
            if (twist <= limit) {
                CHECK(Near(world.Read(body).angularVelocityRadians.x, EntrySpin,
                           EntrySpin * TorqueRelativeTolerance));
            } else {
                entered = step;
            }
        } else if (twist <= limit) {
            left = step;
        }
    }

    CHECK(entered > 0);
    CHECK(left > entered);
    // 나올 때 각속도는 들어갈 때의 반대다(감쇠 없는 spring — 암시적 적분의 감쇠만큼 작다).
    CHECK(world.Read(body).angularVelocityRadians.x < 0.0);
    return static_cast<double>(left - entered) * StepSeconds;
}

} // namespace

// soft twist의 정적 처짐: 토크 τ를 계속 받는 구는 한계 + τ / (I · k)에서 멈춘다(UE 가속도 방식 —
// 유효 관성을 곱한 spring). min 쪽(−τ)도 같다. 같은 토크의 hard 한계는 한계에 멈춘다. 구속 토크
// 읽기는 spring이 준 토크(−τ)다. 각 soft 한계는 근사 Warning을 남기지 않는다.
TEST(Physics_ConstraintSoftTwistStaticDeflection) {
    PhysicsWarningCapture warnings;
    REQUIRE(warnings.started);
    SoftScene world;
    REQUIRE(world.scene);
    ConstraintLimits limits;
    limits.twist = ConstraintMotion::Limited;
    limits.twistLimitDegrees = LimitDegrees;
    limits.twistSoft = Soft(SoftStiffness, SoftDamping);
    ConstraintLimits hardLimits = limits;
    hardLimits.twistSoft.soft = false;
    const double sides[] = {1.0, -1.0, 1.0};
    const ConstraintLimits* configs[] = {&limits, &limits, &hardLimits};
    PhysicsBodyHandle bodies[3];
    PhysicsConstraintHandle constraints[3];
    double torques[3] = {};
    for (int index = 0; index < 3; ++index) {
        bodies[index] = world.Sphere(index);
        constraints[index] = world.Anchor(bodies[index], *configs[index]);
        torques[index] =
            sides[index] * world.TorqueFor(bodies[index], SoftStiffness, BeyondRadians);
        world.Torque(bodies[index], Vec3d(torques[index], 0.0, 0.0));
    }

    world.Steps(SettleSteps);
    const double limit = math::DegreesToRadians(LimitDegrees);
    for (int index = 0; index < 2; ++index) {
        const ConstraintState state = world.State(constraints[index]);
        CHECK(
            Near(state.twistRadians, sides[index] * (limit + BeyondRadians), DeflectionTolerance));
        CHECK(math::Abs(state.swing1Radians) < LockedAngleTolerance);
        CHECK(math::Abs(state.swing2Radians) < LockedAngleTolerance);
        CHECK(Near(state.angularTorque.x, -torques[index],
                   math::Abs(torques[index]) * TorqueRelativeTolerance));
    }

    CHECK(Near(world.State(constraints[2]).twistRadians, limit, HardLimitTolerance));
    CHECK(warnings.Warnings() == 0);
}

// soft swing의 정적 처짐: Swing1(Z축) 한 축만 Limited(Swing2 Locked — Jolt 한 축 경로, max·min)이든
// 두 축 다 Limited(두 축 경로 — 현재·한계 twist 축 사이 각)이든 한계 + τ / (I · k)에서 멈춘다.
// Locked Swing2는 soft가 없어 0에 남는다.
TEST(Physics_ConstraintSoftSwingStaticDeflection) {
    SoftScene world;
    REQUIRE(world.scene);
    ConstraintLimits single;
    single.swing1 = ConstraintMotion::Limited;
    single.swing2 = ConstraintMotion::Locked;
    single.swing1LimitDegrees = LimitDegrees;
    single.swingSoft = Soft(SoftStiffness, SoftDamping);
    ConstraintLimits both = single;
    both.swing2 = ConstraintMotion::Limited;
    both.swing2LimitDegrees = LimitDegrees;
    const double sides[] = {1.0, -1.0, 1.0};
    const ConstraintLimits* configs[] = {&single, &single, &both};
    PhysicsBodyHandle bodies[3];
    PhysicsConstraintHandle constraints[3];
    double torques[3] = {};
    for (int index = 0; index < 3; ++index) {
        bodies[index] = world.Sphere(index);
        constraints[index] = world.Anchor(bodies[index], *configs[index]);
        torques[index] =
            sides[index] * world.TorqueFor(bodies[index], SoftStiffness, BeyondRadians);
        world.Torque(bodies[index], Vec3d(0.0, 0.0, torques[index]));
    }

    world.Steps(SettleSteps);
    const double limit = math::DegreesToRadians(LimitDegrees);
    for (int index = 0; index < 3; ++index) {
        const ConstraintState state = world.State(constraints[index]);
        CHECK(
            Near(state.swing1Radians, sides[index] * (limit + BeyondRadians), DeflectionTolerance));
        CHECK(math::Abs(state.swing2Radians) < LockedAngleTolerance);
        CHECK(math::Abs(state.twistRadians) < LockedAngleTolerance);
        CHECK(Near(state.angularTorque.z, -torques[index],
                   math::Abs(torques[index]) * TorqueRelativeTolerance));
    }
}

// UE 기본 soft 값(50·5 — ωdt ≈ 37)으로 2 rad/s에 부딪힌 구는 튕겨 나가지 않고 한계에 멈춘다(스텝이
// 풀 수 없는 강성이라 hard 한계 — 8.4절).
TEST(Physics_ConstraintSoftDefaultStopsAtLimit) {
    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    ConstraintLimits limits;
    limits.twist = ConstraintMotion::Limited;
    limits.twistLimitDegrees = LimitDegrees;
    REQUIRE(limits.twistSoft.soft);
    const PhysicsConstraintHandle constraint = world.Anchor(body, limits);
    world.scene->SetBodyAngularVelocity(body, Vec3d(ImpactSpin, 0.0, 0.0), false);
    world.Steps(StopSteps);
    const double limit = math::DegreesToRadians(LimitDegrees);
    CHECK(Near(world.State(constraint).twistRadians, limit, StopAngleTolerance));
    CHECK(math::Abs(world.Read(body).angularVelocityRadians.x) < ImpactSpin * StoppedSpinRatio);
}

// 스텝이 진동을 풀 수 있는 강성(ωdt < π)은 soft, 그보다 단단하면 hard다: 같은 토크(경계 아래
// 강성으로 0.05 rad를 만드는 크기)에서 ωdt ≈ 2.9 spring은 한계 + τ / (I · k)에, ωdt ≈ 3.3 spring은
// 한계에 멈춘다.
TEST(Physics_ConstraintSoftLimitTooStiffIsHard) {
    SoftScene world;
    REQUIRE(world.scene);
    const double stiffnesses[] = {ResolvableStiffness, UnresolvableStiffness};
    PhysicsConstraintHandle constraints[2];
    for (int index = 0; index < 2; ++index) {
        const PhysicsBodyHandle body = world.Sphere(index);
        ConstraintLimits limits;
        limits.twist = ConstraintMotion::Limited;
        limits.twistLimitDegrees = LimitDegrees;
        limits.twistSoft = Soft(stiffnesses[index], BoundaryDamping);
        constraints[index] = world.Anchor(body, limits);
        const double torque = world.TorqueFor(body, ResolvableStiffness, BoundaryBeyondRadians);
        world.Torque(body, Vec3d(torque, 0.0, 0.0));
    }

    world.Steps(SettleSteps);
    const double limit = math::DegreesToRadians(LimitDegrees);
    CHECK(Near(world.State(constraints[0]).twistRadians, limit + BoundaryBeyondRadians,
               DeflectionTolerance));
    CHECK(Near(world.State(constraints[1]).twistRadians, limit, StopAngleTolerance));
}

// 팔이 긴 진자(구속 점이 질량 중심에서 50 cm)가 UE 기본 soft swing 한계에 중력으로 부딪히면 되튀지
// 않고 한계에 멈춘다. 속도 단계 spring으로 풀면 각 part 유효 관성(질량 중심 관성)이 실제보다 작아
// Gauss-Seidel이 몇 스텝 안에 수렴하지 못하고 남은 bias 속도로 되튄다 — 스텝이 풀 수 없는 강성은
// hard다(8.4절).
TEST(Physics_ConstraintSoftDefaultLongArmStops) {
    SoftScene world;
    REQUIRE(world.scene);
    world.floating.enableGravity = true;
    const PhysicsBodyHandle body = world.Sphere(0);
    ConstraintLimits limits;
    limits.swing1 = ConstraintMotion::Locked;
    limits.twist = ConstraintMotion::Locked;
    limits.swing2 = ConstraintMotion::Limited;
    limits.swing2LimitDegrees = LimitDegrees;
    REQUIRE(limits.swingSoft.soft);
    PhysicsConstraintDesc desc;
    desc.child = body;
    desc.childFrame = At(Vec3d(LeverArm, 0.0, 0.0));
    desc.parentFrame = At(world.Read(body).location + Vec3d(LeverArm, 0.0, 0.0));
    desc.limits = limits;
    auto created = world.scene->CreateConstraint(desc);
    REQUIRE(created);
    // 처음 부딪힌 뒤로는 한계 안으로 크게 되돌아가지 않는다.
    const double limit = math::DegreesToRadians(LimitDegrees);
    bool reached = false;
    double leastAfterReach = limit;
    for (int step = 0; step < SettleSteps; ++step) {
        world.Steps(1);
        const double swing = math::Abs(world.State(created.Value()).swing2Radians);
        reached = reached || swing >= limit - StopAngleTolerance;
        if (reached && swing < leastAfterReach) {
            leastAfterReach = swing;
        }
    }

    CHECK(reached);
    CHECK(leastAfterReach > limit - BounceAngleTolerance);
    const ConstraintState state = world.State(created.Value());
    // 중력을 받치는 hard 한계는 Baumgarte 보정 여유만큼 넘어 있다.
    CHECK(Near(math::Abs(state.swing2Radians), limit, HardLimitTolerance));
    const double torque = world.Read(body).mass * -GravityZ * LeverArm * math::Cos(limit);
    CHECK(Near(math::Abs(state.angularTorque.y), torque, torque * TorqueRelativeTolerance));
}

// soft twist 진동: 감쇠 없는 spring 한계에 들어간 구는 반주기 π / √k 뒤 되돌아 나온다(강성 네 배면
// 반주기 절반 — UE 가속도 방식이라 관성과 무관).
TEST(Physics_ConstraintSoftTwistOscillationPeriod) {
    const double stiffnesses[] = {PeriodStiffnessLow, PeriodStiffnessHigh};
    for (const double stiffness : stiffnesses) {
        const double expected = math::Pi<double> / math::Sqrt(stiffness * UeAngularStiffnessScale);
        const double measured = SoftTwistHalfPeriod(stiffness);
        CHECK(Near(measured, expected, expected * HalfPeriodRelativeTolerance + StepSeconds));
    }
}

// 감쇠만 있는 soft 한계(강성 0)는 Free로 내리지 않고(8.1절 강등은 둘 다 0일 때만) 한계 밖에서
// 각속도를 줄이는 damper다(UE — Jolt 한계 setup은 이것을 hard로 바꾸므로 Rocks 수정이 motor setup을
// 쓴다): 한계를 넘어 v / c쯤 더 돌고 멈추며 되돌아오지 않는다.
TEST(Physics_ConstraintSoftDamperOnlyLimit) {
    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    ConstraintLimits limits;
    limits.twist = ConstraintMotion::Limited;
    limits.twistLimitDegrees = LimitDegrees;
    limits.twistSoft = Soft(0.0, SoftDamping);
    const PhysicsConstraintHandle constraint = world.Anchor(body, limits);
    world.scene->SetBodyAngularVelocity(body, Vec3d(EntrySpin, 0.0, 0.0), false);
    world.Steps(SettleSteps);
    const double limit = math::DegreesToRadians(LimitDegrees);
    const double overshoot = EntrySpin / (SoftDamping * UeAngularDampingScale);
    // 위치로 되돌리는 힘이 없으므로 한계 밖에 남는다(hard면 한계로 보정된다).
    CHECK(Near(world.State(constraint).twistRadians, limit + overshoot, DamperOvershootTolerance));
    const double spin = world.Read(body).angularVelocityRadians.x;
    CHECK(spin >= 0.0);
    CHECK(spin < EntrySpin * StoppedSpinRatio);
}

} // namespace physics_constraint_soft_limit_tests_file
