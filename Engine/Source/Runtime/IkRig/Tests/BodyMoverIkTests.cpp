#include "../Private/BodyMoverIkSolver.h"
#include "IkTestRig.h"
#include "IkUeReference.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;
using ik_test::TestRig;

constexpr double BodyTolerance = 1.0e-4;
constexpr usize FootCount = 4;

// 루트 아래에 몸통이 있고 그 아래 발이 넷이다. 발은 중심에서 X, Y 방향으로 50이다.
//   0 root ─ 1 body ─ 2–5 foot
struct FourLegs : TestRig {
    FourLegs() noexcept : settings(allocator) {
        static constexpr const char* FootNames[] = {"foot0", "foot1", "foot2", "foot3"};
        const Vec3 feet[] = {Vec3(50.0f, 0.0f, -80.0f), Vec3(0.0f, 50.0f, -80.0f),
                             Vec3(-50.0f, 0.0f, -80.0f), Vec3(0.0f, -50.0f, -80.0f)};
        Add("root", -1, Vec3::Zero());
        Add("body", 0, Vec3(0.0f, 0.0f, 80.0f));
        settings.bodyBone = Intern("body");
        for (usize foot = 0; foot < FootCount; ++foot) {
            AddGoal(FootNames[foot], Add(FootNames[foot], 1, feet[foot]));
            ready = ready && settings.goals.TryPushBack({Intern(FootNames[foot]), 1.0f}).IsOk();
        }

        Finish();
    }

    // 목표를 정한 뒤에 부른다.
    IkSolveOutcome Solve() noexcept {
        BodyMoverIkSettings copied(allocator);
        copied.bodyBone = settings.bodyBone;
        copied.positionAlpha = settings.positionAlpha;
        copied.positionPositive = settings.positionPositive;
        copied.positionNegative = settings.positionNegative;
        copied.rotationAlpha = settings.rotationAlpha;
        copied.rotationAxisAlpha = settings.rotationAxisAlpha;
        ready = ready && copied.goals.TryAppend(settings.goals.View()).IsOk();
        BodyMoverIkSolver solver(Move(copied), allocator);
        return Run(solver);
    }

    // 모든 목표를 몸통의 자리 둘레로 돌리고 옮긴다.
    void MoveGoals(const Quatd& turn, const Vec3d& move) noexcept {
        Reload();
        for (IkResolvedGoal& goal : goals) {
            goal.position = turn.RotateVector(goal.position) + move;
        }
    }

    BodyMoverIkSettings settings;
};

} // namespace

TEST(BodyMoverIk_MatchesUnreal) {
    RandomStream random(51);
    for (int32 trial = 0; trial < 300; ++trial) {
        FourLegs rig;
        REQUIRE(rig.ready);
        // 뼈대를 통째로 기울인다. 결과는 component 공간에서 견준다.
        rig.local[0].rotation = Quat(RandomRotation(random));
        rig.Reload();
        Vec3d initial[FootCount];
        Vec3d current[FootCount];
        Vec3d offset = Vec3d::Zero();
        for (usize foot = 0; foot < FootCount; ++foot) {
            const float influence = static_cast<float>(random.NextDouble01() * 2.0);
            rig.settings.goals[foot].influence = influence;
            initial[foot] = rig.goals[foot].position;
            rig.goals[foot].position += RandomVector(random, trial % 2 == 0 ? 10.0 : 60.0);
            current[foot] = initial[foot] + (rig.goals[foot].position - initial[foot]) *
                                                static_cast<double>(influence);
            offset += (current[foot] - initial[foot]) * 0.25;
        }

        const Transform3d body = rig.pose.Component(1);
        const Quatd turn = ik_test::ReferenceRotationFromPoints(initial, current);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(NearPoint(rig.Position(1), body.translation + offset, BodyTolerance));
        CHECK(NearRotation(rig.Rotation(1), turn * body.rotation, BodyTolerance));
        CHECK(rig.IsConsistent());
        CHECK(rig.Position(0) == Vec3d::Zero());
    }
}

TEST(BodyMoverIk_FollowsARigidMove) {
    RandomStream random(52);
    for (int32 trial = 0; trial < 100; ++trial) {
        FourLegs rig;
        REQUIRE(rig.ready);
        const Quatd turn = Quatd::FromUnitAxisAngle(
            RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX()), random.NextDouble01() * 2.0);
        const Vec3d move = RandomVector(random, 40.0);
        rig.MoveGoals(turn, move);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        // 몸통이 발과 함께 돌면 발의 중심에서 몸통까지는 돌지 않는다(UE와 같다).
        CHECK(NearPoint(rig.Position(1), Vec3d(0.0, 0.0, 80.0) + move, BodyTolerance));
        CHECK(NearRotation(rig.Rotation(1), turn, BodyTolerance));
    }
}

TEST(BodyMoverIk_WeighsEachDirection) {
    FourLegs rig;
    REQUIRE(rig.ready);
    rig.settings.positionPositive = Vec3(0.5f, 1.0f, 0.0f);
    rig.settings.positionNegative = Vec3(1.0f, 0.25f, 0.75f);
    rig.settings.positionAlpha = 0.5f;
    rig.MoveGoals(Quatd::Identity(), Vec3d(10.0, 10.0, 10.0));
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), Vec3d(2.5, 5.0, 80.0), BodyTolerance));
    rig.MoveGoals(Quatd::Identity(), Vec3d(-10.0, -10.0, -10.0));
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), Vec3d(-5.0, -1.25, 76.25), BodyTolerance));
    // 위로만 옮기는 목표는 몫이 0이면 아무것도 바꾸지 않는다.
    rig.settings.rotationAlpha = 0.0f;
    rig.MoveGoals(Quatd::Identity(), Vec3d(0.0, 0.0, 10.0));
    CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
}

TEST(BodyMoverIk_WeighsEachRotationAxis) {
    constexpr double Angle = 0.4;
    const Vec3d axes[] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    for (usize axis = 0; axis < 3; ++axis) {
        for (usize kept = 0; kept < 3; ++kept) {
            FourLegs rig;
            REQUIRE(rig.ready);
            rig.settings.rotationAxisAlpha =
                Vec3(kept == 0 ? 0.5f : 0.0f, kept == 1 ? 0.5f : 0.0f, kept == 2 ? 0.5f : 0.0f);
            rig.MoveGoals(Quatd::FromUnitAxisAngle(axes[axis], Angle), Vec3d(1.0, 0.0, 0.0));
            CHECK(rig.Solve() == IkSolveOutcome::Changed);
            CHECK(
                NearRotation(rig.Rotation(1),
                             Quatd::FromUnitAxisAngle(axes[axis], axis == kept ? Angle * 0.5 : 0.0),
                             BodyTolerance));
        }
    }

    FourLegs rig;
    REQUIRE(rig.ready);
    rig.settings.rotationAlpha = 0.5f;
    rig.MoveGoals(Quatd::FromUnitAxisAngle(Vec3d::UnitX(), Angle), Vec3d::Zero());
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearRotation(rig.Rotation(1), Quatd::FromUnitAxisAngle(Vec3d::UnitX(), Angle * 0.5),
                       BodyTolerance));
}

TEST(BodyMoverIk_SkipsTheGoalsItCannotUse) {
    FourLegs rig;
    REQUIRE(rig.ready);
    // 없는 목표는 빼고 나머지로 푼다.
    rig.settings.goals[1].goal = rig.Intern("missing");
    rig.goals[0].position.z += 30.0;
    rig.goals[1].position.z += 900.0;
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(rig.report.issue == IkBindIssue::MissingGoal);
    CHECK(rig.report.name == rig.Intern("missing"));
    CHECK(NearPoint(rig.Position(1), Vec3d(0.0, 0.0, 90.0), BodyTolerance));

    // 꺼진 목표도 뺀다. 하나만 남으면 옮기기만 한다.
    rig.Reload();
    rig.goals[0].position += Vec3d(5.0, 6.0, 7.0);
    rig.goals[2].isEnabled = false;
    rig.goals[3].isEnabled = false;
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), Vec3d(5.0, 6.0, 87.0), BodyTolerance));
    CHECK(NearRotation(rig.Rotation(1), Quatd::Identity(), 1.0e-9));

    rig.Reload();
    CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
    for (IkResolvedGoal& goal : rig.goals) {
        goal = {Vec3d(1.0, 2.0, 3.0), Quatd::Identity(), false};
    }

    CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
}

} // namespace rocks
