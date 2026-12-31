// Physics 모듈 PH8e3 장면 시험이다(Docs/Design/PhysicsModule 8.4절): hard 한계 restitution(UE —
// 부딪힌 축 상대 속도를 −e·v로 맞춘다). 선형 축별 max·min·반경(구·원기둥)·swing(한 축·cone)·twist,
// e = 0·soft 한계·Locked 축은 되튀지 않음, 문턱(선형 0.01 cm/s·각 0.01 rad/s) 아래는 되튀지 않음,
// 실행 중 바꾼 값, 두 동적 body(상대 속도 −e·v·운동량 보존), 근사 Warning 없음. Jolt 장면을 직접
// 만들므로 Monolithic 시험(EngineTests)에서만 돈다.
#include "PhysicsConstraintSoftScene.h"

using namespace rocks;
namespace physics_constraint_restitution_tests_file {

using namespace physics_constraint_soft_scene;

namespace {

// 선형 한계(cm)·각 한계(도)다.
constexpr double LinearLimit = 10.0;
constexpr double AngularLimitDegrees = 10.0;
// 한계에 들어가는 속도다(선형은 6스텝·각은 5스텝쯤 뒤에 부딪힌다).
constexpr double EntrySpeed = 100.0; // cm/s
constexpr double EntrySpin = 2.0;    // rad/s
// 시험하는 restitution이다(0은 되튀지 않는다).
constexpr double HalfRestitution = 0.5;
constexpr double FullRestitution = 1.0;
// 부딪히기를 기다리는 최대 스텝 수다.
constexpr int HitMaxSteps = 60;
// 부딪힌 것으로 보는 접근 속도 비율이다(힘이 없으므로 부딪히기 전에는 그대로다).
constexpr double HitSpeedRatio = 0.5;
// 되튄 속도와 다른 방향 속도의 상대 허용 오차다(혼자 부딪히면 Jolt 속도 단계가 정확히 맞춘다).
constexpr double BounceRelativeTolerance = 0.01;
// soft 한계 비교 시험: UE 기본 선형 soft 값·각 soft 값(임계에 가까운 감쇠)과 지켜보는 스텝 수다.
constexpr double SoftAngularStiffness = 0.002;
constexpr double SoftAngularDamping = 0.03;
constexpr double SoftLinearDamping = 15.0;
constexpr int SoftCompareSteps = 60;
// 같은 계산이므로 restitution 값과 무관하게 같은 궤적이어야 한다(허용 오차는 출력 반올림만).
constexpr double SameTrajectoryTolerance = 1e-9;
// 문턱 시험: 시작할 때 한계 밖 거리(cm·rad), 문턱(UE 0.01) 아래·위 접근 속도, 문턱 아래에서 남는
// 속도 허용 오차(hard 한계가 0으로 맞춘다)와 위에서 되튄 속도의 상대 허용 오차(float m/s 반올림)다.
constexpr double StartBeyond = 0.5;
constexpr double StartBeyondRadians = 0.05;
constexpr double SlowApproach = 0.005;
constexpr double FastApproach = 0.02;
constexpr double SlowResidualTolerance = 0.001;
constexpr double FastBounceRelativeTolerance = 0.05;
// 두 동적 body 시험: 자식 자리(부모 기준 — 구끼리 닿지 않는 간격)다.
const Vec3d PairOffset(60.0, 0.0, 0.0);
// 힘 시험: 한계 쪽 하중 가속도(cm/s²)와 각가속도(rad/s²), 시작할 때 한계 밖 거리(cm·rad — 첫
// 스텝부터 한계가 활성이게)다. 속도는 힘 적용 뒤 값(a·dt)이 접근 속도다(UE Init 속도).
constexpr double LoadAcceleration = 500.0;
constexpr double LoadAngularAcceleration = 30.0;
constexpr double LoadStartBeyond = 0.01;
constexpr double LoadStartBeyondRadians = 0.001;
// 사슬 시험: 두 body가 같은 하중 가속도를 받으면(중력과 같은 꼴) 한계의 상대 속도는 0이라 되튀지
// 않는다. 지켜보는 스텝 수와 끝에 남는 속도 허용 오차(cm/s)다.
constexpr int ChainSteps = 120;
constexpr double ChainRestTolerance = 0.1;
// 팔 시험: frame 점이 질량 중심에서 떨어진 거리(cm — 한계 축에 수직이라 부딪히면 돈다)와 frame 점
// 속도의 상대 허용 오차(한 스텝 동안 팔이 도는 만큼)다.
const Vec3d ArmOffset(0.0, 0.0, SphereRadius);
constexpr double ArmBounceRelativeTolerance = 0.03;

// 선형 Limited 축 mask(bit 0 = X)와 hard 한계 restitution으로 한계를 만든다(나머지 축 Locked).
ConstraintLimits LinearLimits(uint32 limitedAxes, double restitution) noexcept {
    ConstraintLimits limits;
    ConstraintMotion* axes[] = {&limits.linearX, &limits.linearY, &limits.linearZ};
    for (uint32 axis = 0; axis < 3; ++axis) {
        *axes[axis] = (limitedAxes & (1u << axis)) != 0 ? ConstraintMotion::Limited
                                                        : ConstraintMotion::Locked;
    }

    limits.linearLimit = LinearLimit;
    limits.linearSoft = ConstraintSoftLimit{false, 0.0, 0.0, restitution};
    return limits;
}

// 각 운동 셋(swing1 = Z, swing2 = Y, twist = X)과 hard 한계 restitution으로 한계를 만든다.
ConstraintLimits AngularLimits(ConstraintMotion swing1, ConstraintMotion swing2,
                               ConstraintMotion twist, double restitution) noexcept {
    ConstraintLimits limits;
    limits.swing1 = swing1;
    limits.swing2 = swing2;
    limits.twist = twist;
    limits.swing1LimitDegrees = AngularLimitDegrees;
    limits.swing2LimitDegrees = AngularLimitDegrees;
    limits.twistLimitDegrees = AngularLimitDegrees;
    limits.swingSoft = ConstraintSoftLimit{false, 0.0, 0.0, restitution};
    limits.twistSoft = ConstraintSoftLimit{false, 0.0, 0.0, restitution};
    return limits;
}

// 부딪힌 뒤 처음 스텝의 속도다: direction 방향 성분과 나머지 성분 크기.
struct Hit {
    bool hit = false;
    double along = 0.0;
    double across = 0.0;
};

// 접근 속도가 처음으로 HitSpeedRatio 아래로 떨어진 스텝의 속도다(angular면 각속도).
Hit WaitHit(SoftScene& world, PhysicsBodyHandle body, const Vec3d& direction, double speed,
            bool angular) noexcept {
    for (int step = 0; step < HitMaxSteps; ++step) {
        world.Steps(1);
        const BodyKinematics state = world.Read(body);
        const Vec3d velocity = angular ? state.angularVelocityRadians : state.linearVelocity;
        const double along = Dot(velocity, direction);
        if (along < speed * HitSpeedRatio) {
            return Hit{true, along, (velocity - direction * along).Length()};
        }
    }

    return Hit{};
}

// 선형 한계 경우다: Limited 축 mask와 들어가는 방향.
struct LinearCase {
    uint32 limitedAxes;
    Vec3d direction;
};

// 각 한계 경우다: 세 각 운동과 도는 축.
struct AngularCase {
    ConstraintMotion swing1;
    ConstraintMotion swing2;
    ConstraintMotion twist;
    Vec3d axis;
};

} // namespace

// 선형 hard 한계에 부딪히면 되튄 속도 = −e·v다(축별 max·min, 반경 구·원기둥 — 대각 방향). e = 0은
// 멈춘다. 다른 방향 속도는 생기지 않는다. 근사 Warning이 없다.
TEST(Physics_ConstraintLimitRestitutionLinear) {
    PhysicsWarningCapture warnings;
    REQUIRE(warnings.started);
    const LinearCase cases[] = {
        {0b001, Vec3d(1.0, 0.0, 0.0)},
        {0b001, Vec3d(-1.0, 0.0, 0.0)},
        {0b111, Vec3d(1.0, 1.0, 0.0).NormalizedOr(Vec3d::Zero())},
        {0b110, Vec3d(0.0, 1.0, -1.0).NormalizedOr(Vec3d::Zero())},
    };
    const double restitutions[] = {HalfRestitution, FullRestitution, 0.0};
    for (const LinearCase& item : cases) {
        for (double restitution : restitutions) {
            // 장면을 지울 때의 남은 constraint Warning은 세지 않는다(장면이 살아 있을 때 센다).
            const uint32 before = warnings.Warnings();
            SoftScene world;
            REQUIRE(world.scene);
            const PhysicsBodyHandle body = world.Sphere(0);
            world.Anchor(body, LinearLimits(item.limitedAxes, restitution));
            world.scene->SetBodyLinearVelocity(body, item.direction * EntrySpeed, false);
            const Hit hit = WaitHit(world, body, item.direction, EntrySpeed, false);
            CHECK(hit.hit);
            CHECK(Near(hit.along, -restitution * EntrySpeed, EntrySpeed * BounceRelativeTolerance));
            CHECK(hit.across < EntrySpeed * BounceRelativeTolerance);
            CHECK(warnings.Warnings() == before);
        }
    }
}

// 각 hard 한계에 부딪히면 되튄 각속도 = −e·ω다(twist, swing 한 축 — Z·Y, cone — Z·대각). e = 0은
// 멈춘다.
TEST(Physics_ConstraintLimitRestitutionAngular) {
    PhysicsWarningCapture warnings;
    REQUIRE(warnings.started);
    constexpr ConstraintMotion Free = ConstraintMotion::Free;
    constexpr ConstraintMotion Limited = ConstraintMotion::Limited;
    constexpr ConstraintMotion Locked = ConstraintMotion::Locked;
    const AngularCase cases[] = {
        {Free, Free, Limited, Vec3d(1.0, 0.0, 0.0)},
        {Free, Free, Limited, Vec3d(-1.0, 0.0, 0.0)},
        {Limited, Locked, Locked, Vec3d(0.0, 0.0, 1.0)},
        {Locked, Limited, Locked, Vec3d(0.0, -1.0, 0.0)},
        {Limited, Limited, Locked, Vec3d(0.0, 0.0, 1.0)},
        {Limited, Limited, Locked, Vec3d(0.0, 1.0, 1.0).NormalizedOr(Vec3d::Zero())},
    };
    const double restitutions[] = {HalfRestitution, FullRestitution, 0.0};
    for (const AngularCase& item : cases) {
        for (double restitution : restitutions) {
            // 장면을 지울 때의 남은 constraint Warning은 세지 않는다(장면이 살아 있을 때 센다).
            const uint32 before = warnings.Warnings();
            SoftScene world;
            REQUIRE(world.scene);
            const PhysicsBodyHandle body = world.Sphere(0);
            world.Anchor(body, AngularLimits(item.swing1, item.swing2, item.twist, restitution));
            world.scene->SetBodyAngularVelocity(body, item.axis * EntrySpin, false);
            const Hit hit = WaitHit(world, body, item.axis, EntrySpin, true);
            CHECK(hit.hit);
            CHECK(Near(hit.along, -restitution * EntrySpin, EntrySpin * BounceRelativeTolerance));
            CHECK(hit.across < EntrySpin * BounceRelativeTolerance);
            CHECK(warnings.Warnings() == before);
        }
    }
}

// soft 한계는 restitution을 쓰지 않는다(UE 속도 단계가 soft 축을 건너뛴다): restitution 1과 0의
// 궤적이 같다(선형 축별·반경·twist·swing). Locked 축은 restitution이 있어도 되튀지 않는다(선형 축 —
// 다른 축 Limited일 때 고정 축·모두 Locked, twist Locked·각 모두 Locked).
TEST(Physics_ConstraintLimitRestitutionIgnoredWhenSoftOrLocked) {
    const ConstraintSoftLimit linearSoft{true, DefaultConstraintSoftStiffness, SoftLinearDamping,
                                         0.0};
    const ConstraintSoftLimit angularSoft{true, SoftAngularStiffness, SoftAngularDamping, 0.0};
    struct SoftCase {
        ConstraintLimits limits;
        Vec3d velocity;
        bool angular;
    };

    SoftCase softCases[] = {
        {LinearLimits(0b001, 0.0), Vec3d(EntrySpeed, 0.0, 0.0), false},
        {LinearLimits(0b111, 0.0), Vec3d(EntrySpeed, EntrySpeed, 0.0), false},
        {AngularLimits(ConstraintMotion::Free, ConstraintMotion::Free, ConstraintMotion::Limited,
                       0.0),
         Vec3d(EntrySpin, 0.0, 0.0), true},
        {AngularLimits(ConstraintMotion::Limited, ConstraintMotion::Limited,
                       ConstraintMotion::Locked, 0.0),
         Vec3d(0.0, 0.0, EntrySpin), true},
    };
    for (SoftCase& item : softCases) {
        Vec3d end[2];
        const double restitutions[] = {FullRestitution, 0.0};
        for (int index = 0; index < 2; ++index) {
            ConstraintLimits limits = item.limits;
            limits.linearSoft = linearSoft;
            limits.swingSoft = angularSoft;
            limits.twistSoft = angularSoft;
            limits.linearSoft.restitution = restitutions[index];
            limits.swingSoft.restitution = restitutions[index];
            limits.twistSoft.restitution = restitutions[index];
            SoftScene world;
            REQUIRE(world.scene);
            const PhysicsBodyHandle body = world.Sphere(0);
            world.Anchor(body, limits);
            if (item.angular) {
                world.scene->SetBodyAngularVelocity(body, item.velocity, false);
            } else {
                world.scene->SetBodyLinearVelocity(body, item.velocity, false);
            }

            world.Steps(SoftCompareSteps);
            const BodyKinematics state = world.Read(body);
            end[index] = item.angular ? state.angularVelocityRadians : state.linearVelocity;
        }

        CHECK((end[0] - end[1]).Length() < SameTrajectoryTolerance);
    }

    // Locked 축으로 들어가는 속도는 한 스텝에 0이 된다(되튀지 않는다).
    SoftCase lockedCases[] = {
        {LinearLimits(0b001, FullRestitution), Vec3d(0.0, EntrySpeed, 0.0), false},
        {LinearLimits(0, FullRestitution), Vec3d(EntrySpeed, 0.0, 0.0), false},
        {AngularLimits(ConstraintMotion::Free, ConstraintMotion::Free, ConstraintMotion::Locked,
                       FullRestitution),
         Vec3d(EntrySpin, 0.0, 0.0), true},
        {AngularLimits(ConstraintMotion::Locked, ConstraintMotion::Locked, ConstraintMotion::Locked,
                       FullRestitution),
         Vec3d(EntrySpin, 0.0, 0.0), true},
    };
    for (SoftCase& item : lockedCases) {
        SoftScene world;
        REQUIRE(world.scene);
        const PhysicsBodyHandle body = world.Sphere(0);
        world.Anchor(body, item.limits);
        const double speed = item.velocity.Length();
        if (item.angular) {
            world.scene->SetBodyAngularVelocity(body, item.velocity, false);
        } else {
            world.scene->SetBodyLinearVelocity(body, item.velocity, false);
        }

        world.Steps(1);
        const BodyKinematics state = world.Read(body);
        const Vec3d velocity = item.angular ? state.angularVelocityRadians : state.linearVelocity;
        CHECK(velocity.Length() < speed * BounceRelativeTolerance);
    }
}

// 접근 속도가 문턱(UE 선형 0.01 cm/s·각 0.01 rad/s) 이하면 되튀지 않고 넘으면 되튄다: 한계 밖에서
// 바깥으로 움직이는 body(선형 축별·반경·twist, e = 1)의 한 스텝 뒤 속도.
TEST(Physics_ConstraintLimitRestitutionThreshold) {
    const double approaches[] = {SlowApproach, FastApproach};
    const uint32 masks[] = {0b001, 0b111};
    for (uint32 mask : masks) {
        for (double approach : approaches) {
            SoftScene world;
            REQUIRE(world.scene);
            const PhysicsBodyHandle body = world.Sphere(0);
            PhysicsConstraintDesc desc;
            desc.child = body;
            desc.parentFrame =
                At(world.Read(body).location - Vec3d(LinearLimit + StartBeyond, 0.0, 0.0));
            desc.limits = LinearLimits(mask, FullRestitution);
            REQUIRE(world.scene->CreateConstraint(desc));
            world.scene->SetBodyLinearVelocity(body, Vec3d(approach, 0.0, 0.0), false);
            world.Steps(1);
            const double velocity = world.Read(body).linearVelocity.x;
            if (approach < FastApproach) {
                CHECK(math::Abs(velocity) < SlowResidualTolerance);
            } else {
                CHECK(Near(velocity, -approach, approach * FastBounceRelativeTolerance));
            }
        }
    }

    const double limit = math::DegreesToRadians(AngularLimitDegrees);
    for (double approach : approaches) {
        SoftScene world;
        REQUIRE(world.scene);
        const PhysicsBodyHandle body = world.Sphere(0);
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.parentFrame =
            Transform(Quatd::FromUnitAxisAngle(Vec3d::Forward(), limit + StartBeyondRadians),
                      world.Read(body).location, Vec3d::One());
        desc.limits = AngularLimits(ConstraintMotion::Free, ConstraintMotion::Free,
                                    ConstraintMotion::Limited, FullRestitution);
        auto created = world.scene->CreateConstraint(desc);
        REQUIRE(created);
        // 자식이 부모 기준으로 도는 쪽이 한계 밖 쪽이다(부호는 읽어서 정한다).
        const double twist = world.State(created.Value()).twistRadians;
        CHECK(math::Abs(twist) > limit);
        const double side = twist > 0.0 ? 1.0 : -1.0;
        world.scene->SetBodyAngularVelocity(body, Vec3d(side * approach, 0.0, 0.0), false);
        world.Steps(1);
        const double spin = world.Read(body).angularVelocityRadians.x * side;
        if (approach < FastApproach) {
            CHECK(math::Abs(spin) < SlowResidualTolerance);
        } else {
            CHECK(Near(spin, -approach, approach * FastBounceRelativeTolerance));
        }
    }
}

// 실행 중 SetConstraintLimits로 바꾼 restitution이 바로 쓰인다(만들 때 0 → 0.5, 다시 0).
TEST(Physics_ConstraintLimitRestitutionChangeAtRuntime) {
    const double restitutions[] = {HalfRestitution, 0.0};
    for (double restitution : restitutions) {
        SoftScene world;
        REQUIRE(world.scene);
        const PhysicsBodyHandle body = world.Sphere(0);
        const PhysicsConstraintHandle constraint =
            world.Anchor(body, LinearLimits(0b001, HalfRestitution - restitution));
        CHECK(world.scene->SetConstraintLimits(constraint, LinearLimits(0b001, restitution)));
        const Vec3d direction(1.0, 0.0, 0.0);
        world.scene->SetBodyLinearVelocity(body, direction * EntrySpeed, false);
        const Hit hit = WaitHit(world, body, direction, EntrySpeed, false);
        CHECK(hit.hit);
        CHECK(Near(hit.along, -restitution * EntrySpeed, EntrySpeed * BounceRelativeTolerance));
    }
}

// 접근 속도는 그 스텝의 힘을 받은 뒤 속도다(UE Init 속도 — Jolt 수정은 중력·힘 job 뒤에 constraint
// Setup을 돌린다): 한계 밖에 정지한 body에 한계 쪽 힘(선형 축별·반경)·토크(twist)를 주면 첫 스텝 뒤
// 속도가 −e·a·dt다(힘 전 속도 0을 읽으면 0이다).
TEST(Physics_ConstraintLimitRestitutionAfterForces) {
    const double approach = LoadAcceleration * StepSeconds;
    const uint32 masks[] = {0b001, 0b111};
    for (uint32 mask : masks) {
        SoftScene world;
        REQUIRE(world.scene);
        const PhysicsBodyHandle body = world.Sphere(0);
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.parentFrame =
            At(world.Read(body).location - Vec3d(LinearLimit + LoadStartBeyond, 0.0, 0.0));
        desc.limits = LinearLimits(mask, HalfRestitution);
        REQUIRE(world.scene->CreateConstraint(desc));
        world.Force(body, Vec3d(world.Read(body).mass * LoadAcceleration, 0.0, 0.0));
        world.Steps(1);
        CHECK(Near(world.Read(body).linearVelocity.x, -HalfRestitution * approach,
                   approach * BounceRelativeTolerance));
    }

    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    const double limit = math::DegreesToRadians(AngularLimitDegrees);
    PhysicsConstraintDesc desc;
    desc.child = body;
    desc.parentFrame =
        Transform(Quatd::FromUnitAxisAngle(Vec3d::Forward(), limit + LoadStartBeyondRadians),
                  world.Read(body).location, Vec3d::One());
    desc.limits = AngularLimits(ConstraintMotion::Free, ConstraintMotion::Free,
                                ConstraintMotion::Limited, HalfRestitution);
    auto created = world.scene->CreateConstraint(desc);
    REQUIRE(created);
    const double side = world.State(created.Value()).twistRadians > 0.0 ? 1.0 : -1.0;
    world.Torque(body, Vec3d(side * world.Inertia(body) * LoadAngularAcceleration, 0.0, 0.0));
    world.Steps(1);
    const double spin = LoadAngularAcceleration * StepSeconds;
    CHECK(Near(world.Read(body).angularVelocityRadians.x * side, -HalfRestitution * spin,
               spin * BounceRelativeTolerance));
}

// 같은 island의 다른 constraint 충격량은 접근 속도에 섞이지 않는다(UE는 모든 joint의 Init 속도를
// 풀기 전에 구한다): 월드에 묶인 A와 A–B 한계(B가 한계 밖)가 둘 다 같은 하중 가속도를 받으면 상대
// 속도는 0이라 B는 되튀지 않고 쉰다. constraint를 만든 순서 둘 다 본다(Jolt island 안 순서).
TEST(Physics_ConstraintLimitRestitutionChainAtRest) {
    for (int order = 0; order < 2; ++order) {
        SoftScene world;
        REQUIRE(world.scene);
        const PhysicsBodyHandle a = world.Sphere(0);
        const PhysicsBodyHandle b = world.SphereAt(world.Read(a).location + PairOffset);
        PhysicsConstraintDesc anchor;
        anchor.child = a;
        anchor.parentFrame = At(world.Read(a).location);
        anchor.limits = LinearLimits(0, 0.0);
        anchor.limits.swing1 = ConstraintMotion::Free;
        anchor.limits.swing2 = ConstraintMotion::Free;
        anchor.limits.twist = ConstraintMotion::Free;
        PhysicsConstraintDesc link;
        link.child = b;
        link.parent = a;
        link.parentFrame = At(PairOffset - Vec3d(LinearLimit + LoadStartBeyond, 0.0, 0.0));
        link.childFrame = At(Vec3d::Zero());
        link.limits = LinearLimits(0b001, HalfRestitution);
        link.limits.swing1 = ConstraintMotion::Free;
        link.limits.swing2 = ConstraintMotion::Free;
        link.limits.twist = ConstraintMotion::Free;
        if (order == 0) {
            REQUIRE(world.scene->CreateConstraint(anchor));
            REQUIRE(world.scene->CreateConstraint(link));
        } else {
            REQUIRE(world.scene->CreateConstraint(link));
            REQUIRE(world.scene->CreateConstraint(anchor));
        }

        const double mass = world.Read(b).mass;
        world.Force(a, Vec3d(mass * LoadAcceleration, 0.0, 0.0));
        world.Force(b, Vec3d(mass * LoadAcceleration, 0.0, 0.0));
        world.Steps(ChainSteps);
        CHECK(world.Read(a).linearVelocity.Length() < ChainRestTolerance);
        CHECK(world.Read(b).linearVelocity.Length() < ChainRestTolerance);
    }
}

// frame 점이 질량 중심에서 떨어져 있어도(팔이 한계 축에 수직 — 부딪히면 돈다) 되튀는 것은 frame
// 점의 축 속도다: 부딪힌 뒤 frame 점 속도 = −e·v, 질량 중심 속도는 그보다 덜 되돌아온다(돌기 때문).
TEST(Physics_ConstraintLimitRestitutionWithArm) {
    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle body = world.Sphere(0);
    PhysicsConstraintDesc desc;
    desc.child = body;
    desc.parentFrame = At(world.Read(body).location + ArmOffset);
    desc.childFrame = At(ArmOffset);
    desc.limits = LinearLimits(0b001, HalfRestitution);
    desc.limits.swing1 = ConstraintMotion::Free;
    desc.limits.swing2 = ConstraintMotion::Free;
    desc.limits.twist = ConstraintMotion::Free;
    REQUIRE(world.scene->CreateConstraint(desc));
    world.scene->SetBodyLinearVelocity(body, Vec3d(EntrySpeed, 0.0, 0.0), false);
    // 질량 중심은 덜 되돌아오므로(유효 질량이 작다) frame 점 속도로 부딪힌 스텝을 찾는다.
    bool hit = false;
    for (int step = 0; step < HitMaxSteps && !hit; ++step) {
        world.Steps(1);
        const BodyKinematics state = world.Read(body);
        const Vec3d arm = state.rotation.RotateVector(ArmOffset);
        const Vec3d point = state.linearVelocity + Cross(state.angularVelocityRadians, arm);
        if (point.x < EntrySpeed * HitSpeedRatio) {
            hit = true;
            CHECK(Near(point.x, -HalfRestitution * EntrySpeed,
                       EntrySpeed * ArmBounceRelativeTolerance));
            CHECK(state.linearVelocity.x > point.x);
            CHECK(state.angularVelocityRadians.Length() > 0.0);
        }
    }

    CHECK(hit);
}

// 두 동적 body 사이 twist 한계: 상대 각속도가 −e·ω로 바뀌고 각운동량은 그대로다(같은 구 — 자식
// (1 − e)·ω/2, 부모 (1 + e)·ω/2).
TEST(Physics_ConstraintLimitRestitutionTwistBetweenDynamicBodies) {
    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle parent = world.Sphere(0);
    const PhysicsBodyHandle child = world.SphereAt(world.Read(parent).location + PairOffset);
    PhysicsConstraintDesc desc;
    desc.child = child;
    desc.parent = parent;
    desc.parentFrame = At(PairOffset);
    desc.childFrame = At(Vec3d::Zero());
    desc.limits = AngularLimits(ConstraintMotion::Free, ConstraintMotion::Free,
                                ConstraintMotion::Limited, HalfRestitution);
    REQUIRE(world.scene->CreateConstraint(desc));
    const Vec3d axis(1.0, 0.0, 0.0);
    world.scene->SetBodyAngularVelocity(child, axis * EntrySpin, false);
    const Hit hit = WaitHit(world, child, axis, EntrySpin, true);
    CHECK(hit.hit);
    const double half = EntrySpin * 0.5;
    const double tolerance = EntrySpin * BounceRelativeTolerance;
    CHECK(Near(hit.along, half * (1.0 - HalfRestitution), tolerance));
    CHECK(Near(world.Read(parent).angularVelocityRadians.x, half * (1.0 + HalfRestitution),
               tolerance));
}

// 두 동적 body 사이 한계: 상대 속도가 −e·v로 바뀌고 질량 중심 속도는 그대로다(같은 질량 — 자식
// (1 − e)·v/2, 부모 (1 + e)·v/2). frame 점이 두 질량 중심을 잇는 선 위라 회전은 생기지 않는다.
TEST(Physics_ConstraintLimitRestitutionBetweenDynamicBodies) {
    SoftScene world;
    REQUIRE(world.scene);
    const PhysicsBodyHandle parent = world.Sphere(0);
    const PhysicsBodyHandle child = world.SphereAt(world.Read(parent).location + PairOffset);
    PhysicsConstraintDesc desc;
    desc.child = child;
    desc.parent = parent;
    desc.parentFrame = At(PairOffset);
    desc.childFrame = At(Vec3d::Zero());
    desc.limits = LinearLimits(0b001, HalfRestitution);
    desc.limits.swing1 = ConstraintMotion::Free;
    desc.limits.swing2 = ConstraintMotion::Free;
    desc.limits.twist = ConstraintMotion::Free;
    REQUIRE(world.scene->CreateConstraint(desc));
    const Vec3d direction(1.0, 0.0, 0.0);
    world.scene->SetBodyLinearVelocity(child, direction * EntrySpeed, false);
    const Hit hit = WaitHit(world, child, direction, EntrySpeed, false);
    CHECK(hit.hit);
    const double half = EntrySpeed * 0.5;
    const double tolerance = EntrySpeed * BounceRelativeTolerance;
    CHECK(Near(hit.along, half * (1.0 - HalfRestitution), tolerance));
    CHECK(Near(world.Read(parent).linearVelocity.x, half * (1.0 + HalfRestitution), tolerance));
    CHECK(world.Read(parent).angularVelocityRadians.Length() < tolerance);
    CHECK(world.Read(child).angularVelocityRadians.Length() < tolerance);
}

} // namespace physics_constraint_restitution_tests_file
