#include "ScaleGoalStep.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetDrivenCopy.h>
#include <PoseRetarget/ScaleGoalSettings.generated.h>
#include <PoseRetarget/ScaleGoalStepSettings.generated.h>

namespace rocks {

namespace {

using ScaleGoalDriven = RetargetDrivenCopy<ScaleGoalStepSettings, ScaleGoalSettings>;

bool PrepareScaleGoalStep(ScaleGoalStepSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha});
}

bool PrepareScaleGoal(ScaleGoalSettings& settings) noexcept {
    return goal_settings::ClampToFloor(
        {&settings.scaleVertical, &settings.scaleHorizontal, &settings.scaleAlongChain}, 0.0f);
}

bool ScalesGoal(const ScaleGoalSettings& settings) noexcept {
    return settings.scaleVertical != 1.0f || settings.scaleHorizontal != 1.0f ||
           settings.scaleAlongChain != 1.0f;
}

} // namespace

Result<UniquePtr<RetargetGoalStep>> ScaleGoalStep::Make(const ScaleGoalStepSettings& settings,
                                                        Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<ScaleGoalStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ScaleGoalStepSettings& copy = made.Value()->settings_;
    copy.alpha = settings.alpha;
    if (auto copied = copy.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetGoalStep>>
ScaleGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> ScaleGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!PrepareScaleGoalStep(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f && !context.IsDriven()) {
        return Result<bool>::Success(false);
    }

    if (auto bound =
            BindGoalChains(context, settings_.chains, PrepareScaleGoal, ScalesGoal, chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

Result<UniquePtr<RetargetDrivenSettings>>
ScaleGoalStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return ScaleGoalDriven::Make(settings_, PrepareScaleGoalStep, chains_, PrepareScaleGoal,
                                 allocator);
}

void ScaleGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept {
    const ScaleGoalStepSettings& step = ScaleGoalDriven::StepOf(work, settings_);
    if (step.alpha <= 0.0f) {
        return;
    }

    for (usize index = 0; index < chains_.Size(); ++index) {
        const GoalChainBinding<ScaleGoalSettings>& entry = chains_[index];
        const ScaleGoalSettings& settings = ScaleGoalDriven::RowOf(work, index, entry.settings);
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        if (!goal.isEnabled || !ScalesGoal(settings)) {
            continue;
        }

        const double horizontal = static_cast<double>(settings.scaleHorizontal);
        const Vec3d scaled = goal.position * Vec3d(horizontal, horizontal,
                                                   static_cast<double>(settings.scaleVertical));
        const Vec3d start = frame.target.Component(entry.chain->Target().Bones()[0]).translation;
        const Vec3d extended =
            start + (scaled - start) * static_cast<double>(settings.scaleAlongChain);
        goal.position = Lerp(goal.position, extended, static_cast<double>(step.alpha));
    }
}

} // namespace rocks
