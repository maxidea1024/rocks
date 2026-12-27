#include "ScaleGoalStep.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

namespace {

bool PrepareScaleGoal(ScaleGoalSettings& settings) noexcept {
    for (float* const value :
         {&settings.scaleVertical, &settings.scaleHorizontal, &settings.scaleAlongChain}) {
        if (!math::IsFinite(*value)) {
            return false;
        }

        *value = math::Max(*value, 0.0f);
    }

    return true;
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
    if (!goal_settings::ClampAlphas({&settings_.alpha})) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f) {
        return Result<bool>::Success(false);
    }

    if (auto bound =
            BindGoalChains(context, settings_.chains, PrepareScaleGoal, ScalesGoal, chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

void ScaleGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept {
    for (const GoalChainBinding<ScaleGoalSettings>& entry : chains_) {
        const ScaleGoalSettings& settings = entry.settings;
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        if (!goal.isEnabled) {
            continue;
        }

        const double horizontal = static_cast<double>(settings.scaleHorizontal);
        const Vec3d scaled = goal.position * Vec3d(horizontal, horizontal,
                                                   static_cast<double>(settings.scaleVertical));
        const Vec3d start = frame.target.Component(entry.chain->Target().Bones()[0]).translation;
        const Vec3d extended =
            start + (scaled - start) * static_cast<double>(settings.scaleAlongChain);
        goal.position = Lerp(goal.position, extended, static_cast<double>(settings_.alpha));
    }
}

} // namespace rocks
