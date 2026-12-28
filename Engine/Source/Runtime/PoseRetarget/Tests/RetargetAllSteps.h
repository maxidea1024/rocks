#pragma once

#include "RetargetAssetScene.h"

#include <PoseRetarget/AdditivePoseStepDefinition.h>
#include <PoseRetarget/AlignPoleStepDefinition.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.h>
#include <PoseRetarget/ChainGoalStepDefinition.h>
#include <PoseRetarget/ChainRetargetStepDefinition.h>
#include <PoseRetarget/CopySourcePoseStepDefinition.h>
#include <PoseRetarget/FilterBoneStepDefinition.h>
#include <PoseRetarget/FloorGoalStepDefinition.h>
#include <PoseRetarget/IkRetargetStepDefinition.h>
#include <PoseRetarget/OffsetGoalStepDefinition.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.h>
#include <PoseRetarget/PinBoneStepDefinition.h>
#include <PoseRetarget/RootMotionStepDefinition.h>
#include <PoseRetarget/ScaleGoalStepDefinition.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.h>
#include <PoseRetarget/StretchChainStepDefinition.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.h>
#include <PoseRetarget/WeaponGoalStepDefinition.h>

namespace rocks::retarget_test {

// 모든 종류의 step을 하나씩, 저마다 하는 일이 있는 설정으로 넣은 에셋이다. 대상 뼈대에는 무기의 IK
// 본을 더한다. 번호는 아래의 차례다.
struct AllRetargetSteps {
    enum Step : uint32 {
        Pelvis,
        Chains,
        Stretch,
        Pole,
        Ik,
        Pin,
        Copy,
        Filter,
        Additive,
        Root,
        StepCount,
    };

    enum GoalStep : uint32 {
        Goal,
        Blend,
        Offset,
        Scale,
        Weapon,
        Stride,
        Plant,
        Floor,
        GoalStepCount,
    };

    explicit AllRetargetSteps(RetargetAssetScene& scene) noexcept;

    PelvisRetargetStepDefinition* pelvis = nullptr;
    ChainRetargetStepDefinition* chains = nullptr;
    StretchChainStepDefinition* stretch = nullptr;
    AlignPoleStepDefinition* pole = nullptr;
    IkRetargetStepDefinition* ik = nullptr;
    PinBoneStepDefinition* pin = nullptr;
    CopySourcePoseStepDefinition* copy = nullptr;
    FilterBoneStepDefinition* filter = nullptr;
    AdditivePoseStepDefinition* additive = nullptr;
    RootMotionStepDefinition* root = nullptr;

    ChainGoalStepDefinition* goal = nullptr;
    BlendToSourceGoalStepDefinition* blend = nullptr;
    OffsetGoalStepDefinition* offset = nullptr;
    ScaleGoalStepDefinition* scale = nullptr;
    WeaponGoalStepDefinition* weapon = nullptr;
    StrideWarpGoalStepDefinition* stride = nullptr;
    SpeedPlantGoalStepDefinition* plant = nullptr;
    FloorGoalStepDefinition* floor = nullptr;

    bool ready = false;

private:
    void FillBoneSteps(RetargetAssetScene& scene) noexcept;
    void FillGoalSteps(RetargetAssetScene& scene) noexcept;
};

} // namespace rocks::retarget_test
