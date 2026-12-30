#include "IkTestRig.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/BranchedIk.h>
#include <TestSupport/Test.h>

// 갈라지는 사슬을 푸는 식을 시험한다(Docs/Design/ControlRig 13.7절).
namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;

constexpr usize JointCount = 10;

// 등뼈 셋(0–3) 위에서 두 팔(4–6, 7–9)이 갈라진다. 마디의 길이는 10이다.
struct TestTree {
    TestTree() noexcept {
        const Vec3d left = Vec3d(0.0, 0.8, 0.6) * 10.0;
        const Vec3d right = Vec3d(0.0, -0.8, 0.6) * 10.0;
        for (usize joint = 1; joint < JointCount; ++joint) {
            const Vec3d step = joint <= 3 ? Vec3d(0.0, 0.0, 10.0) : joint <= 6 ? left : right;
            joints[joint] = joints[parents[joint]] + step;
        }

        Measure();
    }

    void Measure() noexcept {
        for (usize joint = 1; joint < JointCount; ++joint) {
            lengths[joint] = Distance(joints[joint], joints[parents[joint]]);
        }
    }

    double Solve(Span<const BranchIkGoal> goals, const ChainIkOptions& options = {}) noexcept {
        const Vec3d root = joints[0];
        const double missed = SolveBranchedIk(
            Span<Vec3d>(joints, JointCount), Span<const uint32>(parents, JointCount),
            Span<const double>(lengths, JointCount), goals, Quatd::Identity(), options,
            Span<BranchIkWork>(work, JointCount));
        CHECK(joints[0] == root);
        double farthest = 0.0;
        for (const BranchIkGoal& goal : goals) {
            farthest = math::Max(farthest, Distance(joints[goal.joint], goal.position));
        }

        CHECK(missed == farthest);
        return missed;
    }

    bool KeepsLengths() const noexcept {
        for (usize joint = 1; joint < JointCount; ++joint) {
            if (math::Abs(Distance(joints[joint], joints[parents[joint]]) - lengths[joint]) >
                1.0e-9) {
                return false;
            }
        }

        return true;
    }

    uint32 parents[JointCount] = {0, 0, 1, 2, 3, 4, 5, 3, 7, 8};
    Vec3d joints[JointCount];
    double lengths[JointCount] = {};
    BranchIkWork work[JointCount];
};

ChainIkOptions Patient() noexcept {
    ChainIkOptions options;
    options.precision = 0.01;
    options.maxIterations = 500;
    return options;
}

} // namespace

TEST(BranchedIk_ReachesEveryGoal) {
    RandomStream random(3);
    for (int32 round = 0; round < 200; ++round) {
        TestTree tree;
        const BranchIkGoal goals[] = {
            {6, Vec3d(0.0, 15.0, 35.0) + RandomVector(random, 6.0)},
            {9, Vec3d(0.0, -15.0, 35.0) + RandomVector(random, 6.0)},
        };
        CHECK(tree.Solve(goals, Patient()) <= 0.02);
        CHECK(tree.KeepsLengths());
    }
}

// 한 팔만 끌면 다른 팔은 목표를 지키고, 목표의 순서는 결과를 바꾸지 않는다.
TEST(BranchedIk_DoesNotDependOnTheGoalOrder) {
    TestTree first;
    TestTree second;
    const Vec3d left(5.0, 20.0, 30.0);
    const Vec3d right = first.joints[9];
    const BranchIkGoal ordered[] = {{6, left}, {9, right}};
    const BranchIkGoal swapped[] = {{9, right}, {6, left}};
    CHECK(first.Solve(ordered) == second.Solve(swapped));
    for (usize joint = 0; joint < JointCount; ++joint) {
        CHECK(NearPoint(first.joints[joint], second.joints[joint], 1.0e-9));
    }
}

// 다른 목표의 조상도 자기 목표를 따른다.
TEST(BranchedIk_FollowsAGoalAboveAnother) {
    TestTree tree;
    const BranchIkGoal goals[] = {{3, Vec3d(8.0, 0.0, 26.0)}, {6, Vec3d(8.0, 18.0, 34.0)}};
    CHECK(tree.Solve(goals, Patient()) <= 0.02);
    CHECK(tree.KeepsLengths());
}

// 곧은 등뼈와 곧은 팔도 접힌다.
TEST(BranchedIk_BendsStraightSections) {
    TestTree tree;
    const BranchIkGoal goals[] = {{6, Vec3d(0.0, 12.0, 21.0)}, {9, Vec3d(0.0, -12.0, 21.0)}};
    CHECK(tree.Solve(goals, Patient()) <= 0.02);
    CHECK(tree.KeepsLengths());

    // 갈라지지 않은 사슬 하나도 같다.
    TestTree spine;
    const BranchIkGoal down[] = {{3, Vec3d(0.0, 0.0, 15.0)}};
    CHECK(spine.Solve(down, Patient()) <= 0.02);
}

TEST(BranchedIk_StretchesTowardGoalsOutOfReach) {
    TestTree tree;
    const BranchIkGoal far[] = {{6, Vec3d(0.0, 0.0, 1000.0)}};
    CHECK(math::Abs(tree.Solve(far, Patient()) - 940.0) < 0.1);
    CHECK(tree.KeepsLengths());
    // 이미 닿아 있으면 그대로다.
    TestTree still;
    const BranchIkGoal here[] = {{6, still.joints[6] + Vec3d(0.5, 0.0, 0.0)}};
    const Vec3d elbow = still.joints[5];
    CHECK(still.Solve(here) == 0.5);
    CHECK(still.joints[5] == elbow);
    CHECK(still.Solve({}) == 0.0);
}

TEST(BranchedIk_SurvivesDegenerateTrees) {
    TestTree tree;
    tree.joints[2] = tree.joints[1];
    tree.joints[5] = tree.joints[4];
    tree.joints[7] = tree.joints[3];
    tree.Measure();
    for (const Vec3d& goal : {Vec3d(), Vec3d(0.0, 0.0, 500.0), Vec3d(1.0, 2.0, 3.0)}) {
        const BranchIkGoal goals[] = {{6, goal}, {9, goal}};
        (void)tree.Solve(goals);
        CHECK(tree.KeepsLengths());
    }
}

TEST(FitChildRotation_FitsTheChildren) {
    RandomStream random(4);
    for (int32 round = 0; round < 300; ++round) {
        const Quatd turn = RandomRotation(random);
        const Vec3d center = RandomVector(random, 50.0);
        const Vec3d moved = RandomVector(random, 50.0);
        Vec3d from[4];
        Vec3d to[4];
        for (usize point = 0; point < 4; ++point) {
            from[point] = center + RandomVector(random, 20.0);
            to[point] = moved + turn.RotateVector(from[point] - center) * (1.0 + 0.1 * point);
        }

        // 넷이면 회전이 하나로 정해진다. 하나면 가장 짧은 회전이다.
        CHECK(NearRotation(FitChildRotation(from, to, center, moved), turn, 1.0e-6));
        const Quatd one =
            FitChildRotation(Span<const Vec3d>(from, 1), Span<const Vec3d>(to, 1), center, moved);
        CHECK(NearPoint(one.RotateVector((from[0] - center).NormalizedOr(Vec3d())),
                        (to[0] - moved).NormalizedOr(Vec3d()), 1.0e-9));
        CHECK(AngularDistance(one, Quatd::Identity()) <=
              AngularDistance(turn, Quatd::Identity()) + 1.0e-6);
    }

    // 좌우로 뻗은 두 자식이 꼭 반 바퀴 돌아도 갇히지 않는다.
    const Vec3d sides[] = {Vec3d(0.0, 10.0, 2.0), Vec3d(0.0, -10.0, 2.0)};
    const Vec3d turned[] = {Vec3d(0.0, -10.0, -2.0), Vec3d(0.0, 10.0, -2.0)};
    const Quatd half = FitChildRotation(sides, turned, Vec3d(), Vec3d());
    CHECK(NearPoint(half.RotateVector(sides[0]), turned[0], 1.0e-6));
    CHECK(NearPoint(half.RotateVector(sides[1]), turned[1], 1.0e-6));
    CHECK(FitChildRotation({}, {}, Vec3d(), Vec3d()) == Quatd::Identity());
}

} // namespace rocks
