#include "IkTestBody.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// UE의 식과 견주는 시험이다.
namespace rocks {

namespace {

using ik_test::BodyBone;
using ik_test::BodyRig;
using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;
using ik_test::ReferenceRules;

constexpr double ReferenceTolerance = 1.0e-4;

float RandomBetween(RandomStream& random, double minimum, double maximum) noexcept {
    return static_cast<float>(minimum + random.NextDouble01() * (maximum - minimum));
}

bool Chance(RandomStream& random, double chance) noexcept {
    return random.NextDouble01() < chance;
}

FullBodyIkLimit RandomLimit(RandomStream& random) noexcept {
    const double pick = random.NextDouble01();
    if (pick < 0.3) {
        return {};
    }

    if (pick < 0.6) {
        return {FullBodyIkLimitMode::Locked, 0.0f, 0.0f};
    }

    // 가끔은 막힌 것으로 볼 만큼 좁다.
    return {FullBodyIkLimitMode::Limited, RandomBetween(random, -60.0, 0.0),
            Chance(random, 0.2) ? 0.5f : RandomBetween(random, 0.0, 60.0)};
}

void RandomizeBones(BodyRig& rig, RandomStream& random) noexcept {
    for (uint32 bone = BodyBone::Pelvis; bone < BodyBone::Count; ++bone) {
        if (!Chance(random, 0.4)) {
            continue;
        }

        FullBodyIkBone& setting = rig.BoneSettings(bone);
        setting.rotationStiffness = Chance(random, 0.5) ? RandomBetween(random, 0.0, 1.0) : 0.0f;
        setting.positionStiffness = Chance(random, 0.5) ? RandomBetween(random, 0.0, 1.0) : 0.0f;
        setting.rotationStiffness = Chance(random, 0.1) ? 1.0f : setting.rotationStiffness;
        setting.positionStiffness = Chance(random, 0.1) ? 1.0f : setting.positionStiffness;
        setting.limitX = RandomLimit(random);
        setting.limitY = RandomLimit(random);
        setting.limitZ = RandomLimit(random);
        setting.usesPreferredAngles = Chance(random, 0.5);
        // 크게 굽히고 사슬까지 돌리면 막힌 관절이 반 바퀴 넘게 벌어진다.
        setting.preferredAngles = Vec3(RandomVector(random, Chance(random, 0.3) ? 175.0 : 60.0));
    }
}

void RandomizeSettings(FullBodyIkSettings& settings, RandomStream& random) noexcept {
    settings.iterations = static_cast<int32>(random.NextDouble01() * 25.0);
    settings.subIterations = static_cast<int32>(random.NextDouble01() * 10.0);
    // 무게가 0에 가까운데 관절까지 막혀 있으면 1e-12의 차이도 크게 벌어져서 견줄 수 없다.
    settings.massMultiplier = RandomBetween(random, 0.2, 3.0);
    settings.allowsStretch = Chance(random, 0.3);
    settings.rootBehavior = static_cast<FullBodyIkRootBehavior>(
        math::Min(2, static_cast<int32>(random.NextDouble01() * 3.0)));
    settings.rootPrePull.positionAlpha = RandomBetween(random, 0.0, 1.0);
    settings.rootPrePull.positionAxisAlpha = Vec3(1.0f, 0.5f, RandomBetween(random, 0.0, 1.0));
    settings.rootPrePull.rotationAlpha = RandomBetween(random, 0.0, 1.0);
    settings.rootPrePull.rotationAxisAlpha = Vec3(RandomBetween(random, 0.0, 1.0), 0.3f, 1.0f);
    settings.pullChainAlpha = RandomBetween(random, 0.0, 1.0);
    settings.maxAngle = RandomBetween(random, 5.0, 45.0);
    settings.overRelaxation = RandomBetween(random, 1.0, 1.6);
}

// 끝 본과 사이 본, 맨 위 본에 목표를 놓는다.
void RandomizeGoals(BodyRig& rig, RandomStream& random) noexcept {
    for (const uint32 bone :
         {uint32{BodyBone::LeftHand}, uint32{BodyBone::RightHand}, uint32{BodyBone::LeftFoot},
          uint32{BodyBone::RightFoot}, uint32{BodyBone::Head}, uint32{BodyBone::RightLowerArm},
          uint32{BodyBone::Pelvis}}) {
        // 적어도 하나는 놓는다.
        if (!rig.goalBones.IsEmpty() && !Chance(random, bone == BodyBone::Pelvis ? 0.15 : 0.55)) {
            continue;
        }

        FullBodyIkGoal goal;
        goal.chainDepth =
            Chance(random, 0.3) ? 1 + static_cast<int32>(random.NextDouble01() * 4.0) : 0;
        goal.strengthAlpha = Chance(random, 0.5) ? RandomBetween(random, 0.0, 1.0) : 1.0f;
        goal.pullChainAlpha = Chance(random, 0.5) ? RandomBetween(random, 0.0, 1.0) : 1.0f;
        goal.pinRotation = Chance(random, 0.5) ? RandomBetween(random, 0.0, 1.0) : 1.0f;
        rig.AddBodyGoal(bone, goal);
    }
}

} // namespace

TEST(FullBodyIk_MatchesUnrealWithTheCorrections) {
    RandomStream random(71);
    for (int32 trial = 0; trial < 500; ++trial) {
        BodyRig rig(random);
        RandomizeGoals(rig, random);
        RandomizeSettings(rig.settings, random);
        if (trial % 2 == 1) {
            RandomizeBones(rig, random);
        }

        REQUIRE(rig.Finish());
        // 입력 pose가 기준 pose와 다른 것도 있다.
        if (trial % 3 == 0) {
            for (uint32 bone = BodyBone::Pelvis; bone < BodyBone::Count; ++bone) {
                rig.local[bone].rotation = Quat(RandomRotation(random));
            }

            rig.Reload();
        }

        for (IkResolvedGoal& goal : rig.goals) {
            goal.position += RandomVector(random, trial % 5 == 0 ? 80.0 : 25.0);
            goal.rotation = RandomRotation(random);
        }

        Transform3d reference[BodyBone::Count];
        rig.SolveReference(ReferenceRules::Corrected, reference);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        CHECK(rig.ready && rig.IsConsistent(1.0e-3));
        for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
            CHECK(NearPoint(rig.Position(bone), reference[bone].translation, ReferenceTolerance));
            CHECK(NearRotation(rig.Rotation(bone), reference[bone].rotation, ReferenceTolerance));
        }
    }
}

TEST(FullBodyIk_FlippedLocksMatchUnreal) {
    // 팔 전체가 막힌 채 선호 각도와 끌기로 반 바퀴 넘게 돌았다. 막힌 관절은 짧은 쪽으로 돌아온다.
    RandomStream random(73);
    const FullBodyIkLimit locked{FullBodyIkLimitMode::Locked, 0.0f, 0.0f};
    for (int32 trial = 0; trial < 200; ++trial) {
        BodyRig rig(random);
        rig.AddBodyGoal(BodyBone::LeftHand);
        rig.AddBodyGoal(BodyBone::RightHand);
        rig.settings.iterations = 1 + trial % 4;
        for (const uint32 bone : {uint32{BodyBone::LeftShoulder}, uint32{BodyBone::LeftUpperArm},
                                  uint32{BodyBone::LeftLowerArm}}) {
            FullBodyIkBone& setting = rig.BoneSettings(bone);
            setting.usesPreferredAngles = true;
            setting.preferredAngles = Vec3(RandomVector(random, 175.0));
            setting.limitX = locked;
            setting.limitY = locked;
            setting.limitZ = locked;
        }

        REQUIRE(rig.Finish());
        rig.goals[0].position = rig.Position(BodyBone::LeftShoulder) + RandomVector(random, 10.0);
        Transform3d reference[BodyBone::Count];
        rig.SolveReference(ReferenceRules::Corrected, reference);
        CHECK(rig.Solve() == IkSolveOutcome::Changed);
        for (uint32 bone = 0; bone < BodyBone::Count; ++bone) {
            CHECK(NearPoint(rig.Position(bone), reference[bone].translation, ReferenceTolerance));
            CHECK(NearRotation(rig.Rotation(bone), reference[bone].rotation, ReferenceTolerance));
        }
    }
}

TEST(FullBodyIk_IsNoWorseThanUnreal) {
    // 고친 것까지 견준다. 목표를 놓친 거리의 합이 UE보다 크지 않아야 한다.
    for (const bool isPinned : {false, true}) {
        for (const int32 iterations : {5, 20}) {
            RandomStream random(72);
            double missed = 0.0;
            double referenceMissed = 0.0;
            for (int32 trial = 0; trial < 150; ++trial) {
                BodyRig rig(random);
                rig.settings.iterations = iterations;
                rig.settings.rootBehavior =
                    isPinned ? FullBodyIkRootBehavior::PinToInput : FullBodyIkRootBehavior::PrePull;
                for (const uint32 bone :
                     {uint32{BodyBone::LeftHand}, uint32{BodyBone::RightHand},
                      uint32{BodyBone::LeftFoot}, uint32{BodyBone::RightFoot}}) {
                    rig.AddBodyGoal(bone);
                }

                REQUIRE(rig.Finish());
                for (IkResolvedGoal& goal : rig.goals) {
                    goal.position += RandomVector(random, 12.0);
                }

                Transform3d reference[BodyBone::Count];
                rig.SolveReference(ReferenceRules::Unreal, reference);
                CHECK(rig.Solve() == IkSolveOutcome::Changed);
                for (usize goal = 0; goal < rig.goals.Size(); ++goal) {
                    missed += rig.Missed(goal);
                    referenceMissed += Distance(reference[rig.goalBones[goal].bone].translation,
                                                rig.goals[goal].position);
                }
            }

            CHECK(missed <= referenceMissed * 1.01);
        }
    }
}

} // namespace rocks
