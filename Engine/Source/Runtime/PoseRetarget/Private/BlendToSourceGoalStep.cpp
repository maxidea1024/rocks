#include "BlendToSourceGoalStep.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

bool PrepareBlendToSource(BlendToSourceGoalSettings& settings) noexcept {
    return goal_settings::ClampAlphas(
        {&settings.blendToSource, &settings.translationAlpha, &settings.rotationAlpha,
         &settings.translationWeights.x, &settings.translationWeights.y,
         &settings.translationWeights.z, &settings.pelvisOffsetAlpha});
}

bool BlendsToSource(const BlendToSourceGoalSettings& settings) noexcept {
    return settings.blendToSource > 0.0f;
}

} // namespace

Result<UniquePtr<RetargetGoalStep>>
BlendToSourceGoalStep::Make(const BlendToSourceGoalStepSettings& settings,
                            Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<BlendToSourceGoalStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    BlendToSourceGoalStepSettings& copy = made.Value()->settings_;
    copy.alpha = settings.alpha;
    if (auto copied = copy.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetGoalStep>>
BlendToSourceGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> BlendToSourceGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!goal_settings::ClampAlphas({&settings_.alpha})) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f) {
        return Result<bool>::Success(false);
    }

    if (auto bound = BindGoalChains(context, settings_.chains, PrepareBlendToSource, BlendsToSource,
                                    chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

void BlendToSourceGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept {
    for (const GoalChainBinding<BlendToSourceGoalSettings>& entry : chains_) {
        const BlendToSourceGoalSettings& settings = entry.settings;
        const RetargetGoalChain& chain = *entry.chain;
        RetargetGoal& goal = frame.goals[chain.GoalIndex()];
        if (!goal.isEnabled) {
            continue;
        }

        const double alpha =
            static_cast<double>(settings_.alpha) * static_cast<double>(settings.blendToSource);
        const Vec3d source = chain.SourceEnd(frame).translation +
                             frame.pelvis.correction * frame.pelvis.ikFollow *
                                 static_cast<double>(settings.pelvisOffsetAlpha);
        goal.position =
            goal_settings::LerpAxes(goal.position, source,
                                    Vec3d(settings.translationWeights) *
                                        (alpha * static_cast<double>(settings.translationAlpha)));
        goal.rotation = ik_math::BlendRotation(goal.rotation, chain.BaseRotation(frame),
                                               alpha * static_cast<double>(settings.rotationAlpha));
    }
}

} // namespace rocks
