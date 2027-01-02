#include "IkSettings.h"
#include "IkSettingValues.h"

#include <IkRig/BodyMoverIkSolverDefinition.h>
#include <IkRig/FullBodyIkSolverDefinition.h>
#include <IkRig/IkRigValidateContext.h>
#include <IkRig/LimbIkSolverDefinition.h>
#include <IkRig/PoleIkSolverDefinition.h>
#include <IkRig/SetTransformIkSolverDefinition.h>
#include <IkRig/StretchLimbIkSolverDefinition.h>

// 엔진이 주는 솔버의 에셋 클래스다(Docs/Design/IkRig 5.1절).
namespace rocks {

namespace {

template <class Settings>
void NeedFiniteValues(IkRigValidateContext& context, const Settings& settings) noexcept {
    ik_detail::ForEachValue(settings, [&](const char* name, const auto& value) noexcept {
        context.NeedFinite(name, value);
    });
}

// 목록 list의 index번째 항목이다.
template <class Item>
void NeedFiniteValues(IkRigValidateContext& context, const char* list, usize index,
                      const Item& item) noexcept {
    ik_detail::ForEachValue(item, [&](const char* name, const auto& value) noexcept {
        context.NeedFinite({list, index, name}, value);
    });
}

} // namespace

Result<UniquePtr<IkSolver>>
LimbIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void LimbIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.startBone", settings.startBone);
    context.NeedBone("settings.endBone", settings.endBone);
    context.NeedGoal("settings.goal", settings.goal);
    if (settings.correctsTwist) {
        context.NeedAxis("settings.endForwardAxis", settings.endForwardAxis);
    }

    NeedFiniteValues(context, settings);
}

IkSolverLinks LimbIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::StartBone("settings.startBone"),
        IkSolverLink::Goal("settings.goal", "settings.endBone"),
    };
    return {.fields = fields};
}

Result<UniquePtr<IkSolver>>
StretchLimbIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void StretchLimbIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.startBone", settings.startBone);
    context.NeedBone("settings.endBone", settings.endBone);
    context.NeedGoal("settings.goal", settings.goal);
    NeedFiniteValues(context, settings);
    for (usize index = 0; index < settings.bones.Size(); ++index) {
        const StretchLimbIkBone& bone = settings.bones[index];
        context.NeedBone({"settings.bones", index, "bone"}, bone.bone);
        NeedFiniteValues(context, "settings.bones", index, bone);
    }
}

IkSolverLinks StretchLimbIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::StartBone("settings.startBone"),
        IkSolverLink::Goal("settings.goal", "settings.endBone"),
        IkSolverLink::Bones("settings.bones"),
    };
    return {.fields = fields};
}

Result<UniquePtr<IkSolver>>
PoleIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void PoleIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.startBone", settings.startBone);
    context.NeedBone("settings.endBone", settings.endBone);
    context.NeedGoal("settings.goal", settings.goal);
    NeedFiniteValues(context, settings);
}

IkSolverLinks PoleIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::StartBone("settings.startBone"),
        IkSolverLink::EndBone("settings.endBone"),
        IkSolverLink::Goal("settings.goal"),
    };
    return {.fields = fields};
}

Result<UniquePtr<IkSolver>>
BodyMoverIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void BodyMoverIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.bodyBone", settings.bodyBone);
    NeedFiniteValues(context, settings);
    context.NeedItems("settings.goals", settings.goals.Size());
    for (usize index = 0; index < settings.goals.Size(); ++index) {
        const BodyMoverIkGoal& goal = settings.goals[index];
        context.NeedGoal({"settings.goals", index, "goal"}, goal.goal);
        NeedFiniteValues(context, "settings.goals", index, goal);
    }
}

IkSolverLinks BodyMoverIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::StartBone("settings.bodyBone"),
        IkSolverLink::Goals("settings.goals"),
    };
    return {.fields = fields};
}

Result<UniquePtr<IkSolver>>
SetTransformIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void SetTransformIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.bone", settings.bone);
    context.NeedGoal("settings.goal", settings.goal);
    NeedFiniteValues(context, settings);
}

IkSolverLinks SetTransformIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::Goal("settings.goal", "settings.bone"),
    };
    return {.fields = fields};
}

Result<UniquePtr<IkSolver>>
FullBodyIkSolverDefinition::CreateSolver(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings, allocator);
}

void FullBodyIkSolverDefinition::Validate(IkRigValidateContext& context) const noexcept {
    context.NeedBone("settings.rootBone", settings.rootBone);
    NeedFiniteValues(context, settings);
    context.NeedItems("settings.goals", settings.goals.Size());
    for (usize index = 0; index < settings.goals.Size(); ++index) {
        const FullBodyIkGoal& goal = settings.goals[index];
        context.NeedGoal({"settings.goals", index, "goal"}, goal.goal);
        NeedFiniteValues(context, "settings.goals", index, goal);
    }

    for (usize index = 0; index < settings.bones.Size(); ++index) {
        const FullBodyIkBone& bone = settings.bones[index];
        context.NeedBone({"settings.bones", index, "bone"}, bone.bone);
        NeedFiniteValues(context, "settings.bones", index, bone);
    }
}

IkSolverLinks FullBodyIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::StartBone("settings.rootBone"),
        IkSolverLink::Goals("settings.goals"),
        IkSolverLink::Bones("settings.bones"),
    };
    return {.fields = fields, .reach = IkSolverReach::StartToGoals};
}

} // namespace rocks
