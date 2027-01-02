#include "AdditivePoseStep.h"
#include "AlignPoleStep.h"
#include "ChainRetargetStep.h"
#include "CopySourcePoseStep.h"
#include "FilterBoneStep.h"
#include "PelvisRetargetStep.h"
#include "PinBoneStep.h"
#include "RootMotionStep.h"
#include "StretchChainStep.h"

#include <Core/Move.h>
#include <PoseRetarget/AdditivePoseSettings.generated.h>
#include <PoseRetarget/AdditivePoseStepDefinition.h>
#include <PoseRetarget/AlignPoleSettings.generated.h>
#include <PoseRetarget/AlignPoleStepDefinition.h>
#include <PoseRetarget/AlignPoleStepSettings.generated.h>
#include <PoseRetarget/ChainRetargetSettings.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.h>
#include <PoseRetarget/CopySourcePoseSettings.generated.h>
#include <PoseRetarget/CopySourcePoseStepDefinition.h>
#include <PoseRetarget/FilterBoneSettings.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.h>
#include <PoseRetarget/PelvisRetargetSettings.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.h>
#include <PoseRetarget/PinBonePair.generated.h>
#include <PoseRetarget/PinBoneSettings.generated.h>
#include <PoseRetarget/PinBoneStepDefinition.h>
#include <PoseRetarget/RetargetBoneRotation.generated.h>
#include <PoseRetarget/RetargetChainEdit.h>
#include <PoseRetarget/RetargetChainMap.generated.h>
#include <PoseRetarget/RetargetChainSettings.generated.h>
#include <PoseRetarget/RetargetPose.generated.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetValidateContext.h>
#include <PoseRetarget/RootMotionStepDefinition.h>
#include <PoseRetarget/RootMotionStepSettings.generated.h>
#include <PoseRetarget/StretchChainSettings.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.h>
#include <PoseRetarget/StretchChainStepSettings.generated.h>

// 본을 옮기는 step의 정의다(Docs/Design/PoseRetarget 5.1절).
namespace rocks {

Result<UniquePtr<RetargetStep>>
PelvisRetargetStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto made = UniquePtr<PelvisRetargetStep>::TryMake(context.GetAllocator(), settings);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

void PelvisRetargetStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    context.NeedBoneOrPelvis("settings.sourceBone", settings.sourceBone, RetargetSide::Source);
    context.NeedBoneOrPelvis("settings.targetBone", settings.targetBone, RetargetSide::Target);
}

RetargetDrivenFieldList PelvisRetargetStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {
        "settings.blendToAbsolute",      "settings.rotationAlpha",
        "settings.localRotationOffset",  "settings.globalRotationOffset",
        "settings.translationAlpha",     "settings.localOffset",
        "settings.globalOffset",         "settings.blendToSource",
        "settings.blendToSourceWeights", "settings.floorConstraintWeight",
        "settings.sourceCrotchOffset",   "settings.targetCrotchOffset",
        "settings.usesGroundFalloff",    "settings.groundFalloffPercent",
        "settings.affectIkHorizontal",   "settings.affectIkVertical"};
    return {Step, {}};
}

Result<UniquePtr<RetargetStep>>
ChainRetargetStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return ChainRetargetStep::Make(settings.chains.View(), context.GetAllocator());
}

void ChainRetargetStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

RetargetDrivenFieldList ChainRetargetStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Row[] = {"isEnabled", "rotationAlpha", "translationAlpha"};
    return {{}, Row};
}

Result<void> ChainRetargetStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::All);
}

Result<UniquePtr<RetargetStep>>
StretchChainStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return StretchChainStep::Make(settings, context.GetAllocator());
}

void StretchChainStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

RetargetDrivenFieldList StretchChainStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Row[] = {"isEnabled", "matchSourceLength", "lengthScale"};
    return {{}, Row};
}

Result<void> StretchChainStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::All);
}

Result<UniquePtr<RetargetStep>>
AlignPoleStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return AlignPoleStep::Make(settings, context.GetAllocator());
}

void AlignPoleStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
}

RetargetDrivenFieldList AlignPoleStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha"};
    static constexpr StringView Row[] = {"isEnabled", "alpha", "angleOffset", "keepsOffset"};
    return {Step, Row};
}

Result<void> AlignPoleStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::All);
}

Result<UniquePtr<RetargetStep>>
PinBoneStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return PinBoneStep::Make(settings, context.GetAllocator());
}

void PinBoneStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    for (usize index = 0; index < settings.pins.Size(); ++index) {
        context.NeedBone({"settings.pins", index, "from"}, settings.pins[index].from);
        context.NeedBone({"settings.pins", index, "to"}, settings.pins[index].to);
    }

    if (settings.copiesScale && !settings.copiesTranslation && !settings.copiesRotation &&
        settings.fromSide == RetargetSide::Source) {
        context.AddProblem("settings.copiesScale", "the source has no scale to copy");
    }
}

RetargetDrivenFieldList PinBoneStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.movesChildren",        "settings.localOffset",
                                          "settings.localRotationOffset",  "settings.globalOffset",
                                          "settings.globalRotationOffset", "settings.scaleOffset"};
    return {Step, {}};
}

Result<UniquePtr<RetargetStep>>
CopySourcePoseStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return CopySourcePoseStep::Make(settings, context.GetAllocator());
}

void CopySourcePoseStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    for (usize index = 0; index < settings.excludedBones.Size(); ++index) {
        context.NeedBone({"settings.excludedBones", index}, settings.excludedBones[index]);
    }
}

Result<UniquePtr<RetargetStep>>
FilterBoneStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return FilterBoneStep::Make(settings, context.GetAllocator());
}

void FilterBoneStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    for (usize index = 0; index < settings.bones.Size(); ++index) {
        context.NeedBone({"settings.bones", index}, settings.bones[index]);
    }
}

RetargetDrivenFieldList FilterBoneStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha", "settings.cutoffFrequency",
                                          "settings.responsiveness",
                                          "settings.velocityCutoffFrequency"};
    return {Step, {}};
}

Result<UniquePtr<RetargetStep>>
RootMotionStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    return RootMotionStep::Make(settings, context.GetAllocator());
}

void RootMotionStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    const bool followsPelvis = settings.motion == RootMotionSource::FollowTargetPelvis;
    if (!followsPelvis || settings.height == RootHeightSource::CopySource) {
        context.NeedBoneOrRoot("settings.sourceRoot", settings.sourceRoot, RetargetSide::Source);
    }

    context.NeedBoneOrRoot("settings.targetRoot", settings.targetRoot, RetargetSide::Target);
    if (followsPelvis) {
        context.NeedBoneOrPelvis("settings.targetPelvis", settings.targetPelvis,
                                 RetargetSide::Target);
    }
}

RetargetDrivenFieldList RootMotionStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.turnsWithPelvis", "settings.keepsPelvisOffset",
                                          "settings.globalOffset", "settings.globalRotationOffset"};
    return {Step, {}};
}

Result<UniquePtr<RetargetStep>>
AdditivePoseStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    // 이름을 비운 step은 할 일이 없어 연결할 때 쉰다. 없는 pose를 적은 step은 뺀다.
    const RetargetPose none(context.GetAllocator());
    const RetargetPose* const pose =
        settings.pose == Name{} ? &none : context.FindTargetPose(settings.pose);
    return pose != nullptr ? AdditivePoseStep::Make(settings, *pose, context.GetAllocator())
                           : Result<UniquePtr<RetargetStep>>::Success(UniquePtr<RetargetStep>());
}

void AdditivePoseStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    if (settings.pose != Name{}) {
        context.NeedPose("settings.pose", settings.pose);
    }
}

RetargetDrivenFieldList AdditivePoseStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"settings.alpha"};
    return {Step, {}};
}

RetargetPoseField AdditivePoseStepDefinition::TargetPoseField() noexcept {
    return {"settings.pose", &settings.pose};
}

} // namespace rocks
