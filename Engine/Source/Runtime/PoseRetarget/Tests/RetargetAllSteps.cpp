#include "RetargetAllSteps.h"

#include <Base/InitializerList.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/AdditivePoseStepDefinition.generated.h>
#include <PoseRetarget/AlignPoleStepDefinition.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/CopySourcePoseStepDefinition.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PinBoneStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>

namespace rocks::retarget_test {

AllRetargetSteps::AllRetargetSteps(RetargetAssetScene& scene) noexcept {
    if (!scene.ready) {
        return;
    }

    const int32 gun = static_cast<int32>(scene.body.target.Add("ik_hand_gun", 0, Vec3(20, 30, 90)));
    (void)scene.body.target.Add("ik_hand_l", gun, Vec3(5, -20, 3));
    (void)scene.body.target.Add("ik_hand_r", gun, Vec3(-2, 1, 4));
    scene.AddPose(RetargetSide::Target, "lifted", "head", 3.0f);

    pelvis = scene.AddStep<PelvisRetargetStepDefinition>();
    chains = scene.AddStep<ChainRetargetStepDefinition>();
    stretch = scene.AddStep<StretchChainStepDefinition>();
    pole = scene.AddStep<AlignPoleStepDefinition>();
    ik = scene.AddStep<IkRetargetStepDefinition>();
    pin = scene.AddStep<PinBoneStepDefinition>();
    copy = scene.AddStep<CopySourcePoseStepDefinition>();
    filter = scene.AddStep<FilterBoneStepDefinition>();
    additive = scene.AddStep<AdditivePoseStepDefinition>();
    root = scene.AddStep<RootMotionStepDefinition>();
    goal = scene.AddGoalStep<ChainGoalStepDefinition>(Ik);
    blend = scene.AddGoalStep<BlendToSourceGoalStepDefinition>(Ik);
    offset = scene.AddGoalStep<OffsetGoalStepDefinition>(Ik);
    scale = scene.AddGoalStep<ScaleGoalStepDefinition>(Ik);
    weapon = scene.AddGoalStep<WeaponGoalStepDefinition>(Ik);
    stride = scene.AddGoalStep<StrideWarpGoalStepDefinition>(Ik);
    plant = scene.AddGoalStep<SpeedPlantGoalStepDefinition>(Ik);
    floor = scene.AddGoalStep<FloorGoalStepDefinition>(Ik);
    if (!scene.ready) {
        return;
    }

    ready = true;
    FillBoneSteps(scene);
    FillGoalSteps(scene);
    ready = ready && scene.ready && scene.body.target.ready;
}

void AllRetargetSteps::FillBoneSteps(RetargetAssetScene& scene) noexcept {
    pelvis->settings.localOffset = Vec3(1, 2, 3);
    for (const StringView name : {"spine", "arm_l", "arm_r", "leg_l", "leg_r"}) {
        RetargetChainSettings chain;
        chain.chain = scene.Intern(name);
        chain.rotationAlpha = 0.9f;
        ready = ready && chains->settings.chains.TryPushBack(chain).IsOk();
    }

    StretchChainSettings longer;
    longer.chain = scene.Intern("spine");
    longer.isEnabled = true;
    longer.lengthScale = 1.2f;
    ready = ready && stretch->settings.chains.TryPushBack(longer).IsOk();

    AlignPoleSettings bent;
    bent.chain = scene.Intern("arm_l");
    bent.isEnabled = true;
    bent.angleOffset = 20.0f;
    ready = ready && pole->settings.chains.TryPushBack(bent).IsOk();

    RetargetIkChainSettings hand;
    hand.chain = scene.Intern("arm_r");
    hand.positionAlpha = 0.75f;
    ready = ready && ik->settings.chains.TryPushBack(hand).IsOk();

    PinBonePair pair;
    pair.from = scene.Intern("hand_l");
    pair.to = scene.Intern("finger_l");
    ready = ready && pin->settings.pins.TryPushBack(pair).IsOk();
    pin->settings.localOffset = Vec3(1, 0, 2);

    copy->settings.startBone = scene.Intern("clavicle_r");
    ready = ready && copy->settings.excludedBones.TryPushBack(scene.Intern("finger_r")).IsOk();
    ready = ready && filter->settings.bones.TryPushBack(scene.Intern("head")).IsOk();
    additive->settings.pose = scene.Intern("lifted");
    additive->settings.alpha = 0.5f;
    root->settings.globalOffset = Vec3(4, 5, 0);
}

void AllRetargetSteps::FillGoalSteps(RetargetAssetScene& scene) noexcept {
    ChainGoalSettings pushed;
    pushed.chain = scene.Intern("arm_l");
    pushed.offset = Vec3(1, 2, 3);
    ready = ready && goal->settings.chains.TryPushBack(pushed).IsOk();

    BlendToSourceGoalSettings blended;
    blended.chain = scene.Intern("arm_l");
    ready = ready && blend->settings.chains.TryPushBack(blended).IsOk();
    blend->settings.alpha = 0.3f;

    OffsetGoalSettings moved;
    moved.chain = scene.Intern("leg_r");
    moved.globalOffset = Vec3(0, 0, 2);
    ready = ready && offset->settings.chains.TryPushBack(moved).IsOk();

    ScaleGoalSettings scaled;
    scaled.chain = scene.Intern("leg_l");
    scaled.scaleHorizontal = 0.8f;
    ready = ready && scale->settings.chains.TryPushBack(scaled).IsOk();

    WeaponGoalStepSettings& gun = weapon->settings;
    gun.scalesWeapon = false;
    gun.leftHandAlpha = 0.4f;
    gun.leftHandBone = scene.Intern("hand_l");
    gun.rightHandBone = scene.Intern("hand_r");
    gun.ikHandGunBone = scene.Intern("ik_hand_gun");
    gun.leftIkHandBone = scene.Intern("ik_hand_l");
    gun.rightIkHandBone = scene.Intern("ik_hand_r");

    stride->settings.warpForwards = 1.3f;
    stride->settings.directionSource = StrideDirectionSource::Chain;
    stride->settings.directionChain = scene.Intern("spine");
    StrideWarpGoalSettings still;
    still.chain = scene.Intern("arm_r");
    still.isEnabled = false;
    ready = ready && stride->settings.chains.TryPushBack(still).IsOk();

    SpeedPlantGoalSettings foot;
    foot.chain = scene.Intern("leg_l");
    foot.speedCurve = scene.Intern("speed_l");
    ready = ready && plant->settings.chains.TryPushBack(foot).IsOk();

    FloorGoalSettings sole;
    sole.chain = scene.Intern("leg_r");
    sole.isEnabled = true;
    sole.usesFoot = true;
    sole.foot.toe = 6.0f;
    ready = ready && floor->settings.chains.TryPushBack(sole).IsOk();
    for (const float yaw : {0.0f, 15.0f}) {
        FloorToeSettings toe;
        toe.chain = sole.chain;
        toe.bone = scene.Intern("toe_r");
        toe.yawOffset = yaw;
        ready = ready && floor->settings.toes.TryPushBack(toe).IsOk();
    }
}

} // namespace rocks::retarget_test
