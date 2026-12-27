#include "IkSettings.h"

#include <Core/Math/MathUtility.h>
#include <IkRig/BodyMoverIkSolverDefinition.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkRigValidateContext.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <IkRig/PoleIkSolverDefinition.h>
#include <IkRig/SetTransformIkSolverDefinition.h>
#include <IkRig/StretchLimbIkSolverDefinition.h>

// 엔진이 주는 솔버의 에셋 클래스다(Docs/Design/IkRig 5.1절).
namespace rocks {

Result<UniquePtr<IkSolver>>
LimbIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void LimbIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.startBone", settings.startBone);
    context.NeedBone("settings.endBone", settings.endBone);
    context.NeedGoal("settings.goal", settings.goal);
    context.NeedFinite("settings", ik_detail::IsFiniteSetting(settings));
}

Result<UniquePtr<IkSolver>>
StretchLimbIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void StretchLimbIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.startBone", settings.startBone);
    context.NeedBone("settings.endBone", settings.endBone);
    context.NeedGoal("settings.goal", settings.goal);
    context.NeedFinite("settings", ik_detail::IsFiniteSetting(settings));
    for (usize index = 0; index < settings.bones.Size(); ++index) {
        const StretchLimbIkBone& bone = settings.bones[index];
        const uint32 item = static_cast<uint32>(index);
        context.NeedBone("settings.bones", bone.bone, item);
        context.NeedFinite("settings.bones", bone.squashDirection.IsFinite(), item);
    }
}

Result<UniquePtr<IkSolver>>
PoleIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void PoleIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.startBone", settings.startBone);
    context.NeedBone("settings.endBone", settings.endBone);
    context.NeedGoal("settings.goal", settings.goal);
    context.NeedFinite("settings", ik_detail::IsFiniteSetting(settings));
}

Result<UniquePtr<IkSolver>>
BodyMoverIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void BodyMoverIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.bodyBone", settings.bodyBone);
    context.NeedFinite("settings", ik_detail::IsFiniteSetting(settings));
    context.NeedItems("settings.goals", settings.goals.Size());
    for (usize index = 0; index < settings.goals.Size(); ++index) {
        const BodyMoverIkGoal& goal = settings.goals[index];
        const uint32 item = static_cast<uint32>(index);
        context.NeedGoal("settings.goals", goal.goal, item);
        context.NeedFinite("settings.goals", math::IsFinite(goal.influence), item);
    }
}

Result<UniquePtr<IkSolver>>
SetTransformIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void SetTransformIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.bone", settings.bone);
    context.NeedGoal("settings.goal", settings.goal);
    context.NeedFinite("settings", ik_detail::IsFiniteSetting(settings));
}

Result<UniquePtr<IkSolver>>
FullBodyIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void FullBodyIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.rootBone", settings.rootBone);
    context.NeedFinite("settings", ik_detail::IsFiniteSetting(settings));
    context.NeedItems("settings.goals", settings.goals.Size());
    for (usize index = 0; index < settings.goals.Size(); ++index) {
        const uint32 item = static_cast<uint32>(index);
        context.NeedGoal("settings.goals", settings.goals[index].goal, item);
        context.NeedFinite("settings.goals", ik_detail::IsFiniteSetting(settings.goals[index]),
                           item);
    }

    for (usize index = 0; index < settings.bones.Size(); ++index) {
        const uint32 item = static_cast<uint32>(index);
        context.NeedBone("settings.bones", settings.bones[index].bone, item);
        context.NeedFinite("settings.bones", ik_detail::IsFiniteSetting(settings.bones[index]),
                           item);
    }
}

} // namespace rocks
