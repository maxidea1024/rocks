#include "../Private/PoleIkSolver.h"
#include "IkTestRig.h"
#include "IkUeReference.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

namespace rocks {

namespace {

using ik_test::ChainRig;
using ik_test::MaximumReferenceBones;
using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomVector;
using ik_test::TestRig;

constexpr double PoleTolerance = 1.0e-3;

// 앞(X)으로 굽은 다리다.
struct BentLeg : TestRig {
    explicit BentLeg(float bend = 20.0f) noexcept {
        Add("hip", -1, Vec3(0.0f, 0.0f, 100.0f));
        Add("knee", 0, Vec3(bend, 0.0f, -50.0f));
        Add("foot", 1, Vec3(-bend, 0.0f, -50.0f));
        Add("toe", 2, Vec3(10.0f, 0.0f, 0.0f));
        AddGoal("goal", 1);
        settings.startBone = Intern("hip");
        settings.endBone = Intern("foot");
        settings.goal = Intern("goal");
        Finish();
    }

    IkSolveOutcome Solve(const Vec3d& goal) noexcept {
        Reload();
        goals[0].position = goal;
        PoleIkSolver solver(settings, allocator);
        return Run(solver);
    }

    PoleIkSettings settings;
};

} // namespace

TEST(PoleIk_MatchesUnreal) {
    RandomStream random(41);
    for (int32 trial = 0; trial < 300; ++trial) {
        ChainRig rig(random, 3 + static_cast<usize>(trial % 6));
        REQUIRE(rig.ready);
        Transform3d reference[MaximumReferenceBones];
        for (uint32 joint = 0; joint < rig.count; ++joint) {
            reference[joint] = rig.pose.Component(joint);
        }

        const Transform3d toe = rig.pose.Component(rig.toe);
        rig.goals[0].position = RandomVector(random, 100.0);
        ik_test::ReferenceSolvePole(Span<Transform3d>(reference, rig.count), rig.goals[0].position);
        PoleIkSolver solver({rig.start, rig.end, rig.goal, 1.0f}, rig.allocator);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        CHECK(rig.IsConsistent(PoleTolerance));
        for (uint32 joint = 0; joint < rig.count; ++joint) {
            CHECK(NearPoint(rig.Position(joint), reference[joint].translation, PoleTolerance));
            CHECK(NearRotation(rig.Rotation(joint), reference[joint].rotation, PoleTolerance));
        }

        CHECK(NearPoint(rig.Position(rig.toe), toe.translation, PoleTolerance));
    }
}

TEST(PoleIk_AlphaTurnsPartOfTheWay) {
    // 세기는 각에 곱한다. 무릎은 언제나 다리의 선에서 20만큼 떨어져 있다.
    BentLeg rig;
    REQUIRE(rig.ready);
    for (const float alpha : {0.25f, 0.5f, 1.0f}) {
        rig.settings.alpha = alpha;
        CHECK(rig.Solve(Vec3d(0.0, 300.0, 40.0)) == IkSolveOutcome::Changed);
        const double angle = math::HalfPi<double> * static_cast<double>(alpha);
        CHECK(NearPoint(rig.Position(1),
                        Vec3d(20.0 * math::Cos(angle), 20.0 * math::Sin(angle), 50.0), 1.0e-4));
        CHECK(NearPoint(rig.Position(2), Vec3d::Zero(), 1.0e-6));
        CHECK(NearRotation(rig.Rotation(2), Quatd::Identity(), 1.0e-6));
        CHECK(NearPoint(rig.Position(3), Vec3d(10.0, 0.0, 0.0), 1.0e-4));
    }

    rig.settings.alpha = 0.0f;
    CHECK(rig.Solve(Vec3d(0.0, 300.0, 40.0)) == IkSolveOutcome::Unchanged);
}

TEST(PoleIk_TurnsAroundTheLimbForAnOppositeGoal) {
    // 목표가 무릎의 반대쪽이면 다리의 축 둘레로 반 바퀴 돈다.
    BentLeg rig;
    REQUIRE(rig.ready);
    for (const double aside : {0.0, 1.0e-3, -1.0e-3, 1.0}) {
        CHECK(rig.Solve(Vec3d(-300.0, aside, 80.0)) == IkSolveOutcome::Changed);
        CHECK(NearPoint(rig.Position(1), Vec3d(-20.0, 0.0, 50.0), 0.1));
        CHECK(NearPoint(rig.Position(2), Vec3d::Zero(), 1.0e-6));
        CHECK(NearPoint(rig.Rotation(0).GetAxisZ(), Vec3d::UnitZ(), 1.0e-6));
    }
}

TEST(PoleIk_LeavesUndecidedLimbsAlone) {
    BentLeg rig;
    REQUIRE(rig.ready);
    // 목표가 다리의 선 위, 이미 바라보는 쪽, 꺼진 목표다.
    CHECK(rig.Solve(Vec3d(0.0, 0.0, 500.0)) == IkSolveOutcome::Unchanged);
    CHECK(rig.Solve(Vec3d(0.0, 0.0, 100.0)) == IkSolveOutcome::Unchanged);
    CHECK(rig.Solve(Vec3d(400.0, 0.0, 0.0)) == IkSolveOutcome::Unchanged);
    // 아주 멀리 있는 목표가 선에서 조금 벗어난 것은 방향이 아니다.
    CHECK(rig.Solve(Vec3d(0.0, 1.0e-3, 1.0e6)) == IkSolveOutcome::Unchanged);
    PoleIkSolver solver(rig.settings, rig.allocator);
    rig.Reload();
    rig.goals[0] = {Vec3d(0.0, 300.0, 0.0), Quatd::Identity(), false};
    CHECK(rig.Run(solver) == IkSolveOutcome::Unchanged);
    // 곧은 다리와, 발이 엉덩이로 돌아온 다리다.
    BentLeg straight(0.0f);
    REQUIRE(straight.ready);
    CHECK(straight.Solve(Vec3d(0.0, 300.0, 0.0)) == IkSolveOutcome::Unchanged);
    straight.local[2].translation = Vec3(0.0f, 0.0f, 50.0f);
    CHECK(straight.Solve(Vec3d(0.0, 300.0, 0.0)) == IkSolveOutcome::Unchanged);
}

} // namespace rocks
