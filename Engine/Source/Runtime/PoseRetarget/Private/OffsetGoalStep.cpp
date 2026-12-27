#include "OffsetGoalStep.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

bool PrepareOffsetGoal(OffsetGoalSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha}) &&
           goal_settings::Normalize(settings.globalRotationOffset) &&
           goal_settings::Normalize(settings.localRotationOffset) &&
           settings.globalOffset.IsFinite() && settings.localOffset.IsFinite();
}

bool OffsetsGoal(const OffsetGoalSettings& settings) noexcept {
    return settings.alpha > 0.0f &&
           (settings.globalOffset != Vec3::Zero() || settings.localOffset != Vec3::Zero() ||
            settings.globalRotationOffset != Quatd::Identity() ||
            settings.localRotationOffset != Quatd::Identity());
}

} // namespace

Result<UniquePtr<RetargetGoalStep>> OffsetGoalStep::Make(const OffsetGoalStepSettings& settings,
                                                         Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<OffsetGoalStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    OffsetGoalStepSettings& copy = made.Value()->settings_;
    copy.alpha = settings.alpha;
    copy.translationAlpha = settings.translationAlpha;
    copy.rotationAlpha = settings.rotationAlpha;
    if (auto copied = copy.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetGoalStep>>
OffsetGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> OffsetGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!goal_settings::ClampAlphas(
            {&settings_.alpha, &settings_.translationAlpha, &settings_.rotationAlpha})) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f) {
        return Result<bool>::Success(false);
    }

    if (auto bound =
            BindGoalChains(context, settings_.chains, PrepareOffsetGoal, OffsetsGoal, chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

void OffsetGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept {
    for (const GoalChainBinding<OffsetGoalSettings>& entry : chains_) {
        const OffsetGoalSettings& settings = entry.settings;
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        if (!goal.isEnabled) {
            continue;
        }

        const double alpha =
            static_cast<double>(settings_.alpha) * static_cast<double>(settings.alpha);
        const Quatd turned =
            settings.globalRotationOffset * goal.rotation * settings.localRotationOffset;
        goal.rotation = ik_math::BlendRotation(
            goal.rotation, turned, alpha * static_cast<double>(settings_.rotationAlpha));
        const Vec3d offset =
            Vec3d(settings.globalOffset) + goal.rotation.RotateVector(Vec3d(settings.localOffset));
        goal.position += offset * (alpha * static_cast<double>(settings_.translationAlpha));
    }
}

} // namespace rocks
