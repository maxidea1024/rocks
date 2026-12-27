#include "../Private/SetTransformIkSolver.h"
#include "IkTestRig.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::TestRig;

// 팔 끝의 손과 손가락이다.
struct HandRig : TestRig {
    HandRig() noexcept {
        Add("arm", -1, Vec3(0.0f, 0.0f, 100.0f),
            Quat::FromUnitAxisAngle(Vec3::UnitX(), math::HalfPi<float>));
        Add("hand", 0, Vec3(40.0f, 0.0f, 0.0f));
        Add("finger", 1, Vec3(10.0f, 0.0f, 0.0f));
        AddGoal("goal", 1);
        settings.bone = Intern("hand");
        settings.goal = Intern("goal");
        Finish();
    }

    IkSolveOutcome Solve() noexcept {
        SetTransformIkSolver solver(settings);
        return Run(solver);
    }

    SetTransformIkSettings settings;
};

const Quatd HandTurn = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 1.0);

} // namespace

TEST(SetTransformIk_MovesTheBoneToTheGoal) {
    HandRig rig;
    REQUIRE(rig.ready);
    const Transform3d finger = rig.pose.Component(2);
    const Vec3d fingerInHand =
        rig.Rotation(1).UnrotateVector(finger.translation - rig.Position(1));
    const IkResolvedGoal goal{Vec3d(5.0, 6.0, 7.0), HandTurn, true};
    rig.goals[0] = goal;
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), goal.position, 1.0e-6));
    CHECK(NearRotation(rig.Rotation(1), goal.rotation, 1.0e-6));
    CHECK(NearPoint(rig.Position(2), goal.position + HandTurn.RotateVector(fingerInHand), 1.0e-4));
    CHECK(rig.IsConsistent());

    rig.settings.movesChildren = false;
    rig.Reload();
    rig.goals[0] = goal;
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), goal.position, 1.0e-6));
    CHECK(NearPoint(rig.Position(2), finger.translation, 1.0e-6));
    CHECK(NearRotation(rig.Rotation(2), finger.rotation, 1.0e-6));
    CHECK(rig.IsConsistent());
}

TEST(SetTransformIk_BlendsByTheAlphas) {
    HandRig rig;
    REQUIRE(rig.ready);
    const Vec3d hand = rig.Position(1);
    const Quatd turned = rig.Rotation(1);
    const IkResolvedGoal goal{hand + Vec3d(8.0, 0.0, 0.0), HandTurn * turned, true};
    rig.settings.positionAlpha = 0.5f;
    rig.settings.rotationAlpha = 0.25f;
    rig.settings.alpha = 0.5f;
    rig.goals[0] = goal;
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), hand + Vec3d(2.0, 0.0, 0.0), 1.0e-6));
    CHECK(NearRotation(rig.Rotation(1), Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.125) * turned,
                       1.0e-6));

    // 하나만 켠다.
    rig.settings = {rig.settings.bone, rig.settings.goal, 0.0f, 1.0f, 1.0f, true};
    rig.Reload();
    rig.goals[0] = goal;
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(rig.Position(1) == hand);
    CHECK(NearRotation(rig.Rotation(1), goal.rotation, 1.0e-6));
    rig.settings = {rig.settings.bone, rig.settings.goal, 1.0f, 0.0f, 1.0f, true};
    rig.Reload();
    rig.goals[0] = goal;
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(1), goal.position, 1.0e-6));
    CHECK(NearRotation(rig.Rotation(1), turned, 1.0e-6));

    // 전체의 정도가 0이거나 목표를 끄면 그대로다.
    rig.settings.alpha = 0.0f;
    rig.Reload();
    rig.goals[0] = goal;
    CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
    rig.settings.alpha = 1.0f;
    rig.goals[0].isEnabled = false;
    CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
    CHECK(rig.Position(1) == hand);
}

} // namespace rocks
