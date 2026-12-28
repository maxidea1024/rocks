#include "IkRetargetStep.h"
#include "PoseRetargetRead.h"

#include <Core/Move.h>
#include <PoseRetarget/IkRetargetSettings.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.h>
#include <PoseRetarget/PoseRetargetIssue.h>
#include <PoseRetarget/RetargetChainEdit.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetIkChainSettings.generated.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetValidateContext.h>

namespace rocks {

Result<UniquePtr<RetargetStep>>
IkRetargetStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    auto solved = context.Rig(rig.Handle());
    if (!solved) {
        return Made::Failure(solved.Error());
    }

    Array<IkRetargetStep::GoalStep> made(context.GetAllocator());
    const Span<const ObjectHandle> definitions = GoalSteps();
    for (usize index = 0; index < definitions.Size(); ++index) {
        const uint32 number = static_cast<uint32>(index);
        auto created = retarget_detail::CreateFromDefinition<RetargetGoalStepDefinition>(
            context, definitions[index], number,
            [&](int32 lod, UniquePtr<RetargetGoalStep> step,
                SharedPtr<const RetargetStepDrivers> drivers) noexcept {
                return made.TryPushBack(
                    IkRetargetStep::GoalStep{number, lod, Move(step), Move(drivers)});
            });
        if (!created) {
            return Made::Failure(created.Error());
        }
    }

    return IkRetargetStep::Make(settings.chains.View(), Move(solved.Value()), Move(made),
                                context.GetAllocator());
}

void IkRetargetStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("settings", settings);
    if (!rig.Handle().IsNull()) {
        context.NeedRig("rig", rig.Handle());
    }
}

RetargetDrivenFieldList IkRetargetStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Row[] = {"isEnabled",         "positionAlpha",
                                         "rotationAlpha",     "overridesGoalAlpha",
                                         "goalPositionAlpha", "goalRotationAlpha"};
    return {{}, Row};
}

Result<void> IkRetargetStepDefinition::EditChains(RetargetChainEdit& edit) noexcept {
    return edit.Rows(settings.chains, RetargetChainRows::WithGoal);
}

} // namespace rocks
