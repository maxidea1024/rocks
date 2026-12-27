#include "../Private/LimbIkSolver.h"
#include "IkTestRig.h"
#include "IkUeReference.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/LimbIk.h>
#include <TestSupport/Test.h>

namespace rocks {

namespace {

using ik_test::ChainRig;
using ik_test::MaximumReferenceBones;
using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;
using ik_test::TestRig;

// float으로 담은 입력을 double로 푸는 오차를 넉넉히 넘는 값이다.
constexpr double LimbTolerance = 1.0e-3;

// 무작위로 굽은 사슬을 팔다리 솔버로 푼다.
struct LimbRig : ChainRig {
    LimbRig(RandomStream& random, usize jointCount) noexcept : ChainRig(random, jointCount) {
        settings.startBone = start;
        settings.endBone = end;
        settings.goal = goal;
    }

    IkSolveOutcome Solve() noexcept {
        LimbIkSolver solver(settings, allocator);
        return Run(solver);
    }

    LimbIkSettings settings;
};

// rig를 UE의 식과 함께 풀어 견준다. 견줄 수 있었으면 참이다.
bool CompareWithReference(LimbRig& rig) noexcept {
    Transform3d reference[MaximumReferenceBones];
    double lengths[MaximumReferenceBones] = {};
    for (usize joint = 0; joint < rig.count; ++joint) {
        reference[joint] = rig.pose.Component(static_cast<uint32>(joint));
        lengths[joint] = joint == 0 ? 0.0 : rig.Length(joint);
    }

    const Vec3d hip = reference[0].translation;
    // UE는 적은 수보다 하나 적게 되풀이한다.
    const bool isAdvancing = ik_test::ReferenceSolveLimb(
        Span<Transform3d>(reference, rig.count), Span<const double>(lengths, rig.count),
        rig.goals[0].position, rig.goals[0].rotation, rig.settings.options,
        rig.settings.options.maxIterations + 1);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(rig.ready);
    CHECK(rig.IsConsistent(LimbTolerance));
    // UE에서 풀다가 멈췄거나, 시작 본이 제자리로 돌아오지 못했거나, 뼈의 길이가 달라진 것은 다르게
    // 푼다.
    if (!isAdvancing || !NearPoint(reference[0].translation, hip, 1.0e-4)) {
        return false;
    }

    for (usize joint = 1; joint < rig.count; ++joint) {
        const double length =
            Distance(reference[joint].translation, reference[joint - 1].translation);
        if (math::Abs(length - lengths[joint]) > LimbTolerance) {
            return false;
        }
    }

    for (usize joint = 0; joint < rig.count; ++joint) {
        CHECK(NearPoint(rig.Position(static_cast<uint32>(joint)), reference[joint].translation,
                        LimbTolerance));
        CHECK(NearRotation(rig.Rotation(static_cast<uint32>(joint)), reference[joint].rotation,
                           LimbTolerance));
    }

    return true;
}

Vec3d LimbKneeBend(const TestRig& rig) noexcept {
    const Vec3d axis = (rig.Position(2) - rig.Position(0)).NormalizedOr(Vec3d::Zero());
    const Vec3d knee = rig.Position(1) - rig.Position(0);
    return (knee - ProjectOntoUnit(knee, axis)).NormalizedOr(Vec3d::Zero(), 1.0e-4);
}

// 아래로 곧게 뻗은 다리다. 시작 본의 축은 회전하지 않았다.
struct StraightLeg : TestRig {
    explicit StraightLeg(float kneeOffset = 0.0f) noexcept {
        Add("hip", -1, Vec3(0.0f, 0.0f, 100.0f));
        Add("knee", 0, Vec3(kneeOffset, 0.0f, -50.0f));
        Add("foot", 1, Vec3(-kneeOffset, 0.0f, -50.0f));
        AddGoal("goal", 2);
        settings.startBone = Intern("hip");
        settings.endBone = Intern("foot");
        settings.goal = Intern("goal");
        Finish();
    }

    LimbIkSettings settings;
};

} // namespace

TEST(LimbIk_TwoBonesMatchUnreal) {
    RandomStream random(11);
    for (int32 trial = 0; trial < 400; ++trial) {
        LimbRig rig(random, 3);
        REQUIRE(rig.ready);
        const double upper = rig.Length(1);
        const double lower = rig.Length(2);
        // 닿을 수 있는 거리와 너무 먼 거리를 섞는다.
        const double nearest = math::Abs(upper - lower) + 0.5;
        const double distance = nearest + random.NextDouble01() * (upper + lower - nearest) * 1.4;
        const Vec3d direction = RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
        rig.goals[0].position = rig.Position(0) + direction * distance;
        rig.goals[0].rotation = RandomRotation(random);
        CHECK(CompareWithReference(rig));
        CHECK(NearPoint(rig.Position(2),
                        rig.Position(0) + direction * math::Min(distance, upper + lower),
                        LimbTolerance));
    }
}

TEST(LimbIk_LongLimbsMatchUnreal) {
    RandomStream random(12);
    usize compared = 0;
    for (int32 trial = 0; trial < 1200; ++trial) {
        LimbRig rig(random, 4 + static_cast<usize>(trial % 5));
        REQUIRE(rig.ready);
        LimbIkOptions& options = rig.settings.options;
        options.averagesPull = trial % 2 == 0;
        options.limitsRotation = trial % 3 == 0;
        options.minRotationAngle = static_cast<float>(random.NextDouble01() * 60.0);
        options.pullDistribution = static_cast<float>(random.NextDouble01());
        options.reachStepAlpha = static_cast<float>(0.3 + random.NextDouble01() * 0.7);
        options.maxIterations = 1 + trial % 20;
        // 멈추는 문턱을 재는 때가 UE와 다르다. 문턱을 낮춰 되풀이하는 수를 같게 한다.
        options.reachPrecision = 1.0e-4f;
        rig.goals[0].position = rig.Position(0) + RandomVector(random, rig.Reach() * 0.7);
        rig.goals[0].rotation = RandomRotation(random);
        compared += CompareWithReference(rig) ? 1 : 0;
    }

    CHECK(compared > 150);
}

TEST(LimbIk_ReachesEveryReachableGoal) {
    RandomStream random(17);
    usize late = 0;
    for (int32 trial = 0; trial < 600; ++trial) {
        LimbRig rig(random, 4 + static_cast<usize>(trial % 5));
        REQUIRE(rig.ready);
        rig.settings.options.averagesPull = trial % 2 == 0;
        rig.settings.options.pullDistribution = static_cast<float>(random.NextDouble01());
        rig.settings.options.reachStepAlpha = static_cast<float>(0.3 + random.NextDouble01() * 0.7);
        rig.settings.options.maxIterations = 60;
        const Vec3d direction = RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
        rig.goals[0].position =
            rig.Position(0) + direction * (rig.Reach() * (0.35 + random.NextDouble01() * 0.55));
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        const double missed =
            Distance(rig.Position(static_cast<uint32>(rig.count) - 1), rig.goals[0].position);
        late += missed > 0.1 ? 1 : 0;
    }

    CHECK(late == 0);
}

TEST(LimbIk_KeepsTheBoneLengthsAndTheHip) {
    RandomStream random(13);
    for (int32 trial = 0; trial < 400; ++trial) {
        LimbRig rig(random, 3 + static_cast<usize>(trial % 6));
        REQUIRE(rig.ready);
        rig.settings.options.limitsRotation = trial % 4 == 0;
        rig.settings.correctsTwist = trial % 5 == 0;
        // 접히는 것, 닿지 않는 것, 엉덩이 바로 옆을 모두 섞는다.
        rig.goals[0].position =
            rig.Position(0) + RandomVector(random, rig.Reach() * (trial % 7 == 0 ? 0.01 : 1.3));
        rig.goals[0].rotation = RandomRotation(random);
        double lengths[MaximumReferenceBones] = {};
        for (usize joint = 1; joint < rig.count; ++joint) {
            lengths[joint] = rig.Length(joint);
        }

        const Vec3d hip = rig.Position(0);
        const Transform3d sideLocal = rig.pose.Local(rig.side);
        const Transform3d toeLocal = rig.pose.Local(rig.toe);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(rig.Position(0) == hip);
        for (usize joint = 1; joint < rig.count; ++joint) {
            CHECK(math::Abs(rig.Length(joint) - lengths[joint]) <= LimbTolerance);
        }

        CHECK(NearRotation(rig.Rotation(static_cast<uint32>(rig.count) - 1), rig.goals[0].rotation,
                           1.0e-6));
        CHECK(rig.IsConsistent(LimbTolerance));
        // 사슬에 없는 본은 부모를 따라간다.
        CHECK(rig.pose.Local(rig.side).translation == sideLocal.translation);
        CHECK(rig.pose.Local(rig.toe).translation == toeLocal.translation);
    }
}

TEST(LimbIk_BonesPointAtTheirChildren) {
    // 본의 회전이 새 자리와 맞으면 local의 위치가 바뀌지 않는다.
    RandomStream random(14);
    for (int32 trial = 0; trial < 200; ++trial) {
        LimbRig rig(random, 3 + static_cast<usize>(trial % 6));
        REQUIRE(rig.ready);
        rig.settings.correctsTwist = trial % 2 == 0;
        rig.goals[0].position = rig.Position(0) + RandomVector(random, rig.Reach() * 0.6);
        rig.goals[0].rotation = RandomRotation(random);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        for (uint32 joint = 1; joint < rig.count; ++joint) {
            CHECK(NearPoint(rig.pose.Local(joint).translation, Vec3d(rig.local[joint].translation),
                            LimbTolerance));
        }
    }
}

TEST(LimbIk_LeavesAReachedLimbAlone) {
    RandomStream random(15);
    for (usize count = 3; count <= MaximumReferenceBones; ++count) {
        LimbRig rig(random, count);
        REQUIRE(rig.ready);
        CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
        // 회전만 다르면 끝 본만 돈다.
        const Vec3d knee = rig.Position(1);
        rig.goals[0].rotation = RandomRotation(random);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(rig.Position(1) == knee);
        CHECK(NearRotation(rig.Rotation(static_cast<uint32>(count) - 1), rig.goals[0].rotation,
                           1.0e-6));
        rig.Reload();
        rig.goals[0].isEnabled = false;
        rig.goals[0].position = Vec3d::Zero();
        CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
    }
}

TEST(LimbIk_TurnsTogetherWithTheMesh) {
    // 메시를 통째로 돌리고 옮기면 결과도 그만큼 돌고 옮겨진다.
    for (int32 trial = 0; trial < 60; ++trial) {
        RandomStream shape(100 + static_cast<uint64>(trial));
        RandomStream sameShape(100 + static_cast<uint64>(trial));
        LimbRig rig(shape, 3 + static_cast<usize>(trial % 4));
        LimbRig turned(sameShape, 3 + static_cast<usize>(trial % 4));
        REQUIRE(rig.ready && turned.ready);
        const Quatd turn = RandomRotation(shape);
        const Vec3d move = RandomVector(shape, 30.0);
        Transform3d root = turned.pose.Component(0);
        root.translation = turn.RotateVector(root.translation) + move;
        root.rotation = turn * root.rotation;
        turned.local[0] = root.RoundToTransform3f();
        turned.Reload();
        rig.goals[0].position = rig.Position(0) + RandomVector(shape, rig.Reach() * 0.6);
        rig.goals[0].rotation = RandomRotation(shape);
        turned.goals[0].position = turn.RotateVector(rig.goals[0].position) + move;
        turned.goals[0].rotation = turn * rig.goals[0].rotation;
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(turned.Solve() == IkSolveOutcome::Changed);
        for (uint32 joint = 0; joint < rig.count; ++joint) {
            CHECK(NearPoint(turned.Position(joint), turn.RotateVector(rig.Position(joint)) + move,
                            0.02));
        }
    }
}

TEST(LimbIk_StopsAtTheNearestReachableDistance) {
    TestRig rig;
    rig.Add("hip", -1, Vec3::Zero());
    rig.Add("knee", 0, Vec3(10.0f, 0.0f, -60.0f));
    rig.Add("foot", 1, Vec3(0.0f, 0.0f, -20.0f));
    rig.AddGoal("goal", 2);
    REQUIRE(rig.Finish());
    LimbIkSettings settings;
    settings.startBone = rig.Intern("hip");
    settings.endBone = rig.Intern("foot");
    settings.goal = rig.Intern("goal");
    const double upper = rig.Position(1).Length();
    for (const double distance : {30.0, 1.0, 1.0e-6, 0.0}) {
        rig.Reload();
        rig.goals[0].position = Vec3d(0.0, 0.0, -distance);
        LimbIkSolver solver(settings, rig.allocator);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        CHECK(math::Abs(Distance(rig.Position(1), rig.Position(0)) - upper) <= 1.0e-6);
        CHECK(math::Abs(Distance(rig.Position(2), rig.Position(1)) - 20.0) <= 1.0e-6);
        CHECK(math::Abs(rig.Position(2).Length() - (upper - 20.0)) <= 1.0e-6);
        // 목표가 엉덩이에 있어도 다리가 있던 아래쪽에 접힌다.
        CHECK(rig.Position(2).z < 0.0);
    }
}

TEST(LimbIk_BendsAStraightLegAroundTheHinge) {
    for (const IkAxis hinge : {IkAxis::X, IkAxis::Y}) {
        StraightLeg rig;
        REQUIRE(rig.ready);
        rig.settings.options.hingeAxis = hinge;
        rig.goals[0].position.z = 20.0;
        LimbIkSolver solver(rig.settings, rig.allocator);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        const Vec3d axis = hinge == IkAxis::X ? Vec3d::UnitX() : Vec3d::UnitY();
        CHECK(NearPoint(rig.Position(2), rig.goals[0].position, 1.0e-6));
        CHECK(math::Abs(Distance(rig.Position(1), rig.Position(0)) - 50.0) <= 1.0e-6);
        CHECK(NearPoint(LimbKneeBend(rig), Cross(axis, Vec3d(0.0, 0.0, -1.0)), 1.0e-6));
    }

    // 축을 정하지 않았거나 축이 다리와 나란하면 다리와 덜 나란한 축으로 굽는다.
    for (const IkAxis hinge : {IkAxis::None, IkAxis::Z}) {
        StraightLeg rig;
        REQUIRE(rig.ready);
        rig.settings.options.hingeAxis = hinge;
        rig.goals[0].position.z = 20.0;
        LimbIkSolver solver(rig.settings, rig.allocator);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        CHECK(NearPoint(rig.Position(2), rig.goals[0].position, 1.0e-6));
        CHECK(math::Abs(LimbKneeBend(rig).Length() - 1.0) <= 1.0e-6);
        CHECK(math::Abs(LimbKneeBend(rig).z) <= 1.0e-6);
    }
}

TEST(LimbIk_RemembersTheBendOfAStraightLeg) {
    // 한 번 굽었던 다리가 곧게 펴진 pose로 들어온다. hingeAxis만으로는 반대쪽(−Y의 외적)으로
    // 굽지만, 기억이 있으면 굽었던 쪽으로 굽는다.
    StraightLeg rig(20.0f);
    REQUIRE(rig.ready);
    rig.settings.options.hingeAxis = IkAxis::Y;
    LimbIkSolver solver(rig.settings, rig.allocator);
    REQUIRE(rig.Bind(solver));
    auto work = solver.CreateWork(rig.allocator);
    REQUIRE(work);
    const Transform3f bent[] = {rig.local[0], rig.local[1], rig.local[2]};
    const auto solve = [&](bool isStraight, bool updatesMemory) noexcept {
        rig.local[1].translation.x = isStraight ? 0.0f : bent[1].translation.x;
        rig.local[2].translation.x = isStraight ? 0.0f : bent[2].translation.x;
        rig.Reload();
        rig.goals[0].position = Vec3d(0.0, 0.0, 30.0);
        CHECK(solver.Solve({rig.goals.View(), updatesMemory}, rig.pose, *work.Value()) ==
              IkSolveOutcome::Changed);
        return LimbKneeBend(rig);
    };

    const Vec3d hingeBend = Cross(Vec3d::UnitY(), Vec3d(0.0, 0.0, -1.0));
    const Vec3d bentWay(1.0, 0.0, 0.0);
    REQUIRE(NearPoint(hingeBend, -bentWay, 1.0e-9));
    // 질의는 기억을 남기지 않는다.
    CHECK(NearPoint(solve(false, false), bentWay, 1.0e-6));
    CHECK(NearPoint(solve(true, true), hingeBend, 1.0e-6));
    CHECK(NearPoint(solve(false, true), bentWay, 1.0e-6));
    CHECK(NearPoint(solve(true, true), bentWay, 1.0e-6));

    // 시작 본이 돌면 기억한 방향도 함께 돈다.
    const Quat turn = Quat::FromUnitAxisAngle(Vec3::Up(), 1.2f);
    rig.local[0].rotation = turn;
    CHECK(NearPoint(solve(true, true), Quatd(turn).RotateVector(bentWay), 1.0e-5));
    rig.local[0].rotation = Quat::Identity();
    work.Value()->Forget();
    CHECK(NearPoint(solve(true, true), hingeBend, 1.0e-6));

    // 솔버 하나를 여럿이 쓴다. 기억은 작업 메모리마다 따로다.
    auto other = solver.CreateWork(rig.allocator);
    REQUIRE(other);
    CHECK(NearPoint(solve(false, true), bentWay, 1.0e-6));
    rig.local[1].translation.x = 0.0f;
    rig.local[2].translation.x = 0.0f;
    rig.Reload();
    rig.goals[0].position = Vec3d(0.0, 0.0, 30.0);
    CHECK(solver.Solve({rig.goals.View()}, rig.pose, *other.Value()) == IkSolveOutcome::Changed);
    CHECK(NearPoint(LimbKneeBend(rig), hingeBend, 1.0e-6));
    CHECK(NearPoint(solve(true, true), bentWay, 1.0e-6));
}

TEST(LimbIk_KeepsTheKneeSideOfAStraightLeg) {
    // 곧은 다리의 엉덩이가 조금씩 흔들려도 무릎이 한쪽으로만 굽는다.
    StraightLeg rig;
    REQUIRE(rig.ready);
    Vec3d first = Vec3d::Zero();
    RandomStream random(18);
    for (int32 frame = 0; frame < 200; ++frame) {
        const Vec3d axis = RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
        rig.local[0].rotation = Quat(Quatd::FromUnitAxisAngle(axis, 0.05 * random.NextDouble01()));
        rig.Reload();
        rig.goals[0].position = Vec3d(0.0, 0.0, 30.0);
        LimbIkSolver solver(rig.settings, rig.allocator);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        const Vec3d bend = LimbKneeBend(rig);
        first = frame == 0 ? bend : first;
        CHECK(Dot(first, bend) > 0.95);
    }
}

TEST(LimbIk_FoldsAStraightLongLimb) {
    // 곧은 사슬도 가까운 목표에 닿는다. 아주 작게 어긋난 것은 결과를 바꾸지 않는다.
    SystemAllocator allocator;
    LimbIkScratch scratch(allocator);
    REQUIRE(scratch.Reserve(6));
    for (const usize count : {usize{4}, usize{6}}) {
        const double length = 90.0 / static_cast<double>(count - 1);
        for (const double distance : {85.0, 60.0, 30.0}) {
            Vec3d first[6];
            for (const double sway : {0.0, 1.0e-6, -1.0e-6, 1.0e-3, -1.0e-3}) {
                Vec3d joints[6];
                for (usize joint = 0; joint < count; ++joint) {
                    const double side = joint == 0 || joint + 1 == count ? 0.0 : sway;
                    joints[joint] = Vec3d(side, -side, 100.0 - length * static_cast<double>(joint));
                }

                const Vec3d goal(0.0, 0.0, 100.0 - distance);
                LimbIkOptions options;
                options.maxIterations = 60;
                CHECK(SolveLimb(Span<Vec3d>(joints, count), goal, Quatd::Identity(), options,
                                scratch));
                CHECK(Distance(joints[count - 1], goal) <= 0.1);
                for (usize joint = 0; joint < count; ++joint) {
                    first[joint] = sway == 0.0 ? joints[joint] : first[joint];
                    CHECK(NearPoint(joints[joint], first[joint], 0.5));
                    CHECK(joint == 0 ||
                          math::Abs(Distance(joints[joint], joints[joint - 1]) - length) <= 0.01);
                }
            }
        }
    }
}

TEST(LimbIk_TwistTurnsTheKneeWithTheFoot) {
    StraightLeg rig(20.0f);
    REQUIRE(rig.ready);
    rig.settings.correctsTwist = true;
    rig.settings.endForwardAxis = IkAxis::X;
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.8);
    rig.goals[0].position = Vec3d(0.0, 0.0, 30.0);
    // 발을 앞으로 숙여도 도는 각은 다리의 축 둘레로만 잰다.
    rig.goals[0].rotation = turn * Quatd::FromUnitAxisAngle(Vec3d::UnitY(), 0.3);
    LimbIkSolver solver(rig.settings, rig.allocator);
    CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(2), rig.goals[0].position, 1.0e-6));
    CHECK(NearPoint(LimbKneeBend(rig), turn.RotateVector(Vec3d::UnitX()), 1.0e-6));
    CHECK(NearRotation(rig.Rotation(2), rig.goals[0].rotation, 1.0e-6));
    // 무릎이 도는 축은 비틀기와 함께 돈다.
    CHECK(NearPoint(rig.Rotation(0).GetAxisY(), turn.RotateVector(Vec3d::UnitY()), 1.0e-6));

    // 앞방향이 다리와 나란하면 각을 정할 수 없어 돌리지 않는다.
    rig.settings.endForwardAxis = IkAxis::Z;
    rig.Reload();
    rig.goals[0].position = Vec3d(0.0, 0.0, 30.0);
    rig.goals[0].rotation = turn;
    LimbIkSolver parallel(rig.settings, rig.allocator);
    CHECK(rig.Run(parallel) == IkSolveOutcome::Changed);
    CHECK(NearPoint(LimbKneeBend(rig), Vec3d::UnitX(), 1.0e-6));
}

TEST(LimbIk_LimitKeepsTheJointsOpen) {
    RandomStream random(16);
    usize narrowWithoutLimit = 0;
    for (int32 trial = 0; trial < 200; ++trial) {
        const auto narrowest = [](const TestRig& rig, usize count) noexcept {
            double angle = math::Pi<double>;
            for (uint32 joint = 1; joint + 1 < count; ++joint) {
                auto between = TryAngleBetween(rig.Position(joint - 1) - rig.Position(joint),
                                               rig.Position(joint + 1) - rig.Position(joint));
                angle = math::Min(angle, between ? between.Value() : 0.0);
            }

            return angle;
        };

        // 한 평면에서 고르게 굽은 사슬이다. 제한은 다리가 놓인 평면에서 보는 것이라 이런 사슬에서만
        // 지켜진다.
        TestRig rig;
        rig.Add("a", -1, Vec3::Zero());
        rig.Add("b", 0, Vec3(10.0f, 0.0f, -30.0f));
        rig.Add("c", 1, Vec3(0.0f, 0.0f, -30.0f));
        rig.Add("d", 2, Vec3(-10.0f, 0.0f, -30.0f));
        rig.AddGoal("goal", 3);
        REQUIRE(rig.Finish());
        LimbIkSettings settings;
        settings.startBone = rig.Intern("a");
        settings.endBone = rig.Intern("d");
        settings.goal = rig.Intern("goal");
        settings.options.minRotationAngle = 75.0f;
        settings.options.maxIterations = 40;
        const Vec3d goal(random.NextDouble01() * 10.0 - 5.0, 0.0,
                         -10.0 - random.NextDouble01() * 60.0);
        for (const bool limits : {false, true}) {
            settings.options.limitsRotation = limits;
            rig.Reload();
            rig.goals[0].position = goal;
            LimbIkSolver solver(settings, rig.allocator);
            CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
            const double angle = math::RadiansToDegrees(narrowest(rig, 4));
            if (limits) {
                CHECK(angle >= 74.0);
            } else {
                narrowWithoutLimit += angle < 74.0 ? 1 : 0;
            }
        }
    }

    CHECK(narrowWithoutLimit > 0);
}

TEST(LimbIk_SurvivesDegenerateLimbs) {
    // 길이가 0인 뼈, 모두 겹친 뼈, 완전히 접힌 다리다.
    const Vec3 shapes[][3] = {
        {Vec3::Zero(), Vec3(0.0f, 0.0f, -50.0f), Vec3::Zero()},
        {Vec3::Zero(), Vec3::Zero(), Vec3(0.0f, 0.0f, -50.0f)},
        {Vec3::Zero(), Vec3::Zero(), Vec3::Zero()},
        {Vec3::Zero(), Vec3(0.0f, 0.0f, -50.0f), Vec3(0.0f, 0.0f, 50.0f)},
    };
    for (const auto& shape : shapes) {
        for (const usize count : {3u, 5u}) {
            TestRig rig;
            const char* names[] = {"b0", "b1", "b2", "b3", "b4"};
            for (usize joint = 0; joint < count; ++joint) {
                rig.Add(names[joint], static_cast<int32>(joint) - 1,
                        joint < 3 ? shape[joint] : Vec3::Zero());
            }

            rig.AddGoal("goal", static_cast<uint32>(count) - 1);
            REQUIRE(rig.Finish());
            LimbIkSettings settings;
            settings.startBone = rig.Intern("b0");
            settings.endBone = rig.Intern(names[count - 1]);
            settings.goal = rig.Intern("goal");
            for (const Vec3d& goal : {Vec3d::Zero(), Vec3d(0.0, 0.0, -30.0), Vec3d(500.0, 0.0, 0.0),
                                      Vec3d(1.0e-9, 0.0, 0.0)}) {
                for (const bool limits : {false, true}) {
                    settings.options.limitsRotation = limits;
                    rig.Reload();
                    double lengths[5] = {};
                    for (uint32 joint = 1; joint < count; ++joint) {
                        lengths[joint] = Distance(rig.Position(joint), rig.Position(joint - 1));
                    }

                    rig.goals[0].position = goal;
                    LimbIkSolver solver(settings, rig.allocator);
                    CHECK(rig.Run(solver) != IkSolveOutcome::Rejected);
                    CHECK(rig.IsConsistent(1.0e-6));
                    for (uint32 joint = 1; joint < count; ++joint) {
                        CHECK(math::Abs(Distance(rig.Position(joint), rig.Position(joint - 1)) -
                                        lengths[joint]) <= 1.0e-6);
                    }
                }
            }
        }
    }
}

TEST(LimbIk_RejectsAnUnusableGoal) {
    StraightLeg rig(20.0f);
    REQUIRE(rig.ready);
    rig.settings.options.hingeAxis = IkAxis::Y;
    const Vec3d knee = rig.Position(1);
    rig.goals[0].position.x = platform::PlatformMath::QuietNaN<double>();
    LimbIkSolver solver(rig.settings, rig.allocator);
    CHECK(rig.Run(solver) == IkSolveOutcome::Rejected);
    CHECK(rig.Position(1) == knee);
    rig.ResetGoals();
    rig.goals[0].rotation.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(rig.Run(solver) == IkSolveOutcome::Rejected);
    CHECK(rig.Position(1) == knee && rig.Rotation(2).IsFinite());
}

TEST(LimbIk_UsesTheLengthsOfTheInputPose) {
    // 기준 pose보다 두 배 긴 다리로 들어오면 그 길이로 푼다.
    StraightLeg rig(20.0f);
    REQUIRE(rig.ready);
    for (Transform3f& bone : rig.local) {
        bone.translation *= 2.0f;
    }

    rig.Reload();
    const double upper = Distance(rig.Position(1), rig.Position(0));
    rig.goals[0].position.z += 40.0;
    LimbIkSolver solver(rig.settings, rig.allocator);
    CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
    CHECK(NearPoint(rig.Position(2), rig.goals[0].position, 1.0e-4));
    CHECK(math::Abs(Distance(rig.Position(1), rig.Position(0)) - upper) <= 1.0e-4);
}

TEST(SolveLimb_WorksOnBarePositions) {
    SystemAllocator allocator;
    LimbIkScratch scratch(allocator);
    REQUIRE(scratch.Reserve(4));
    Vec3d joints[] = {Vec3d(0.0, 0.0, 90.0), Vec3d(10.0, 0.0, 60.0), Vec3d(10.0, 0.0, 30.0),
                      Vec3d(0.0, 0.0, 0.0)};
    const Vec3d goal(0.0, 0.0, 20.0);
    CHECK(SolveLimb(joints, goal, Quatd::Identity(), {}, scratch));
    CHECK(Distance(joints[3], goal) <= 0.5);
    CHECK(joints[0] == Vec3d(0.0, 0.0, 90.0));
    CHECK(!SolveLimb(joints, joints[3], Quatd::Identity(), {}, scratch));

    // 같은 작업 메모리로 더 짧은 사슬도 푼다.
    Vec3d leg[] = {Vec3d(0.0, 0.0, 100.0), Vec3d(0.0, 0.0, 50.0), Vec3d::Zero()};
    CHECK(SolveLimb(leg, Vec3d(0.0, 0.0, 30.0), Quatd::Identity(), {}, scratch));
    CHECK(NearPoint(leg[2], Vec3d(0.0, 0.0, 30.0), 1.0e-9));
}

} // namespace rocks
