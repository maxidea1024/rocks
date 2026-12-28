#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/BlendToSourceGoalStep.h"
#include "../Private/ChainGoalStep.h"
#include "../Private/OffsetGoalStep.h"
#include "../Private/ScaleGoalStep.h"
#include "RetargetIkScene.h"
#include "RetargetUeGoals.h"

#include <Core/Move.h>
#include <TestSupport/Test.h>

// IK의 목표를 UE의 식과 견준다(Docs/Design/PoseRetarget 4.1절, 4.2절).
namespace rocks::retarget_ue_goal_tests_file {

namespace {

using namespace rocks::retarget_test;

constexpr uint64 Rounds = 60;

float Between(RandomStream& random, double low, double high) noexcept {
    return static_cast<float>(low + (high - low) * random.NextDouble01());
}

Vec3 Weights(RandomStream& random) noexcept {
    return Vec3(Between(random, 0, 1), Between(random, 0, 1), Between(random, 0, 1));
}

// 골반을 옮기고, IK가 그 일부만 따라가게 한다.
PelvisRetargetSettings MovedPelvis(RandomStream& random) noexcept {
    PelvisRetargetSettings pelvis;
    pelvis.globalOffset = Vec3(ik_test::RandomVector(random, 15.0));
    pelvis.blendToSource = Between(random, 0, 1);
    pelvis.affectIkHorizontal = Between(random, 0, 1);
    pelvis.affectIkVertical = Between(random, 0, 1);
    return pelvis;
}

ChainGoalSettings RandomChainGoal(IkScene& scene, StringView chain) noexcept {
    RandomStream& random = scene.random;
    ChainGoalSettings settings;
    settings.chain = scene.Intern(chain);
    settings.blendToSource = Between(random, 0, 1);
    settings.blendToSourceTranslation = Between(random, 0, 1);
    settings.blendToSourceRotation = Between(random, 0, 1);
    settings.blendToSourceWeights = Weights(random);
    settings.appliesPelvisOffset = random.NextDouble01() < 0.5;
    settings.offset = Vec3(ik_test::RandomVector(random, 10.0));
    settings.localOffset = Vec3(ik_test::RandomVector(random, 10.0));
    settings.rotationOffset = ik_test::RandomRotation(random);
    settings.scaleVertical = Between(random, 0.5, 1.5);
    settings.extension = Between(random, 0.5, 1.5);
    return settings;
}

BlendToSourceGoalSettings RandomBlend(IkScene& scene, StringView chain) noexcept {
    RandomStream& random = scene.random;
    BlendToSourceGoalSettings settings;
    settings.chain = scene.Intern(chain);
    settings.blendToSource = Between(random, 0.01, 1);
    settings.translationAlpha = Between(random, 0, 1);
    settings.rotationAlpha = Between(random, 0, 1);
    settings.translationWeights = Weights(random);
    settings.pelvisOffsetAlpha = Between(random, 0, 1);
    return settings;
}

OffsetGoalSettings RandomOffset(IkScene& scene, StringView chain) noexcept {
    RandomStream& random = scene.random;
    OffsetGoalSettings settings;
    settings.chain = scene.Intern(chain);
    settings.alpha = Between(random, 0, 1);
    settings.globalOffset = Vec3(ik_test::RandomVector(random, 10.0));
    settings.localOffset = Vec3(ik_test::RandomVector(random, 10.0));
    settings.globalRotationOffset = ik_test::RandomRotation(random);
    settings.localRotationOffset = ik_test::RandomRotation(random);
    return settings;
}

ScaleGoalSettings RandomScale(IkScene& scene, StringView chain) noexcept {
    RandomStream& random = scene.random;
    ScaleGoalSettings settings;
    settings.chain = scene.Intern(chain);
    settings.scaleVertical = Between(random, 0, 2);
    settings.scaleHorizontal = Between(random, 0, 2);
    settings.scaleAlongChain = Between(random, 0, 2);
    return settings;
}

bool ReachesGoal(IkScene& scene, const Limb& limb, const UeGoal& goal) noexcept {
    const Transform3d& moved = scene.result[scene.target.Find(limb.end)];
    return ik_test::NearPoint(goal.position, moved.translation, 2.0e-3) &&
           ik_test::NearRotation(goal.rotation, moved.rotation, 1.0e-4);
}

} // namespace

TEST(RetargetUeGoal_BaseGoalMatches) {
    for (uint64 round = 0; round < Rounds; ++round) {
        RandomStream random(900 + round);
        IkScene scene(1000 + round, MovedPelvis(random));
        scene.AddLimbGoals();
        // 절반은 리타깃 pose가 메시의 기준 pose와 다르다.
        if (round % 2 == 0) {
            scene.TurnRetargetPoses();
        }

        REQUIRE(scene.BindWithIk());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        CHECK(scene.reach.enabledGoals == 4);
        for (const Limb& limb : Limbs) {
            const UeGoalInput input(scene, limb);
            CHECK(ReachesGoal(scene, limb, MakeChainGoalLikeUe(input, {})));
        }
    }
}

TEST(RetargetUeGoal_ChainGoalMatches) {
    for (uint64 round = 0; round < Rounds; ++round) {
        RandomStream random(1900 + round);
        IkScene scene(2000 + round, MovedPelvis(random));
        scene.AddLimbGoals();
        // 절반은 리타깃 pose가 메시의 기준 pose와 다르다.
        if (round % 2 == 0) {
            scene.TurnRetargetPoses();
        }

        ChainGoalStepSettings settings(scene.allocator);
        for (const Limb& limb : Limbs) {
            REQUIRE(settings.chains.TryPushBack(RandomChainGoal(scene, limb.chain)));
        }

        // 앞의 목표는 버리므로, 앞에서 옮긴 것은 남지 않는다.
        OffsetGoalStepSettings dropped(scene.allocator);
        REQUIRE(dropped.chains.TryPushBack(RandomOffset(scene, "arm_l")));
        scene.AddGoalStep(OffsetGoalStep::Make(dropped, scene.allocator));
        scene.AddGoalStep(ChainGoalStep::Make(settings, scene.allocator));
        REQUIRE(scene.BindWithIk());
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        for (usize index = 0; index < 4; ++index) {
            const UeGoalInput input(scene, Limbs[index]);
            CHECK(ReachesGoal(scene, Limbs[index],
                              MakeChainGoalLikeUe(input, settings.chains[index])));
        }
    }
}

// 목표 step은 적은 차례대로 돈다. 차례를 바꾸면 결과가 다르다.
TEST(RetargetUeGoal_StackMatches) {
    for (uint64 round = 0; round < Rounds; ++round) {
        RandomStream random(2900 + round);
        IkScene scene(3000 + round, MovedPelvis(random));
        scene.AddLimbGoals();
        // 절반은 리타깃 pose가 메시의 기준 pose와 다르다.
        if (round % 2 == 0) {
            scene.TurnRetargetPoses();
        }

        BlendToSourceGoalStepSettings blend(scene.allocator);
        OffsetGoalStepSettings offset(scene.allocator);
        ScaleGoalStepSettings scale(scene.allocator);
        blend.alpha = Between(random, 0.01, 1);
        offset.alpha = Between(random, 0.01, 1);
        offset.translationAlpha = Between(random, 0, 1);
        offset.rotationAlpha = Between(random, 0, 1);
        scale.alpha = Between(random, 0.01, 1);
        for (const Limb& limb : Limbs) {
            REQUIRE(blend.chains.TryPushBack(RandomBlend(scene, limb.chain)));
            REQUIRE(offset.chains.TryPushBack(RandomOffset(scene, limb.chain)));
            REQUIRE(scale.chains.TryPushBack(RandomScale(scene, limb.chain)));
        }

        // 세 step을 여섯 가지 차례로 쌓는다.
        constexpr uint32 Orders[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2},
                                         {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
        const uint32(&order)[3] = Orders[round % 6];
        for (const uint32 step : order) {
            if (step == 0) {
                scene.AddGoalStep(BlendToSourceGoalStep::Make(blend, scene.allocator));
            } else if (step == 1) {
                scene.AddGoalStep(OffsetGoalStep::Make(offset, scene.allocator));
            } else {
                scene.AddGoalStep(ScaleGoalStep::Make(scale, scene.allocator));
            }
        }

        REQUIRE(scene.BindWithIk());
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        for (usize index = 0; index < 4; ++index) {
            const UeGoalInput input(scene, Limbs[index]);
            UeGoal goal = MakeChainGoalLikeUe(input, {});
            for (const uint32 step : order) {
                if (step == 0) {
                    BlendGoalToSourceLikeUe(input, static_cast<double>(blend.alpha),
                                            blend.chains[index], goal);
                } else if (step == 1) {
                    OffsetGoalLikeUe(offset, offset.chains[index], goal);
                } else {
                    ScaleGoalLikeUe(input, static_cast<double>(scale.alpha), scale.chains[index],
                                    goal);
                }
            }

            CHECK(ReachesGoal(scene, Limbs[index], goal));
        }
    }
}

} // namespace rocks::retarget_ue_goal_tests_file
