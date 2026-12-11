// Physics 모듈 PH8e2 장면 시험이다(Docs/Design/PhysicsModule 8.4절): 반경 선형 한계(Limited 선형 축
// 셋이면 구, 둘이면 나머지 축 둘레 원기둥 — UE)의 반지름(대각 방향도 L, 상자 모서리가 아님), 원기둥
// 축 방향 Free·Locked, soft 반경 정적 처짐(L + 가속도 / k — 가속도 방식 ×1.5), 구속 힘에 반경 몫과
// 끊김, 선형 soft 규칙(감쇠만 있는 damper — 축별·반경, 스텝이 풀 수 없는 강성 ωdt ≥ π는 hard), 반경
// 근사 Warning 없음. Jolt 장면을 직접 만들므로 Monolithic 시험(EngineTests)에서만 돈다.
#include "PhysicsConstraintSoftScene.h"

using namespace rocks;
namespace physics_constraint_radial_limit_tests_file {

using namespace physics_constraint_soft_scene;

namespace {

// 반경 한계(cm)다.
constexpr double RadialLimit = 10.0;
// 한계에 눌러 두는 하중 가속도(cm/s² — 힘 = 질량 × 가속도)다.
constexpr double PushAcceleration = 500.0;
// 정적 값에 닿는 데 넉넉한 스텝 수다(soft 시험 느린 모드 시간 상수 약 0.1초).
constexpr int SettleSteps = 240;
// hard 한계에 멈춘 거리 허용 오차(cm — 위치 단계 보정 뒤 남는 오차)다.
constexpr double HardDistanceTolerance = 0.05;
// Locked 축에 남는 변위 허용 오차(cm)다.
constexpr double LockedTolerance = 0.05;
// 구속 힘과 하중의 상대 허용 오차다.
constexpr double ForceRelativeTolerance = 0.03;
// Free 축 등가속 거리의 상대 허용 오차다(구속은 그 축에 힘을 주지 않는다).
constexpr double FreeTravelRelativeTolerance = 0.01;
// soft 반경 시험: UE 기본 강성(k = 50 × 1.5 = 75/s²)과 임계에 가까운 감쇠(c = 15 × 1.2 = 18/s,
// 임계 2√75 ≈ 17.3), 그 하중 가속도(한계 밖 거리 = a / k = 10 cm)와 허용 오차(cm)다.
constexpr double SoftLinearStiffness = DefaultConstraintSoftStiffness;
constexpr double SoftLinearDamping = 15.0;
constexpr double SoftPushAcceleration = 750.0;
constexpr double SoftDistanceTolerance = 0.2;
// damper 시험: 한계에 들어가는 속도와 감쇠(c = 10 × 1.2 = 12/s — 한계 밖으로 v / c ≈ 8.3 cm 더
// 간다), 멈춘 것으로 보는 속도 비율이다. 한계를 넘은 첫 스텝의 이동(최대 v·dt)만큼 더 갈 수 있다.
constexpr double EntrySpeed = 100.0; // cm/s
constexpr double DamperDamping = 10.0;
constexpr double StoppedSpeedRatio = 0.01;
constexpr double DamperOvershootTolerance = 0.1; // cm(v·dt/2를 더한 값의 여유)
// 스텝이 진동을 풀 수 있는 강성 경계(ωdt = π — UE 값 π²/(dt²·1.5) ≈ 23700) 양쪽의 UE 강성과 임계에
// 가까운 감쇠, 풀 수 있는 쪽이 한계 밖으로 가는 거리(cm)와 그 하중 가속도다.
constexpr double ResolvableStiffness = 20000.0;   // ωdt ≈ 2.9 → soft
constexpr double UnresolvableStiffness = 28000.0; // ωdt ≈ 3.4 → hard
constexpr double BoundaryDamping = 290.0;
constexpr double BoundaryBeyond = 0.5;
// 원 궤도 시험: 처음 접선 빠르기(구심 가속도 v²/L = 250 cm/s²), 지켜보는 스텝 수(8초 — 빠르기가
// 절반쯤으로 준다), 반지름·빠르기(모델 대비)·구심력 허용 오차다.
constexpr double OrbitSpeed = 50.0; // cm/s
constexpr int OrbitSteps = 480;
constexpr double OrbitRadiusTolerance = 0.1; // cm
constexpr double OrbitSpeedRelativeTolerance = 0.02;
constexpr double OrbitForceRelativeTolerance = 0.05;
// 두 동적 body 시험: 자식 자리(부모 기준 — 구끼리 닿지 않는 간격), 부모 frame 점(부모 원점 기준 —
// 두 구 사이 위쪽), frame 점 최대 거리 허용 오차(cm — 부딪힌 뒤 두 body가 ω ≈ 5 rad/s로 흔들려 팔
// 끝 frame 점이 스텝마다 ω²·r·dt² ≈ 0.25 cm 바깥으로 돌고, 위치 단계 Baumgarte가 일부만 되돌린다 —
// 부딪힌 뒤 시험에서 최대 0.4 cm)와 질량 중심 속도 상대 허용 오차다.
const Vec3d PairOffset(60.0, 0.0, 0.0);
const Vec3d PairParentArm(30.0, 0.0, SphereRadius);
constexpr double PairDistanceTolerance = 0.5;
// 한계에 닿는 스텝(약 11)과 그 뒤 넘은 거리가 되돌아오는 데 넉넉한 스텝 수다.
constexpr int PairImpactSteps = 30;
constexpr double PairSpeedRelativeTolerance = 0.01;
// 끊김 시험: 하중에 곱한 문턱이다(낮은 쪽은 끊기고 높은 쪽은 견딘다). 한계는 넘었을 때만 켜지므로
// (Jolt 축 한계와 같다) 위치 반올림으로 한계 바로 안에 든 스텝은 힘이 0이고 다음 스텝에 두 스텝치
// 운동량, 곧 하중의 두 배를 받는다. 견디는 문턱은 그 위인 세 배다(PhysicsModule 10.6절 — double
// 위치 build에서 실제로 났다).
constexpr double BreakingThresholdRatio = 0.5;
constexpr double HoldingThresholdRatio = 3.0;
// 그 몰림의 상한이다: 견디는 쪽 힘은 스텝마다 하중의 두 배(반올림·적분 여유 5%)를 넘지 않는다
// (3배 문턱이 다른 회귀를 가리지 않게 — PH10 리뷰 반영).
constexpr double CatchUpForceRatio = 2.0;
constexpr double CatchUpForceTolerance = 0.05;

// 선형 Limited 축 mask(bit 0 = X)와 나머지 선형 축 운동으로 한계를 만든다.
ConstraintLimits LinearLimits(uint32 limitedAxes, ConstraintMotion others, double limit) noexcept {
    ConstraintLimits limits;
    ConstraintMotion* axes[] = {&limits.linearX, &limits.linearY, &limits.linearZ};
    for (uint32 axis = 0; axis < 3; ++axis) {
        *axes[axis] = (limitedAxes & (1u << axis)) != 0 ? ConstraintMotion::Limited : others;
    }

    limits.linearLimit = limit;
    return limits;
}

// mask 축 성분만 남긴 벡터다.
Vec3d Project(const Vec3d& value, uint32 axes) noexcept {
    return Vec3d((axes & 1u) != 0 ? value.x : 0.0, (axes & 2u) != 0 ? value.y : 0.0,
                 (axes & 4u) != 0 ? value.z : 0.0);
}

// body의 묶은 자리(Anchor가 잡은 처음 자리)에서의 변위다.
Vec3d Displacement(SoftScene& world, PhysicsBodyHandle body, const Vec3d& anchor) noexcept {
    return world.Read(body).location - anchor;
}

} // namespace

// 구 한계(선형 Limited 셋): 대각 방향 하중도 X 방향 하중도 반지름 L에서 멈춘다(축마다 상자면 대각은
// √3·L까지 간다). 구속 힘은 하중과 크기가 같고 반대 방향이며(반경 몫이 힘 읽기에 들어간다), 반경
// 근사 Warning은 없다.
TEST(Physics_ConstraintRadialSphereLimit) {
    PhysicsWarningCapture warnings;
    REQUIRE(warnings.started);
    SoftScene world;
    REQUIRE(world.scene);
    const Vec3d directions[] = {Vec3d(1.0, 1.0, 1.0).NormalizedOr(Vec3d::Zero()),
                                Vec3d(1.0, 0.0, 0.0),
                                Vec3d(-1.0, 1.0, 0.0).NormalizedOr(Vec3d::Zero())};
    constexpr int Count = 3;
    PhysicsBodyHandle bodies[Count];
    PhysicsConstraintHandle constraints[Count];
    Vec3d anchors[Count];
    Vec3d loads[Count];
    for (int index = 0; index < Count; ++index) {
        bodies[index] = world.Sphere(index);
        anchors[index] = world.Read(bodies[index]).location;
        constraints[index] =
            world.Anchor(bodies[index], LinearLimits(0b111, ConstraintMotion::Locked, RadialLimit));
        loads[index] = directions[index] * (world.Read(bodies[index]).mass * PushAcceleration);
        world.Force(bodies[index], loads[index]);
    }

    world.Steps(SettleSteps);
    for (int index = 0; index < Count; ++index) {
        const Vec3d displacement = Displacement(world, bodies[index], anchors[index]);
        CHECK(Near(displacement.Length(), RadialLimit, HardDistanceTolerance));
        CHECK(Dot(displacement.NormalizedOr(Vec3d::Zero()), directions[index]) >
              1.0 - ForceRelativeTolerance);
        const Vec3d force = world.State(constraints[index]).linearForce;
        CHECK(Near(force.Length(), loads[index].Length(),
                   loads[index].Length() * ForceRelativeTolerance));
        CHECK(Dot(force.NormalizedOr(Vec3d::Zero()), directions[index]) <
              -1.0 + ForceRelativeTolerance);
    }

    CHECK(warnings.Warnings() == 0);
}

// 원기둥 한계(선형 Limited 둘): 두 축 평면의 거리가 L에서 멈추고(대각 하중도 L), 나머지 축은 Free면
// 하중 성분으로 등가속(구속이 그 축에 힘을 주지 않는다)하고 Locked면 그대로다. 세 가지 축 짝을 모두
// 보고, Free 축으로 멀리 가는 body가 다른 body에 막히지 않게 경우마다 장면을 따로 둔다.
TEST(Physics_ConstraintRadialCylinderLimit) {
    struct Case {
        uint32 limited;
        ConstraintMotion other;
    };
    const Case cases[] = {{0b110, ConstraintMotion::Free}, {0b110, ConstraintMotion::Locked},
                          {0b101, ConstraintMotion::Free}, {0b101, ConstraintMotion::Locked},
                          {0b011, ConstraintMotion::Free}, {0b011, ConstraintMotion::Locked}};
    const Vec3d direction = Vec3d(1.0, 1.0, 1.0).NormalizedOr(Vec3d::Zero());
    // 고정 스텝 symplectic Euler 등가속 거리다: x_n = a·dt²·n(n + 1)/2.
    const double axialAcceleration = PushAcceleration * direction.x;
    const double freeTravel =
        axialAcceleration * StepSeconds * StepSeconds * SettleSteps * (SettleSteps + 1) * 0.5;
    for (const Case& test : cases) {
        // 장면을 지우기 전에 센다(남은 constraint Warning은 장면 종료 때 나온다).
        PhysicsWarningCapture warnings;
        REQUIRE(warnings.started);
        SoftScene world;
        REQUIRE(world.scene);
        const PhysicsBodyHandle body = world.Sphere(0);
        const Vec3d anchor = world.Read(body).location;
        world.Anchor(body, LinearLimits(test.limited, test.other, RadialLimit));
        world.Force(body, direction * (world.Read(body).mass * PushAcceleration));
        world.Steps(SettleSteps);
        const Vec3d displacement = Displacement(world, body, anchor);
        CHECK(
            Near(Project(displacement, test.limited).Length(), RadialLimit, HardDistanceTolerance));
        const double axial = Project(displacement, ~test.limited & 0b111u).Length();
        if (test.other == ConstraintMotion::Free) {
            CHECK(Near(axial, freeTravel, freeTravel * FreeTravelRelativeTolerance));
        } else {
            CHECK(axial < LockedTolerance);
        }

        CHECK(warnings.Warnings() == 0);
    }
}

// soft 반경 한계: 대각 하중이 만드는 정적 거리는 L + a / k(가속도 방식 — 질량 중심 frame이라 유효
// 질량은 body 질량)이고, 구속 힘은 하중과 같다(spring 몫). 구와 원기둥 둘 다 본다.
TEST(Physics_ConstraintRadialSoftLimit) {
    SoftScene world;
    REQUIRE(world.scene);
    const uint32 masks[] = {0b111, 0b110};
    const Vec3d direction = Vec3d(0.0, 1.0, 1.0).NormalizedOr(Vec3d::Zero());
    PhysicsBodyHandle bodies[2];
    PhysicsConstraintHandle constraints[2];
    Vec3d anchors[2];
    double loads[2] = {};
    for (int index = 0; index < 2; ++index) {
        bodies[index] = world.Sphere(index);
        anchors[index] = world.Read(bodies[index]).location;
        ConstraintLimits limits = LinearLimits(masks[index], ConstraintMotion::Locked, RadialLimit);
        limits.linearSoft = Soft(SoftLinearStiffness, SoftLinearDamping);
        constraints[index] = world.Anchor(bodies[index], limits);
        loads[index] = world.Read(bodies[index]).mass * SoftPushAcceleration;
        world.Force(bodies[index], direction * loads[index]);
    }

    world.Steps(SettleSteps);
    const double beyond = SoftPushAcceleration / (SoftLinearStiffness * UeLinearStiffnessScale);
    for (int index = 0; index < 2; ++index) {
        const Vec3d displacement = Displacement(world, bodies[index], anchors[index]);
        CHECK(Near(displacement.Length(), RadialLimit + beyond, SoftDistanceTolerance));
        const double force = world.State(constraints[index]).linearForce.Length();
        CHECK(Near(force, loads[index], loads[index] * ForceRelativeTolerance));
    }
}

// 구속 힘의 반경 몫으로 끊긴다: 한계 위에 둔 body를 바깥으로 미는 하중의 절반 문턱은 끊기고 세 배
// 문턱은 견딘다.
TEST(Physics_ConstraintRadialLimitBreaks) {
    SoftScene world;
    REQUIRE(world.scene);
    const double ratios[] = {BreakingThresholdRatio, HoldingThresholdRatio};
    const Vec3d direction = Vec3d(1.0, -1.0, 1.0).NormalizedOr(Vec3d::Zero());
    PhysicsConstraintHandle constraints[2];
    double loads[2] = {};
    for (int index = 0; index < 2; ++index) {
        const PhysicsBodyHandle body = world.Sphere(index);
        const double load = world.Read(body).mass * PushAcceleration;
        loads[index] = load;
        PhysicsConstraintDesc desc;
        desc.child = body;
        // 처음부터 한계 위에 둔다(달려와 부딪히는 충격은 하중의 열 배가 넘는다).
        desc.parentFrame = At(world.Read(body).location - direction * RadialLimit);
        desc.limits = LinearLimits(0b111, ConstraintMotion::Locked, RadialLimit);
        desc.breaking.linearBreakable = true;
        desc.breaking.linearThreshold = load * ratios[index];
        auto created = world.scene->CreateConstraint(desc);
        REQUIRE(created);
        constraints[index] = created.Value();
        world.Force(body, direction * load);
    }

    double holdingPeak = 0.0;
    for (int step = 0; step < SettleSteps; ++step) {
        world.Steps(1);
        holdingPeak = math::Max(holdingPeak, world.State(constraints[1]).linearForce.Length());
    }

    CHECK(world.State(constraints[0]).broken);
    CHECK(!world.State(constraints[1]).broken);
    CHECK(holdingPeak <= loads[1] * CatchUpForceRatio * (1.0 + CatchUpForceTolerance));
}

// 감쇠만 있는 선형 soft 한계(강성 0)는 Free로 내리지 않고(8.1절 강등은 둘 다 0일 때만) 한계 밖에서
// 속도를 줄이는 damper다(UE — Jolt 원래는 강성 0을 hard로 둔다): 한계를 넘어 v / c쯤 더 가고 멈추며
// 되돌아오지 않는다. 축별(X 하나 Limited)과 반경(Y·Z 원기둥) 둘 다 본다.
TEST(Physics_ConstraintLinearSoftDamperOnly) {
    SoftScene world;
    REQUIRE(world.scene);
    const uint32 masks[] = {0b001, 0b110};
    const Vec3d velocities[] = {Vec3d(EntrySpeed, 0.0, 0.0), Vec3d(0.0, EntrySpeed, 0.0)};
    PhysicsBodyHandle bodies[2];
    Vec3d anchors[2];
    for (int index = 0; index < 2; ++index) {
        bodies[index] = world.Sphere(index);
        anchors[index] = world.Read(bodies[index]).location;
        ConstraintLimits limits = LinearLimits(masks[index], ConstraintMotion::Locked, RadialLimit);
        limits.linearSoft = Soft(0.0, DamperDamping);
        world.Anchor(bodies[index], limits);
        world.scene->SetBodyLinearVelocity(bodies[index], velocities[index], false);
    }

    world.Steps(SettleSteps);
    // 한계를 넘은 첫 스텝은 아직 감쇠가 없다(Setup이 step 시작 때 본다 — 평균 v·dt/2 더 간다).
    const double overshoot =
        EntrySpeed / (DamperDamping * UeLinearDampingScale) + EntrySpeed * StepSeconds * 0.5;
    const double firstStepSpread = EntrySpeed * StepSeconds * 0.5 + DamperOvershootTolerance;
    for (int index = 0; index < 2; ++index) {
        const double distance =
            Project(Displacement(world, bodies[index], anchors[index]), masks[index]).Length();
        // 위치로 되돌리는 힘이 없으므로 한계 밖에 남는다(hard면 한계로 보정된다).
        CHECK(Near(distance, RadialLimit + overshoot, firstStepSpread));
        const BodyKinematics state = world.Read(bodies[index]);
        CHECK(state.linearVelocity.Length() < EntrySpeed * StoppedSpeedRatio);
        CHECK(Dot(state.linearVelocity, velocities[index]) >= 0.0);
    }
}

// 스텝이 진동을 풀 수 있는 선형 강성(ωdt < π)은 soft, 그보다 단단하면 hard다: 같은 하중(경계 아래
// 강성으로 0.5 cm를 만드는 크기)에서 ωdt ≈ 2.9 spring은 L + a / k에, ωdt ≈ 3.4 spring은 L에 멈춘다.
TEST(Physics_ConstraintLinearSoftTooStiffIsHard) {
    SoftScene world;
    REQUIRE(world.scene);
    // 축별(X 하나 Limited)과 반경(Y·Z 원기둥 — 가장 낮은 축 spring) 각각 경계 양쪽이다.
    struct Case {
        uint32 limited;
        double stiffness;
        double expected;
    };
    const Case cases[] = {{0b001, ResolvableStiffness, RadialLimit + BoundaryBeyond},
                          {0b001, UnresolvableStiffness, RadialLimit},
                          {0b110, ResolvableStiffness, RadialLimit + BoundaryBeyond},
                          {0b110, UnresolvableStiffness, RadialLimit}};
    constexpr int Count = static_cast<int>(sizeof(cases) / sizeof(cases[0]));
    const double acceleration = BoundaryBeyond * ResolvableStiffness * UeLinearStiffnessScale;
    PhysicsBodyHandle bodies[Count];
    Vec3d anchors[Count];
    Vec3d directions[Count];
    for (int index = 0; index < Count; ++index) {
        bodies[index] = world.Sphere(index);
        anchors[index] = world.Read(bodies[index]).location;
        ConstraintLimits limits =
            LinearLimits(cases[index].limited, ConstraintMotion::Locked, RadialLimit);
        limits.linearSoft = Soft(cases[index].stiffness, BoundaryDamping);
        world.Anchor(bodies[index], limits);
        directions[index] = (cases[index].limited & 1u) != 0
                                ? Vec3d(1.0, 0.0, 0.0)
                                : Vec3d(0.0, 1.0, 1.0).NormalizedOr(Vec3d::Zero());
        world.Force(bodies[index],
                    directions[index] * (world.Read(bodies[index]).mass * acceleration));
    }

    world.Steps(SettleSteps);
    for (int index = 0; index < Count; ++index) {
        const double distance =
            Project(Displacement(world, bodies[index], anchors[index]), cases[index].limited)
                .Length();
        CHECK(Near(distance, cases[index].expected, HardDistanceTolerance));
    }
}

// 실행 중 한계를 바꾸면 반경 mask도 바뀐다(Jolt는 그 축들의 한계가 대칭·같은 값인지 본다): 구(대각
// 하중 — 반지름 L) → X 하나만 Limited(축별 — Y·Z Locked로 돌아와 x = L) → 모두 Locked(제자리) → Y·Z
// 원기둥(X Free — 반지름 L로 나가고 X로 미끄러진다). setter는 body를 깨우지 않으므로(8.3절 — UE)
// 바꿀 때마다 깨운다.
TEST(Physics_ConstraintRadialLimitChangeAtRuntime) {
    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    const Vec3d anchor = world.Read(body).location;
    const PhysicsConstraintHandle constraint =
        world.Anchor(body, LinearLimits(0b111, ConstraintMotion::Locked, RadialLimit));
    const Vec3d direction = Vec3d(1.0, 1.0, 1.0).NormalizedOr(Vec3d::Zero());
    world.Force(body, direction * (world.Read(body).mass * PushAcceleration));
    world.Steps(SettleSteps);
    CHECK(Near(Displacement(world, body, anchor).Length(), RadialLimit, HardDistanceTolerance));

    CHECK(world.scene->SetConstraintLimits(
        constraint, LinearLimits(0b001, ConstraintMotion::Locked, RadialLimit)));
    world.scene->SetBodyAwake(body, true);
    world.Steps(SettleSteps);
    Vec3d displacement = Displacement(world, body, anchor);
    CHECK(Near(displacement.x, RadialLimit, HardDistanceTolerance));
    CHECK(Project(displacement, 0b110).Length() < LockedTolerance);

    CHECK(world.scene->SetConstraintLimits(constraint,
                                           LinearLimits(0, ConstraintMotion::Locked, RadialLimit)));
    world.scene->SetBodyAwake(body, true);
    world.Steps(SettleSteps);
    CHECK(Displacement(world, body, anchor).Length() < LockedTolerance);

    CHECK(world.scene->SetConstraintLimits(
        constraint, LinearLimits(0b110, ConstraintMotion::Free, RadialLimit)));
    world.scene->SetBodyAwake(body, true);
    world.Steps(SettleSteps);
    displacement = Displacement(world, body, anchor);
    CHECK(Near(Project(displacement, 0b110).Length(), RadialLimit, HardDistanceTolerance));
    CHECK(displacement.x > RadialLimit);
}

// 원 궤도: 원기둥 한계(Y·Z, X Locked)에 닿은 채 접선 속도를 가진 body는 반지름 L 원을 돈다(반경
// 축이 스텝마다 돌고, 앞 스텝 λ가 새 축으로 warm start된다 — 구속 힘은 구심력 m·v²/L). 속도 단계
// 구속은 스텝마다 돌아간 축 방향 속도 성분을 지워 빠르기가 cos(v·dt/L)배로 준다(8.7절 — 시험은 그
// 모델과 비교한다).
TEST(Physics_ConstraintRadialLimitOrbit) {
    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    PhysicsConstraintDesc desc;
    desc.child = body;
    // 처음부터 Y 쪽 한계 위에 두고 Z 방향 접선 속도를 준다.
    desc.parentFrame = At(world.Read(body).location - Vec3d(0.0, RadialLimit, 0.0));
    desc.limits = LinearLimits(0b110, ConstraintMotion::Locked, RadialLimit);
    auto created = world.scene->CreateConstraint(desc);
    REQUIRE(created);
    const Vec3d center = desc.parentFrame.translation;
    world.scene->SetBodyLinearVelocity(body, Vec3d(0.0, 0.0, OrbitSpeed), false);
    double least = RadialLimit;
    double most = RadialLimit;
    double modelSpeed = OrbitSpeed;
    for (int step = 0; step < OrbitSteps; ++step) {
        world.Steps(1);
        modelSpeed *= math::Cos(modelSpeed * StepSeconds / RadialLimit);
        const double radius = Project(world.Read(body).location - center, 0b110).Length();
        least = math::Min(least, radius);
        most = math::Max(most, radius);
    }

    CHECK(least > RadialLimit - OrbitRadiusTolerance);
    CHECK(most < RadialLimit + OrbitRadiusTolerance);
    const BodyKinematics state = world.Read(body);
    const double speed = state.linearVelocity.Length();
    CHECK(Near(speed, modelSpeed, modelSpeed * OrbitSpeedRelativeTolerance));
    // 궤도는 YZ 평면에 남는다(X Locked).
    CHECK(math::Abs(state.location.x - center.x) < LockedTolerance);
    // 구심력 m·v²/L이 구속 힘이다.
    const double centripetal = state.mass * speed * speed / RadialLimit;
    CHECK(Near(world.State(created.Value()).linearForce.Length(), centripetal,
               centripetal * OrbitForceRelativeTolerance));
}

// 두 동적 body와 질량 중심에서 떨어진 frame(팔 — 두 frame 점이 처음에 겹친다): frame 점 사이 거리가
// 구 한계 L에 멈추고, 자식만 미는 하중으로 둘이 같이 가속한다(같은 질량 — 질량 중심 속도 a/2·t).
// 팔이 있어 반경 part가 두 body의 회전과 묶인다.
TEST(Physics_ConstraintRadialLimitBetweenDynamicBodies) {
    SoftScene world;
    REQUIRE(world.scene);
    const Vec3d parentLocation(0.0, 0.0, BodyHeight);
    const PhysicsBodyHandle parent = world.SphereAt(parentLocation);
    const PhysicsBodyHandle child = world.SphereAt(parentLocation + PairOffset);
    PhysicsConstraintDesc desc;
    desc.child = child;
    desc.parent = parent;
    desc.parentFrame = At(PairParentArm);
    desc.childFrame = At(PairParentArm - PairOffset);
    desc.limits = LinearLimits(0b111, ConstraintMotion::Locked, RadialLimit);
    auto created = world.scene->CreateConstraint(desc);
    REQUIRE(created);
    const double mass = world.Read(child).mass;
    world.Force(child, Vec3d(mass * PushAcceleration, 0.0, 0.0));
    double most = 0.0;
    for (int step = 0; step < SettleSteps; ++step) {
        world.Steps(1);
        const BodyKinematics parentState = world.Read(parent);
        const BodyKinematics childState = world.Read(child);
        // frame 점은 body 원점 + 회전된 팔이다.
        const Vec3d parentPoint =
            parentState.location + parentState.rotation.RotateVector(desc.parentFrame.translation);
        const Vec3d childPoint =
            childState.location + childState.rotation.RotateVector(desc.childFrame.translation);
        // 부딪히는 스텝은 한계를 step 시작 때만 보므로 v·dt까지 넘을 수 있다(8.7절).
        if (step >= PairImpactSteps) {
            most = math::Max(most, (childPoint - parentPoint).Length());
        }
    }

    CHECK(most > RadialLimit - PairDistanceTolerance);
    CHECK(most < RadialLimit + PairDistanceTolerance);
    const double speed = PushAcceleration * 0.5 * StepSeconds * SettleSteps;
    const double centerSpeed =
        (world.Read(parent).linearVelocity.x + world.Read(child).linearVelocity.x) * 0.5;
    CHECK(Near(centerSpeed, speed, speed * PairSpeedRelativeTolerance));
}

} // namespace physics_constraint_radial_limit_tests_file
