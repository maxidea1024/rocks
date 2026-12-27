#include "BlendToSourceGoalStep.h"
#include "ChainGoalStep.h"
#include "FloorGoalStep.h"
#include "GoalChainBinding.h"
#include "OffsetGoalStep.h"
#include "ScaleGoalStep.h"
#include "SpeedPlantGoalStep.h"
#include "StrideWarpGoalStep.h"
#include "WeaponGoalStep.h"

#include <Core/Move.h>
#include <PoseRetarget/BlendToSourceGoalSettings.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.h>
#include <PoseRetarget/BlendToSourceGoalStepSettings.generated.h>
#include <PoseRetarget/ChainGoalSettings.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.h>
#include <PoseRetarget/ChainGoalStepSettings.generated.h>
#include <PoseRetarget/FloorFootSettings.generated.h>
#include <PoseRetarget/FloorGoalSettings.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.h>
#include <PoseRetarget/FloorGoalStepSettings.generated.h>
#include <PoseRetarget/FloorToeSettings.generated.h>
#include <PoseRetarget/OffsetGoalSettings.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.h>
#include <PoseRetarget/OffsetGoalStepSettings.generated.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetValidateContext.h>
#include <PoseRetarget/ScaleGoalSettings.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.h>
#include <PoseRetarget/ScaleGoalStepSettings.generated.h>
#include <PoseRetarget/SpeedPlantGoalSettings.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.generated.h>
#include <PoseRetarget/StrideWarpGoalSettings.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.h>
#include <PoseRetarget/StrideWarpGoalStepSettings.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.h>
#include <PoseRetarget/WeaponGoalStepSettings.generated.h>

// IK 목표를 고치는 step의 정의다(Docs/Design/PoseRetarget 5.1절).
namespace rocks {

Result<UniquePtr<RetargetGoalStep>>
ChainGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return ChainGoalStep::Make(settings, context.GetAllocator());
}

void ChainGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

Result<UniquePtr<RetargetGoalStep>>
BlendToSourceGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return BlendToSourceGoalStep::Make(settings, context.GetAllocator());
}

void BlendToSourceGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

Result<UniquePtr<RetargetGoalStep>>
OffsetGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return OffsetGoalStep::Make(settings, context.GetAllocator());
}

void OffsetGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

Result<UniquePtr<RetargetGoalStep>>
ScaleGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return ScaleGoalStep::Make(settings, context.GetAllocator());
}

void ScaleGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

Result<UniquePtr<RetargetGoalStep>>
WeaponGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<WeaponGoalStep>::TryMake(context.GetAllocator(), settings,
                                                   context.GetAllocator());
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

void WeaponGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    // 손이 있어야 하는 일을 적었는데 손을 비웠으면 아무 일도 하지 않는다.
    const bool snaps = settings.snapsIkHandGun && settings.ikHandGunBone != Name{};
    if (snaps || settings.leftIkHandBone != Name{}) {
        context.NeedBone("settings.leftHandBone", settings.leftHandBone);
    }

    if (snaps || settings.rightIkHandBone != Name{}) {
        context.NeedBone("settings.rightHandBone", settings.rightHandBone);
    }
}

Result<UniquePtr<RetargetGoalStep>>
StrideWarpGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return StrideWarpGoalStep::Make(settings, context.GetAllocator());
}

void StrideWarpGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    if (settings.directionSource == StrideDirectionSource::Chain) {
        context.NeedChain("settings.directionChain", settings.directionChain);
    }
}

Result<UniquePtr<RetargetGoalStep>>
SpeedPlantGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return SpeedPlantGoalStep::Make(settings, context.GetAllocator());
}

void SpeedPlantGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

Result<UniquePtr<RetargetGoalStep>>
FloorGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return FloorGoalStep::Make(settings, context.GetAllocator());
}

void FloorGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    for (usize index = 0; index < settings.toes.Size(); ++index) {
        const FloorToeSettings& toe = settings.toes[index];
        context.NeedBone({"settings.toes", index, "bone"}, toe.bone);
        if (context.HasChain(toe.chain) &&
            FindChainSettings(settings.chains, toe.chain) == nullptr) {
            context.AddProblem({"settings.toes", index, "chain"},
                               "the chain of the toe is not in the chain list");
        }
    }
}

} // namespace rocks
