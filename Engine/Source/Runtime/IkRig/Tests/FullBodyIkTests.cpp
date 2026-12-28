#include "IkTestBody.h"

#include "../Private/FullBodyIkSolver.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks {

namespace {

using ik_test::BodyBone;
using ik_test::BodyRig;
using ik_test::CopyFullBodySettings;
using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;
using ik_test::TestRig;

constexpr uint32 LimbEnds[] = {BodyBone::LeftHand, BodyBone::RightHand, BodyBone::LeftFoot,
                               BodyBone::RightFoot};

// 손과 발에 목표를 놓은 몸이다.
struct LimbBody : BodyRig {
    explicit LimbBody(RandomStream& random) noexcept : BodyRig(random) {
        for (const uint32 bone : LimbEnds) {
            AddBodyGoal(bone);
        }

        Finish();
    }
};

void CheckLengths(BodyRig& rig, double tolerance) noexcept {
    for (uint32 bone = BodyBone::Spine; bone < BodyBone::Count; ++bone) {
        const double rest = Vec3d(rig.local[bone].translation).Length();
        CHECK(math::Abs(rig.BoneLength(bone) - rest) <= tolerance);
    }
}

// 두 뼈 사이 회전이 입력 pose에서 달라진 것이다. 자식 본의 축으로 본다.
Quatd JointTurn(const BodyRig& rig, uint32 bone) noexcept {
    const Quatd local =
        rig.Rotation(static_cast<uint32>(rig.parents[bone])).Conjugate() * rig.Rotation(bone);
    return Quatd(rig.local[bone].rotation).Conjugate() * local;
}

} // namespace

TEST(FullBodyIk_LeavesAReachedBodyAlone) {
    RandomStream random(81);
    for (const FullBodyIkRootBehavior behavior :
         {FullBodyIkRootBehavior::PrePull, FullBodyIkRootBehavior::PinToInput,
          FullBodyIkRootBehavior::Free}) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        rig.settings.rootBehavior = behavior;
        CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
        // 목표가 모두 꺼졌을 때도 그대로다.
        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += Vec3d(50.0, 0.0, 0.0);
            goal.isEnabled = false;
        }

        CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
        CHECK(rig.Position(BodyBone::LeftHand) != rig.goals[0].position + Vec3d::Zero());
        // 회전만 맞추지 않는 목표는 회전이 달라도 그대로다.
        rig.ResetGoals();
        for (FullBodyIkGoal& goal : rig.settings.goals) {
            goal.pinRotation = 0.0f;
        }

        rig.goals[0].rotation = RandomRotation(random);
        CHECK(rig.Solve() == IkSolveOutcome::Unchanged);
    }
}

TEST(FullBodyIk_ReachesTheGoals) {
    RandomStream random(82);
    double worst = 0.0;
    for (int32 trial = 0; trial < 200; ++trial) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        rig.settings.iterations = 60;
        // 넷 모두 닿을 수 있게 몸을 조금 숙이고 손발을 조금 옮긴다.
        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += RandomVector(random, 5.0);
            goal.rotation = RandomRotation(random);
        }

        const Vec3d root = rig.Position(BodyBone::Root);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        for (usize goal = 0; goal < rig.goals.Size(); ++goal) {
            worst = math::Max(worst, rig.Missed(goal));
            CHECK(NearRotation(rig.Rotation(LimbEnds[goal]), rig.goals[goal].rotation, 1.0e-6));
        }

        CheckLengths(rig, 1.0e-3);
        // 맨 위 본보다 위는 움직이지 않는다.
        CHECK(rig.Position(BodyBone::Root) == root);
        CHECK(rig.IsConsistent(1.0e-3));
    }

    CHECK(worst < 2.0);
}

TEST(FullBodyIk_BonesWithoutGoalsFollow) {
    RandomStream random(83);
    LimbBody rig(random);
    REQUIRE(rig.ready);
    rig.goals[0].position += Vec3d(30.0, 0.0, 20.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    // 머리와 손가락, 발가락의 local은 비트까지 같다.
    Transform3f stored[BodyBone::Count];
    rig.pose.Store(stored);
    for (const uint32 bone : {uint32{BodyBone::Root}, uint32{BodyBone::Head},
                              uint32{BodyBone::LeftFinger}, uint32{BodyBone::RightToe}}) {
        CHECK(stored[bone].translation == rig.local[bone].translation);
        CHECK(stored[bone].rotation == rig.local[bone].rotation);
    }
}

TEST(FullBodyIk_PinnedRootStays) {
    RandomStream random(84);
    for (int32 trial = 0; trial < 60; ++trial) {
        LimbBody rig(random);
        // 맨 위 본을 바로 끄는 목표도 있다.
        rig.AddBodyGoal(BodyBone::Pelvis);
        rig.AddBodyGoal(BodyBone::Spine);
        REQUIRE(rig.Finish());
        rig.settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
        const Transform3d pelvis = rig.pose.Component(BodyBone::Pelvis);
        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += RandomVector(random, 60.0);
        }

        // 골반의 목표는 회전도 듣지 않는다.
        rig.goals[4].rotation = RandomRotation(random);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(NearPoint(rig.Position(BodyBone::Pelvis), pelvis.translation, 1.0e-9));
        CHECK(NearRotation(rig.Rotation(BodyBone::Pelvis), pelvis.rotation, 1.0e-6));
        CheckLengths(rig, 1.0e-3);
    }
}

TEST(FullBodyIk_StretchReachesFarGoals) {
    RandomStream random(85);
    for (const bool stretches : {false, true}) {
        BodyRig rig(random);
        rig.AddBodyGoal(BodyBone::LeftHand);
        REQUIRE(rig.Finish());
        rig.settings.allowsStretch = stretches;
        rig.settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
        rig.settings.iterations = 200;
        rig.goals[0].position = Vec3d(0.0, 300.0, 140.0);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        if (stretches) {
            CHECK(rig.Missed(0) < 45.0);
        } else {
            CHECK(rig.Missed(0) > 150.0);
            CheckLengths(rig, 1.0e-3);
        }
    }
}

TEST(FullBodyIk_LockedJointsKeepTheirAngle) {
    // 부모가 크게 돌아도 막힌 관절은 입력 pose의 각 그대로다. 몸을 통째로 돌려도 같다.
    RandomStream random(86);
    for (int32 trial = 0; trial < 60; ++trial) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        const FullBodyIkLimit locked{FullBodyIkLimitMode::Locked, 0.0f, 0.0f};
        for (const uint32 bone : {uint32{BodyBone::LeftLowerArm}, uint32{BodyBone::Chest},
                                  uint32{BodyBone::RightCalf}}) {
            FullBodyIkBone& setting = rig.BoneSettings(bone);
            setting.limitX = locked;
            setting.limitY = locked;
            setting.limitZ = locked;
        }

        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += RandomVector(random, 50.0);
        }

        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        for (const uint32 bone : {uint32{BodyBone::LeftLowerArm}, uint32{BodyBone::Chest},
                                  uint32{BodyBone::RightCalf}}) {
            CHECK(NearRotation(JointTurn(rig, bone), Quatd::Identity(), 1.0e-6));
        }

        CheckLengths(rig, 1.0e-3);
    }
}

TEST(FullBodyIk_HingesTurnAroundOneAxis) {
    RandomStream random(87);
    for (int32 trial = 0; trial < 90; ++trial) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        const FullBodyIkLimit locked{FullBodyIkLimitMode::Locked, 0.0f, 0.0f};
        // 범위가 2도보다 좁은 것도 막힌 축이다.
        const FullBodyIkLimit narrow{FullBodyIkLimitMode::Limited, -0.5f, 0.5f};
        const int32 free = trial % 3;
        FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
        elbow.limitX = free == 0 ? FullBodyIkLimit{} : locked;
        elbow.limitY = free == 1 ? FullBodyIkLimit{} : narrow;
        elbow.limitZ = free == 2 ? FullBodyIkLimit{} : locked;
        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += RandomVector(random, 30.0);
        }

        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        const Quatd turn = JointTurn(rig, BodyBone::LeftLowerArm);
        const Vec3d axis = free == 0 ? Vec3d::UnitX() : free == 1 ? Vec3d::UnitY() : Vec3d::UnitZ();
        CHECK(NearPoint(turn.RotateVector(axis), axis, 1.0e-6));
    }
}

TEST(FullBodyIk_OneLockedAxisHolds) {
    // 축 하나만 막아도 그 축으로는 돌지 않고 나머지 축으로는 돈다.
    RandomStream random(93);
    usize turned = 0;
    for (int32 trial = 0; trial < 90; ++trial) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        const FullBodyIkLimit locked =
            trial % 2 == 0 ? FullBodyIkLimit{FullBodyIkLimitMode::Locked, 0.0f, 0.0f}
                           : FullBodyIkLimit{FullBodyIkLimitMode::Limited, -0.5f, 0.5f};
        const int32 axis = trial % 3;
        FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
        elbow.limitX = axis == 0 ? locked : FullBodyIkLimit{};
        elbow.limitY = axis == 1 ? locked : FullBodyIkLimit{};
        elbow.limitZ = axis == 2 ? locked : FullBodyIkLimit{};
        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += RandomVector(random, 30.0);
        }

        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        const Quatd turn = JointTurn(rig, BodyBone::LeftLowerArm);
        const Vec3d moved = turn.RotateVector(axis == 2 ? Vec3d::UnitY() : Vec3d::UnitZ());
        CHECK(math::Abs(axis == 0 ? moved.y : moved.x) < 1.0e-6);
        CHECK((axis == 2 ? moved.y : moved.z) > 0.0);
        turned += AngularDistance(turn, Quatd::Identity()) > 0.05 ? 1 : 0;
    }

    CHECK(turned > 45);
}

TEST(FullBodyIk_LimitsHoldTheAngle) {
    // 축 하나만 돌 수 있고 범위가 있는 팔꿈치다. Y는 −Y 둘레로 잰다.
    RandomStream random(88);
    usize atTheLimit = 0;
    for (int32 trial = 0; trial < 150; ++trial) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        const FullBodyIkLimit locked{FullBodyIkLimitMode::Locked, 0.0f, 0.0f};
        const FullBodyIkLimit limited{FullBodyIkLimitMode::Limited, -10.0f, 25.0f};
        const int32 axis = trial % 3;
        FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
        elbow.limitX = axis == 0 ? limited : locked;
        elbow.limitY = axis == 1 ? limited : locked;
        elbow.limitZ = axis == 2 ? limited : locked;
        // 손을 어깨 가까이 당겨 팔꿈치가 크게 굽어야 하게 한다.
        rig.goals[0].position = rig.Position(BodyBone::LeftUpperArm) +
                                RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX()) * 15.0;
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        const Quatd turn = JointTurn(rig, BodyBone::LeftLowerArm);
        const double part = axis == 0 ? turn.x : axis == 1 ? -turn.y : turn.z;
        const double angle = math::RadiansToDegrees(
            2.0 * math::Atan2(turn.w < 0.0 ? -part : part, math::Abs(turn.w)));
        CHECK(angle >= -10.001 && angle <= 25.001);
        atTheLimit += angle <= -9.99 || angle >= 24.99 ? 1 : 0;
    }

    CHECK(atTheLimit > 30);
}

TEST(FullBodyIk_PreferredAnglesChooseTheBend) {
    // 곧게 편 다리다. 선호 각도의 부호가 무릎이 굽는 쪽을 정한다.
    for (const float side : {1.0f, -1.0f}) {
        TestRig rig;
        rig.Add("hip", -1, Vec3(0.0f, 0.0f, 100.0f));
        rig.Add("thigh", 0, Vec3(0.0f, 0.0f, -10.0f));
        rig.Add("calf", 1, Vec3(0.0f, 0.0f, -45.0f));
        rig.Add("foot", 2, Vec3(0.0f, 0.0f, -45.0f));
        rig.AddGoal("goal", 3);
        REQUIRE(rig.Finish());
        FullBodyIkSettings settings(rig.allocator);
        settings.rootBone = rig.Intern("hip");
        settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
        FullBodyIkGoal goal;
        goal.goal = rig.Intern("goal");
        REQUIRE(settings.goals.TryPushBack(goal));
        FullBodyIkBone calf;
        calf.bone = rig.Intern("calf");
        calf.usesPreferredAngles = true;
        calf.preferredAngles = Vec3(0.0f, 60.0f * side, 0.0f);
        REQUIRE(settings.bones.TryPushBack(calf));
        FullBodyIkSolver solver(Move(settings), rig.allocator);
        rig.goals[0].position = Vec3d(0.0, 0.0, 35.0);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        // UE의 pitch는 +일 때 X축이 +Z로 올라간다. 곧은 종아리(−Z)는 +X로 간다.
        const double knee = rig.Position(2).x - (rig.Position(1).x + rig.Position(3).x) * 0.5;
        CHECK(knee * static_cast<double>(side) < -5.0);
        CHECK(Distance(rig.Position(3), rig.goals[0].position) < 1.0);
    }
}

TEST(FullBodyIk_StiffBonesResist) {
    RandomStream random(89);
    double soft = 0.0;
    double stiff = 0.0;
    for (int32 trial = 0; trial < 40; ++trial) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        rig.settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
        rig.goals[0].position += Vec3d(35.0, 10.0, 0.0);
        const Vec3d moved = rig.goals[0].position;
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        soft += AngularDistance(JointTurn(rig, BodyBone::Spine), Quatd::Identity());
        for (const uint32 bone : {uint32{BodyBone::Spine}, uint32{BodyBone::Chest}}) {
            rig.BoneSettings(bone).rotationStiffness = 1.0f;
            rig.BoneSettings(bone).positionStiffness = 1.0f;
        }

        rig.Reload();
        rig.goals[0].position = moved;
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        stiff += AngularDistance(JointTurn(rig, BodyBone::Spine), Quatd::Identity());
    }

    CHECK(soft > 0.1);
    CHECK(stiff < 1.0e-5);
}

TEST(FullBodyIk_StrengthZeroDoesNotPull) {
    RandomStream random(90);
    LimbBody rig(random);
    REQUIRE(rig.ready);
    rig.settings.rootBehavior = FullBodyIkRootBehavior::Free;
    for (FullBodyIkGoal& goal : rig.settings.goals) {
        goal.strengthAlpha = 0.0f;
        goal.pinRotation = 0.0f;
    }

    Vec3d before[BodyBone::Count];
    for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
        before[bone] = rig.Position(bone);
    }

    // 몸을 먼저 옮기거나(PrePull) 선호 각도로 굽히지도 않는다.
    rig.settings.rootPrePull.rotationAlpha = 1.0f;
    rig.BoneSettings(BodyBone::LeftLowerArm).usesPreferredAngles = true;
    rig.BoneSettings(BodyBone::LeftLowerArm).preferredAngles = Vec3(40.0f, 70.0f, 20.0f);
    for (const FullBodyIkRootBehavior behavior :
         {FullBodyIkRootBehavior::Free, FullBodyIkRootBehavior::PrePull}) {
        rig.settings.rootBehavior = behavior;
        rig.Reload();
        rig.goals[0].position = rig.Position(BodyBone::LeftShoulder);
        rig.goals[1].position += Vec3d(40.0, 0.0, 0.0);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
            CHECK(NearPoint(rig.Position(bone), before[bone], 1.0e-3));
        }
    }
}

TEST(FullBodyIk_TurnsTheGoalBoneAlone) {
    // 회전만 다른 목표는 끝 본만 돌린다.
    RandomStream random(97);
    LimbBody rig(random);
    REQUIRE(rig.ready);
    rig.goals[0].rotation = RandomRotation(random);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(NearRotation(rig.Rotation(BodyBone::LeftHand), rig.goals[0].rotation, 1.0e-6));
    for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
        if (bone != BodyBone::LeftHand && bone != BodyBone::LeftFinger) {
            CHECK(NearRotation(JointTurn(rig, bone == 0 ? uint32{BodyBone::Pelvis} : bone),
                               Quatd::Identity(), 1.0e-6));
        }
    }

    CHECK(rig.Missed(0) < 1.0e-6 && rig.IsConsistent());
}

TEST(FullBodyIk_MiddleGoalTurnsWithoutTheEndGoal) {
    // 팔꿈치와 손에 목표가 있는데 손의 것이 꺼졌다. 팔꿈치가 끝 본이 되고 손은 따라간다.
    RandomStream random(98);
    for (int32 trial = 0; trial < 30; ++trial) {
        BodyRig rig(random);
        rig.AddBodyGoal(BodyBone::LeftHand);
        const usize elbow = rig.AddBodyGoal(BodyBone::LeftLowerArm);
        REQUIRE(rig.Finish());
        rig.settings.iterations = 60;
        // 자기 목표가 있는 본은 각도 제한보다 목표의 회전을 따른다.
        rig.BoneSettings(BodyBone::LeftLowerArm).limitX = {FullBodyIkLimitMode::Locked, 0.0f, 0.0f};
        rig.goals[0].isEnabled = false;
        rig.goals[elbow].position += RandomVector(random, 10.0);
        rig.goals[elbow].rotation = RandomRotation(random);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(rig.Missed(elbow) < 1.0);
        CHECK(
            NearRotation(rig.Rotation(BodyBone::LeftLowerArm), rig.goals[elbow].rotation, 1.0e-6));
        CHECK(NearRotation(JointTurn(rig, BodyBone::LeftHand), Quatd::Identity(), 1.0e-6));
        CheckLengths(rig, 1.0e-3);
    }
}

TEST(FullBodyIk_ClampsItsSettings) {
    // 범위 밖의 값은 범위의 끝과 같다.
    const auto solved = [](const auto& change, BodyRig& rig) noexcept {
        change(rig);
        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += Vec3d(18.0, 12.0, -9.0);
            goal.rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 0.4);
        }

        rig.goals[0].position = rig.Position(BodyBone::LeftUpperArm);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
    };
    using Change = void (*)(BodyRig&) noexcept;
    struct Pair {
        Change outside;
        Change edge;
    };
    const Pair pairs[] = {
        {[](BodyRig& rig) noexcept { rig.settings.iterations = -4; },
         [](BodyRig& rig) noexcept { rig.settings.iterations = 0; }},
        {[](BodyRig& rig) noexcept { rig.settings.iterations = 1100; },
         [](BodyRig& rig) noexcept { rig.settings.iterations = 1000; }},
        {[](BodyRig& rig) noexcept {
             rig.settings.goals[0].chainDepth = 2;
             rig.settings.subIterations = 1100;
         },
         [](BodyRig& rig) noexcept {
             rig.settings.goals[0].chainDepth = 2;
             rig.settings.subIterations = 1000;
         }},
        {[](BodyRig& rig) noexcept { rig.settings.massMultiplier = -3.0f; },
         [](BodyRig& rig) noexcept { rig.settings.massMultiplier = 0.0f; }},
        {[](BodyRig& rig) noexcept { rig.settings.massMultiplier = 5.0e4f; },
         [](BodyRig& rig) noexcept { rig.settings.massMultiplier = 100.0f; }},
        {[](BodyRig& rig) noexcept { rig.settings.pullChainAlpha = 7.0f; },
         [](BodyRig& rig) noexcept { rig.settings.pullChainAlpha = 1.0f; }},
        {[](BodyRig& rig) noexcept { rig.settings.pullChainAlpha = -1.0f; },
         [](BodyRig& rig) noexcept { rig.settings.pullChainAlpha = 0.0f; }},
        // 가벼운 막대는 한 번에 크게 돈다.
        {[](BodyRig& rig) noexcept {
             rig.settings.massMultiplier = 0.02f;
             rig.settings.maxAngle = 400.0f;
         },
         [](BodyRig& rig) noexcept {
             rig.settings.massMultiplier = 0.02f;
             rig.settings.maxAngle = 45.0f;
         }},
        {[](BodyRig& rig) noexcept { rig.settings.overRelaxation = 0.1f; },
         [](BodyRig& rig) noexcept { rig.settings.overRelaxation = 1.0f; }},
        {[](BodyRig& rig) noexcept { rig.settings.overRelaxation = 9.0f; },
         [](BodyRig& rig) noexcept { rig.settings.overRelaxation = 2.0f; }},
        {[](BodyRig& rig) noexcept {
             rig.settings.rootPrePull = {4.0f, Vec3(-1.0f, 3.0f, 1.0f), 5.0f,
                                         Vec3(2.0f, -2.0f, 1.0f)};
         },
         [](BodyRig& rig) noexcept {
             rig.settings.rootPrePull = {1.0f, Vec3(0.0f, 1.0f, 1.0f), 1.0f,
                                         Vec3(1.0f, 0.0f, 1.0f)};
         }},
        {[](BodyRig& rig) noexcept {
             rig.settings.goals[0].strengthAlpha = 3.0f;
             rig.settings.goals[1].pullChainAlpha = -2.0f;
             rig.settings.goals[2].pinRotation = 8.0f;
             rig.settings.goals[3].chainDepth = -5;
         },
         [](BodyRig& rig) noexcept {
             rig.settings.goals[0].strengthAlpha = 1.0f;
             rig.settings.goals[1].pullChainAlpha = 0.0f;
             rig.settings.goals[2].pinRotation = 1.0f;
             rig.settings.goals[3].chainDepth = 0;
         }},
        {[](BodyRig& rig) noexcept {
             FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
             elbow.rotationStiffness = 2.0f;
             elbow.positionStiffness = -2.0f;
             elbow.limitX = {FullBodyIkLimitMode::Limited, 20.0f, -40.0f};
             elbow.limitY = {FullBodyIkLimitMode::Limited, -500.0f, 10.0f};
             elbow.limitZ = {FullBodyIkLimitMode::Limited, -10.0f, 500.0f};
         },
         [](BodyRig& rig) noexcept {
             FullBodyIkBone& elbow = rig.BoneSettings(BodyBone::LeftLowerArm);
             elbow.rotationStiffness = 1.0f;
             elbow.positionStiffness = 0.0f;
             elbow.limitX = {FullBodyIkLimitMode::Limited, 0.0f, 0.0f};
             elbow.limitY = {FullBodyIkLimitMode::Limited, -180.0f, 10.0f};
             elbow.limitZ = {FullBodyIkLimitMode::Limited, -10.0f, 180.0f};
         }},
        // 범위는 언제나 0도를 품는다.
        {[](BodyRig& rig) noexcept {
             rig.BoneSettings(BodyBone::LeftLowerArm).limitX = {FullBodyIkLimitMode::Limited, 30.0f,
                                                                60.0f};
             rig.BoneSettings(BodyBone::RightLowerArm).limitX = {FullBodyIkLimitMode::Limited,
                                                                 -60.0f, -30.0f};
         },
         [](BodyRig& rig) noexcept {
             rig.BoneSettings(BodyBone::LeftLowerArm).limitX = {FullBodyIkLimitMode::Limited, 0.0f,
                                                                60.0f};
             rig.BoneSettings(BodyBone::RightLowerArm).limitX = {FullBodyIkLimitMode::Limited,
                                                                 -60.0f, 0.0f};
         }},
    };
    for (const Pair& pair : pairs) {
        RandomStream shape(99);
        RandomStream sameShape(99);
        LimbBody outside(shape);
        LimbBody edge(sameShape);
        REQUIRE(outside.ready && edge.ready);
        solved(pair.outside, outside);
        solved(pair.edge, edge);
        for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
            CHECK(outside.Position(bone) == edge.Position(bone));
            CHECK(outside.Rotation(bone) == edge.Rotation(bone));
        }
    }
}

TEST(FullBodyIk_DisabledGoalsAreAbsent) {
    // 꺼진 목표가 있는 풀이는 그 목표가 없는 풀이와 같다.
    for (int32 trial = 0; trial < 60; ++trial) {
        RandomStream shape(200 + static_cast<uint64>(trial));
        RandomStream sameShape(200 + static_cast<uint64>(trial));
        BodyRig rig(shape);
        BodyRig without(sameShape);
        for (const uint32 bone : LimbEnds) {
            rig.AddBodyGoal(bone);
        }

        rig.AddBodyGoal(BodyBone::RightLowerArm);
        without.AddBodyGoal(BodyBone::LeftHand);
        without.AddBodyGoal(BodyBone::RightFoot);
        REQUIRE(rig.Finish() && without.Finish());
        RandomStream moves(300 + static_cast<uint64>(trial));
        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += RandomVector(moves, 30.0);
        }

        rig.goals[1].isEnabled = false;
        rig.goals[2].isEnabled = false;
        rig.goals[4].isEnabled = false;
        // 꺼진 목표의 값은 읽지 않는다.
        rig.goals[1].position.x = platform::PlatformMath::QuietNaN<double>();
        without.goals[0].position = rig.goals[0].position;
        without.goals[1].position = rig.goals[3].position;
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(without.Solve() == IkSolveOutcome::Changed);
        for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
            CHECK(NearPoint(rig.Position(bone), without.Position(bone), 1.0e-6));
            CHECK(NearRotation(rig.Rotation(bone), without.Rotation(bone), 1.0e-6));
        }
    }
}

TEST(FullBodyIk_SkipsBonesItMayNotMove) {
    // 뺀 본은 부모를 따라간다. local이 그대로다. 계산하지 않는 팔의 목표는 없는 것과 같다.
    RandomStream random(91);
    for (const bool isExcluded : {false, true}) {
        BodyRig rig(random);
        rig.AddBodyGoal(BodyBone::LeftHand);
        rig.AddBodyGoal(BodyBone::RightFoot);
        rig.AddBodyGoal(BodyBone::RightHand);
        bool excluded[BodyBone::Count] = {};
        excluded[BodyBone::LeftUpperArm] = isExcluded;
        excluded[BodyBone::Chest] = isExcluded;
        REQUIRE(rig.Finish());

        for (const uint32 bone : {uint32{BodyBone::LeftFinger}, uint32{BodyBone::RightUpperArm},
                                  uint32{BodyBone::RightLowerArm}, uint32{BodyBone::RightHand}}) {
            rig.evaluated[bone] = false;
            rig.local[bone].translation = Vec3::Splat(platform::PlatformMath::QuietNaN<float>());
        }

        rig.Reload();
        REQUIRE(rig.ready && !rig.goals[2].isEnabled);
        rig.settings.iterations = 80;
        rig.goals[0].position += Vec3d(10.0, 4.0, 6.0);
        FullBodyIkSettings copied(rig.allocator);
        REQUIRE(CopyFullBodySettings(rig.settings, copied));
        FullBodyIkSolver solver(Move(copied), rig.allocator);
        IkBindContext context = rig.Context();
        context.excluded = excluded;
        auto bound = solver.Bind(context, rig.report);
        REQUIRE(bound && bound.Value());
        auto work = solver.CreateWork(rig.allocator);
        REQUIRE(work);
        CHECK(solver.Solve({rig.goals.View()}, rig.pose, *work.Value()) == IkSolveOutcome::Changed);
        CHECK(rig.Missed(0) < 1.0);
        CHECK(rig.IsConsistent(1.0e-3));
        CHECK(math::Abs(rig.BoneLength(BodyBone::LeftLowerArm) -
                        Vec3d(rig.local[BodyBone::LeftLowerArm].translation).Length()) < 1.0e-3);
        Transform3f stored[BodyBone::Count];
        rig.pose.Store(stored);
        for (const uint32 bone : {uint32{BodyBone::LeftUpperArm}, uint32{BodyBone::Chest}}) {
            CHECK((stored[bone].rotation == rig.local[bone].rotation) == isExcluded);
        }
    }
}

TEST(FullBodyIk_HandlesSharedAndMissingGoals) {
    // 같은 본에 목표가 둘이면 자리도 회전도 뒤의 것을 더 따른다. 없는 목표는 건너뛴다.
    RandomStream random(92);
    BodyRig rig(random);
    rig.AddBodyGoal(BodyBone::LeftHand);
    const usize second = rig.AddGoal("other", BodyBone::LeftHand);
    FullBodyIkGoal other;
    other.goal = rig.Intern("other");
    REQUIRE(rig.settings.goals.TryPushBack(other));
    REQUIRE(rig.Finish());
    rig.settings.iterations = 100;
    rig.goals[0].position += Vec3d(6.0, 0.0, 0.0);
    rig.goals[second].position += Vec3d(-6.0, 0.0, 0.0);
    rig.goals[second].rotation = RandomRotation(random);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(rig.Missed(second) < rig.Missed(0) && rig.Missed(0) < 20.0);
    CHECK(NearRotation(rig.Rotation(BodyBone::LeftHand), rig.goals[second].rotation, 1.0e-6));

    FullBodyIkGoal missing;
    missing.goal = rig.Intern("nowhere");
    REQUIRE(rig.settings.goals.TryPushBack(missing));
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(rig.ready && rig.report.issue == IkBindIssue::MissingGoal);
    CHECK(rig.report.name == rig.Intern("nowhere"));
}

TEST(FullBodyIk_SecondGoalOnABoneAddsNoWeight) {
    // 끌지 않는 목표를 같은 본에 하나 더 놓아도 결과가 같다. 막대의 자리와 무게에 본을 한 번만
    // 센다. 끌지 않는 목표는 선호 각도로 굽히지도 않는다.
    for (int32 trial = 0; trial < 40; ++trial) {
        RandomStream shape(400 + static_cast<uint64>(trial));
        RandomStream sameShape(400 + static_cast<uint64>(trial));
        LimbBody rig(shape);
        BodyRig twice(sameShape);
        for (const uint32 bone : LimbEnds) {
            twice.AddBodyGoal(bone);
        }

        const usize second = twice.AddGoal("other", BodyBone::LeftHand);
        FullBodyIkGoal other;
        other.goal = twice.Intern("other");
        other.strengthAlpha = 0.0f;
        REQUIRE(twice.settings.goals.TryPushBack(other));
        REQUIRE(rig.ready && twice.Finish());
        const Vec3d shoulder = rig.Position(BodyBone::LeftShoulder);
        const Vec3d hand = rig.Position(BodyBone::LeftHand);
        for (BodyRig* each : {static_cast<BodyRig*>(&rig), &twice}) {
            each->settings.rootBehavior = FullBodyIkRootBehavior::Free;
            each->BoneSettings(BodyBone::LeftLowerArm).usesPreferredAngles = true;
            each->BoneSettings(BodyBone::LeftLowerArm).preferredAngles = Vec3(40.0f, 70.0f, 20.0f);
            each->goals[0].position = shoulder + (hand - shoulder) * 0.4;
        }

        twice.goals[second].position = shoulder + (hand - shoulder) * 0.9;
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(twice.Solve() == IkSolveOutcome::Changed);
        for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
            CHECK(NearPoint(rig.Position(bone), twice.Position(bone), 1.0e-9));
            CHECK(NearRotation(rig.Rotation(bone), twice.Rotation(bone), 1.0e-7));
        }
    }
}

TEST(FullBodyIk_VirtualBonesFollow) {
    // 목표가 가상 본의 가상 본에 있다. 사이의 가상 본은 막대가 되지 않고 손을 그대로 따라간다.
    RandomStream random(96);
    BodyRig rig(random);
    const uint32 grip =
        rig.Add("grip", static_cast<int32>(uint32{BodyBone::LeftHand}), Vec3(4.0f, 1.0f, 0.0f));
    const uint32 muzzle = rig.Add("muzzle", static_cast<int32>(grip), Vec3(20.0f, 0.0f, 3.0f));
    rig.rawBoneCount = BodyBone::Count;
    const usize aim = rig.AddGoal("aim", muzzle);
    FullBodyIkGoal goal;
    goal.goal = rig.Intern("aim");
    REQUIRE(rig.settings.goals.TryPushBack(goal));
    REQUIRE(rig.Finish());
    rig.settings.rootBehavior = FullBodyIkRootBehavior::PinToInput;
    rig.goals[aim].position += Vec3d(-12.0, 8.0, 5.0);
    CHECK(rig.Solve() == IkSolveOutcome::Changed);
    CHECK(rig.ready && rig.Missed(aim) < 1.0);
    CHECK(NearRotation(JointTurn(rig, grip), Quatd::Identity(), 1.0e-6));
    CHECK(AngularDistance(JointTurn(rig, BodyBone::LeftHand), Quatd::Identity()) > 1.0e-3);
    CHECK(math::Abs(rig.BoneLength(grip) - Vec3d(rig.local[grip].translation).Length()) < 1.0e-4);
}

TEST(FullBodyIk_SolvesTheChainFirst) {
    // subIterations는 chainDepth를 적은 목표가 있을 때만 돈다. 사슬 밖의 막대는 붙들어 둔다.
    RandomStream random(93);
    for (int32 trial = 0; trial < 40; ++trial) {
        LimbBody rig(random);
        REQUIRE(rig.ready);
        rig.settings.rootBehavior = FullBodyIkRootBehavior::Free;
        rig.settings.iterations = 0;
        rig.settings.subIterations = 40;
        rig.goals[0].position = rig.Position(BodyBone::LeftShoulder) + Vec3d(20.0, 25.0, -20.0);
        const Vec3d moved = rig.goals[0].position;
        const Vec3d chest = rig.Position(BodyBone::Chest);
        const Vec3d foot = rig.Position(BodyBone::RightFoot);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        // 풀지 않으면 팔이 늘어난 채로 남는다.
        CHECK(math::Abs(rig.BoneLength(BodyBone::LeftLowerArm) -
                        Vec3d(rig.local[BodyBone::LeftLowerArm].translation).Length()) > 0.5);
        rig.settings.goals[0].chainDepth = 2;
        rig.Reload();
        rig.goals[0].position = moved;
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(rig.Missed(0) < 1.0);
        CHECK(NearPoint(rig.Position(BodyBone::Chest), chest, 1.0e-6));
        CHECK(NearPoint(rig.Position(BodyBone::RightFoot), foot, 1.0e-6));
        CheckLengths(rig, 1.0e-3);
    }
}

TEST(FullBodyIk_ReportsWhatItSkips) {
    RandomStream random(94);
    LimbBody rig(random);
    REQUIRE(rig.ready);
    const auto reportOf = [&rig](const auto& change) noexcept {
        FullBodyIkSettings settings(rig.allocator);
        CHECK(CopyFullBodySettings(rig.settings, settings));
        change(settings);
        FullBodyIkSolver solver(Move(settings), rig.allocator);
        const bool isBound = rig.Bind(solver);
        CHECK(isBound == (rig.report.issue == IkBindIssue::None ||
                          rig.report.issue == IkBindIssue::BoneNotInChain ||
                          rig.report.name == rig.boneNames[BodyBone::LeftHand] ||
                          rig.report.name == rig.Intern("nowhere") ||
                          rig.report.name == rig.boneNames[BodyBone::Chest]));
        return rig.report.issue;
    };

    CHECK(reportOf([](FullBodyIkSettings&) noexcept {}) == IkBindIssue::None);
    CHECK(reportOf([](FullBodyIkSettings& settings) noexcept { settings.goals.Clear(); }) ==
          IkBindIssue::MissingGoal);
    CHECK(reportOf([](FullBodyIkSettings& settings) noexcept { settings.rootBone = {}; }) ==
          IkBindIssue::MissingBone);
    // 맨 위 본의 자손이 아닌 목표만 있다.
    CHECK(reportOf([&rig](FullBodyIkSettings& settings) noexcept {
              settings.rootBone = rig.boneNames[BodyBone::Head];
          }) == IkBindIssue::NotAnAncestor);
    CHECK(reportOf([](FullBodyIkSettings& settings) noexcept {
              settings.maxAngle = platform::PlatformMath::QuietNaN<float>();
          }) == IkBindIssue::InvalidSetting);
    CHECK(reportOf([&rig](FullBodyIkSettings& settings) noexcept {
              FullBodyIkBone bone;
              bone.bone = rig.Intern("nowhere");
              CHECK(settings.bones.TryPushBack(bone));
          }) == IkBindIssue::MissingBone);
    CHECK(reportOf([&rig](FullBodyIkSettings& settings) noexcept {
              FullBodyIkBone bone;
              bone.bone = rig.boneNames[BodyBone::Chest];
              bone.limitY.maximum = platform::PlatformMath::Infinity<float>();
              CHECK(settings.bones.TryPushBack(bone));
          }) == IkBindIssue::InvalidSetting);
    CHECK(reportOf([&rig](FullBodyIkSettings& settings) noexcept {
              FullBodyIkBone bone;
              bone.bone = rig.boneNames[BodyBone::LeftLowerArm];
              CHECK(settings.bones.TryPushBack(bone));
          }) == IkBindIssue::None);
    // 목표의 끝 본과 사슬 밖의 본에는 관절이 없다.
    for (const uint32 unused : {uint32{BodyBone::LeftHand}, uint32{BodyBone::Head}}) {
        CHECK(reportOf([&rig, unused](FullBodyIkSettings& settings) noexcept {
                  FullBodyIkBone bone;
                  bone.bone = rig.boneNames[unused];
                  CHECK(settings.bones.TryPushBack(bone));
              }) == IkBindIssue::BoneNotInChain);
        CHECK(rig.report.name == rig.boneNames[unused]);
    }

    // 값이 유한하지 않은 목표만 건너뛴다.
    CHECK(reportOf([](FullBodyIkSettings& settings) noexcept {
              settings.goals[0].strengthAlpha = platform::PlatformMath::QuietNaN<float>();
          }) == IkBindIssue::InvalidSetting);
    CHECK(rig.report.name == rig.boneNames[BodyBone::LeftHand]);
}

TEST(FullBodyIk_RefusesAnExcludedRoot) {
    // 맨 위 본은 뺄 수 없다. 가상 본도 될 수 없다.
    RandomStream random(100);
    LimbBody rig(random);
    REQUIRE(rig.ready);
    FullBodyIkSettings settings(rig.allocator);
    REQUIRE(CopyFullBodySettings(rig.settings, settings));
    FullBodyIkSolver solver(Move(settings), rig.allocator);
    bool excluded[BodyBone::Count] = {};
    excluded[BodyBone::Pelvis] = true;
    IkBindContext context = rig.Context();
    context.excluded = excluded;
    auto bound = solver.Bind(context, rig.report);
    REQUIRE(bound);
    CHECK(!bound.Value());
    CHECK(rig.report.issue == IkBindIssue::ExcludedBone);
    CHECK(rig.report.name == rig.boneNames[BodyBone::Pelvis]);
}

TEST(FullBodyIk_SurvivesDegenerateBodies) {
    // 길이가 0인 뼈만 있거나, 맨 위 본에만 목표가 있거나, 목표가 모두 한 점이다.
    TestRig rig;
    rig.Add("a", -1, Vec3::Zero());
    rig.Add("b", 0, Vec3::Zero());
    rig.Add("c", 1, Vec3::Zero());
    rig.AddGoal("goal", 2);
    REQUIRE(rig.Finish());
    for (const FullBodyIkRootBehavior behavior :
         {FullBodyIkRootBehavior::PrePull, FullBodyIkRootBehavior::PinToInput,
          FullBodyIkRootBehavior::Free}) {
        FullBodyIkSettings settings(rig.allocator);
        settings.rootBone = rig.Intern("a");
        settings.rootBehavior = behavior;
        FullBodyIkGoal goal;
        goal.goal = rig.Intern("goal");
        goal.chainDepth = 1;
        REQUIRE(settings.goals.TryPushBack(goal));
        settings.subIterations = 3;
        FullBodyIkSolver solver(Move(settings), rig.allocator);
        rig.Reload();
        rig.goals[0].position = Vec3d(10.0, 0.0, 0.0);
        CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
        CHECK(rig.IsConsistent());
        CHECK(NearPoint(rig.Position(2), rig.Position(0), 1.0e-6));
    }

    RandomStream random(95);
    BodyRig rootOnly(random);
    rootOnly.AddBodyGoal(BodyBone::Pelvis);
    REQUIRE(rootOnly.Finish());
    rootOnly.settings.rootBehavior = FullBodyIkRootBehavior::Free;
    const Vec3d head = rootOnly.Position(BodyBone::Head) - rootOnly.Position(BodyBone::Pelvis);
    rootOnly.goals[0].position += Vec3d(0.0, 0.0, -20.0);
    CHECK(rootOnly.Solve() == IkSolveOutcome::Changed);
    CHECK(rootOnly.Missed(0) < 1.0e-3);
    CHECK(NearPoint(rootOnly.Position(BodyBone::Head) - rootOnly.Position(BodyBone::Pelvis), head,
                    1.0e-3));

    LimbBody gathered(random);
    REQUIRE(gathered.ready);
    gathered.settings.rootPrePull.rotationAlpha = 1.0f;
    for (IkResolvedGoal& goal : gathered.goals) {
        goal.position = Vec3d(0.0, 0.0, 80.0);
    }

    CHECK(gathered.Solve() == IkSolveOutcome::Changed);
    CHECK(gathered.IsConsistent(1.0e-3));
    CheckLengths(gathered, 1.0e-3);
}

} // namespace rocks
