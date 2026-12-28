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
#include <PoseRetarget/RetargetChainEdit.h>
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

RetargetDrivenFieldList ChainGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Row[] = {"isEnabled",
                                         "blendToSource",
                                         "blendToSourceTranslation",
                                         "blendToSourceRotation",
                                         "blendToSourceWeights",
                                         "appliesPelvisOffset",
                                         "offset",
                                         "localOffset",
                                         "rotationOffset",
                                         "scaleVertical",
                                         "extension"};
    return {{}, Row};
}

Result<void> ChainGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::MappedWithGoal);
}

Result<UniquePtr<RetargetGoalStep>>
BlendToSourceGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return BlendToSourceGoalStep::Make(settings, context.GetAllocator());
}

void BlendToSourceGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

RetargetDrivenFieldList BlendToSourceGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha"};
    static constexpr StringView Row[] = {"blendToSource", "translationAlpha", "rotationAlpha",
                                         "translationWeights", "pelvisOffsetAlpha"};
    return {Step, Row};
}

Result<void> BlendToSourceGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::WithGoal);
}

Result<UniquePtr<RetargetGoalStep>>
OffsetGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return OffsetGoalStep::Make(settings, context.GetAllocator());
}

void OffsetGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

RetargetDrivenFieldList OffsetGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha", "settings.translationAlpha",
                                          "settings.rotationAlpha"};
    static constexpr StringView Row[] = {"alpha", "globalOffset", "localOffset",
                                         "globalRotationOffset", "localRotationOffset"};
    return {Step, Row};
}

Result<void> OffsetGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::WithGoal);
}

Result<UniquePtr<RetargetGoalStep>>
ScaleGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return ScaleGoalStep::Make(settings, context.GetAllocator());
}

void ScaleGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

RetargetDrivenFieldList ScaleGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha"};
    static constexpr StringView Row[] = {"scaleVertical", "scaleHorizontal", "scaleAlongChain"};
    return {Step, Row};
}

Result<void> ScaleGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::WithGoal);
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

RetargetDrivenFieldList WeaponGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha", "settings.weaponScale",
                                          "settings.gunHandAlpha", "settings.leftHandAlpha",
                                          "settings.rightHandAlpha"};
    return {Step, {}};
}

Result<void> WeaponGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    WeaponGoalStepSettings& bones = settings;
    const struct {
        Name& bone;
        const char* name;
    } defaults[] = {
        {bones.leftHandBone, "hand_l"},
        {bones.rightHandBone, "hand_r"},
        {bones.ikHandGunBone, "ik_hand_gun"},
        {bones.leftIkHandBone, "ik_hand_l"},
        {bones.rightIkHandBone, "ik_hand_r"},
        {bones.leftWeaponBone, "weapon_l"},
        {bones.rightWeaponBone, "weapon_r"},
        {bones.leftHandAttachBone, "hand_attach_l"},
        {bones.rightHandAttachBone, "hand_attach_r"},
    };
    bool isEmpty = true;
    for (const auto& one : defaults) {
        isEmpty = isEmpty && one.bone == Name{};
    }

    // 하나라도 적었으면 나머지는 일부러 비운 것이다.
    if (!edit.IsNewStep() || !isEmpty) {
        return Result<void>::Success();
    }

    for (const auto& one : defaults) {
        auto name = edit.Intern(one.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        one.bone = name.Value();
    }

    return Result<void>::Success();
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

RetargetDrivenFieldList StrideWarpGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha", "settings.warpForwards",
                                          "settings.sidewaysOffset", "settings.warpSplay"};
    static constexpr StringView Row[] = {"isEnabled", "alpha"};
    return {Step, Row};
}

Result<void> StrideWarpGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    edit.Chain(settings.directionChain);
    return edit.Rows(settings.chains, RetargetChainRows::MappedWithGoal);
}

Result<UniquePtr<RetargetGoalStep>>
SpeedPlantGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return SpeedPlantGoalStep::Make(settings, context.GetAllocator());
}

void SpeedPlantGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

RetargetDrivenFieldList SpeedPlantGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha",
                                          "settings.speedThreshold",
                                          "settings.unplantDistance",
                                          "settings.unplantAngle",
                                          "settings.springStrength",
                                          "settings.maxBlendSpeed",
                                          "settings.timeToMaxSpeedMs",
                                          "settings.arrivalSpeedGain"};
    static constexpr StringView Row[] = {"alpha"};
    return {Step, Row};
}

Result<void> SpeedPlantGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::MappedWithGoal);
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

RetargetDrivenFieldList FloorGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha", "settings.heightFalloffOffset",
                                          "settings.heightFalloffDistance"};
    static constexpr StringView Row[] = {"isEnabled",
                                         "alpha",
                                         "maintainHeightOffset",
                                         "usesFoot",
                                         "toeAlpha",
                                         "toeCutoffFrequency",
                                         "toeResponsiveness",
                                         "toeVelocityCutoffFrequency"};
    return {Step, Row};
}

Result<void> FloorGoalStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    edit.RenameRows(settings.toes, &FloorToeSettings::chain);
    return edit.Rows(settings.chains, RetargetChainRows::WithGoal);
}

} // namespace rocks
