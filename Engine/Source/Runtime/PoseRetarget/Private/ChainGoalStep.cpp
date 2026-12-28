#include "ChainGoalStep.h"
#include "GoalSettingValues.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>
#include <PoseRetarget/ChainGoalSettings.generated.h>
#include <PoseRetarget/RetargetDrivenCopy.h>

namespace rocks {

namespace {

// 사슬의 시작에서 목표까지의 거리를 늘이는 가장 큰 비율이다.
constexpr float MaximumChainExtension = 5.0f;

using ChainGoalDriven = RetargetDrivenCopy<RetargetNoSettings, ChainGoalSettings>;

bool PrepareChainGoal(ChainGoalSettings& settings) noexcept {
    if (!goal_settings::ClampToFloor({&settings.scaleVertical, &settings.extension}, 0.0f)) {
        return false;
    }

    settings.extension = math::Min(settings.extension, MaximumChainExtension);
    return goal_settings::ClampAlphas(
               {&settings.blendToSource, &settings.blendToSourceTranslation,
                &settings.blendToSourceRotation, &settings.blendToSourceWeights.x,
                &settings.blendToSourceWeights.y, &settings.blendToSourceWeights.z}) &&
           goal_settings::Normalize(settings.rotationOffset) && settings.offset.IsFinite() &&
           settings.localOffset.IsFinite();
}

Quatd MakeGoalRotation(const ChainGoalSettings& settings, const RetargetGoalChain& chain,
                       const RetargetGoalFrame& frame) noexcept {
    const double toSource = static_cast<double>(settings.blendToSource) *
                            static_cast<double>(settings.blendToSourceRotation);
    const Quatd blended = ik_math::BlendRotation(chain.BaseRotation(frame),
                                                 chain.SourceEnd(frame).rotation, toSource);
    return ik_math::Renormalize(blended * settings.rotationOffset);
}

// rotation은 새로 구한 목표의 회전이다.
Vec3d MakeGoalPosition(const ChainGoalSettings& settings, const RetargetGoalChain& chain,
                       const RetargetGoalFrame& frame, const Quatd& rotation) noexcept {
    Vec3d source = chain.SourceEnd(frame).translation;
    if (settings.appliesPelvisOffset) {
        source += frame.pelvis.correction * frame.pelvis.ikFollow;
    }

    const double toSource = static_cast<double>(settings.blendToSource) *
                            static_cast<double>(settings.blendToSourceTranslation);
    Vec3d position = goal_settings::LerpAxes(chain.BasePosition(frame), source,
                                             Vec3d(settings.blendToSourceWeights) * toSource);
    position += Vec3d(settings.offset);
    position += rotation.RotateVector(Vec3d(settings.localOffset));
    position.z *= static_cast<double>(settings.scaleVertical);
    if (settings.extension == 1.0f) {
        return position;
    }

    const Vec3d root = chain.Root(frame);
    return root + (position - root) * static_cast<double>(settings.extension);
}

} // namespace

Result<UniquePtr<RetargetGoalStep>> ChainGoalStep::Make(const ChainGoalStepSettings& settings,
                                                        Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<ChainGoalStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ChainGoalStepSettings& copy = made.Value()->settings_;
    if (auto copied = copy.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetGoalStep>>
ChainGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> ChainGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (auto bound = BindGoalChains(
            context, settings_.chains, PrepareChainGoal,
            [](const ChainGoalSettings& settings) noexcept { return settings.isEnabled; }, chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

Result<UniquePtr<RetargetDrivenSettings>>
ChainGoalStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return ChainGoalDriven::Make({}, nullptr, chains_, PrepareChainGoal, allocator);
}

void ChainGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept {
    for (usize index = 0; index < chains_.Size(); ++index) {
        const GoalChainBinding<ChainGoalSettings>& entry = chains_[index];
        const ChainGoalSettings& settings = ChainGoalDriven::RowOf(work, index, entry.settings);
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        if (!goal.isEnabled || !settings.isEnabled || !entry.chain->HasBasePosition()) {
            continue;
        }

        goal.rotation = MakeGoalRotation(settings, *entry.chain, frame);
        goal.position = MakeGoalPosition(settings, *entry.chain, frame, goal.rotation);
    }
}

} // namespace rocks
