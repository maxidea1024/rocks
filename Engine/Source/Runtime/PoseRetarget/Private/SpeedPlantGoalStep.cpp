#include "GoalSettingValues.h"
#include "SpeedPlantGoalStep.h"
#include "SpeedPlantGoalWork.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Object/Object.h>
#include <PoseRetarget/RetargetCurve.h>

namespace rocks {

namespace {

constexpr float MinimumSpringStrength = 0.1f;
constexpr float MinimumTimeToMaxSpeedMs = 1.0f;
constexpr float MinimumArrivalSpeedGain = 0.001f;

bool PreparePlantSettings(SpeedPlantGoalStepSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.alpha}) &&
           goal_settings::ClampToFloor({&settings.speedThreshold, &settings.maxBlendSpeed,
                                        &settings.unplantDistance, &settings.unplantAngle},
                                       0.0f) &&
           goal_settings::ClampToFloor({&settings.springStrength}, MinimumSpringStrength) &&
           goal_settings::ClampToFloor({&settings.timeToMaxSpeedMs}, MinimumTimeToMaxSpeedMs) &&
           goal_settings::ClampToFloor({&settings.arrivalSpeedGain}, MinimumArrivalSpeedGain);
}

} // namespace

Result<UniquePtr<RetargetGoalStep>>
SpeedPlantGoalStep::Make(const SpeedPlantGoalStepSettings& settings,
                         Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<SpeedPlantGoalStep>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SpeedPlantGoalStepSettings& copy = made.Value()->settings_;
    copy.alpha = settings.alpha;
    copy.speedThreshold = settings.speedThreshold;
    copy.unplantDistance = settings.unplantDistance;
    copy.unplantAngle = settings.unplantAngle;
    copy.blendMethod = settings.blendMethod;
    copy.springStrength = settings.springStrength;
    copy.maxBlendSpeed = settings.maxBlendSpeed;
    copy.timeToMaxSpeedMs = settings.timeToMaxSpeedMs;
    copy.arrivalSpeedGain = settings.arrivalSpeedGain;
    if (auto copied = copy.chains.TryAppend(settings.chains.View()); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetGoalStep>>
SpeedPlantGoalStep::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(settings_, allocator);
}

Result<bool> SpeedPlantGoalStep::Bind(RetargetGoalBindContext& context) noexcept {
    if (!PreparePlantSettings(settings_)) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
        return Result<bool>::Success(false);
    }

    if (settings_.alpha <= 0.0f) {
        return Result<bool>::Success(false);
    }

    if (auto bound = BindGoalChains(
            context, settings_.chains,
            [](SpeedPlantGoalSettings& settings) noexcept {
                return goal_settings::ClampAlphas({&settings.alpha});
            },
            [](const SpeedPlantGoalSettings& settings) noexcept {
                return settings.speedCurve != Name{} && settings.alpha > 0.0f;
            },
            chains_);
        !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(!chains_.IsEmpty());
}

Result<UniquePtr<RetargetStepWork>>
SpeedPlantGoalStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<SpeedPlantGoalWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto sized = made.Value()->goals.TryResize(chains_.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

void SpeedPlantGoalStep::Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept {
    Array<PlantedGoal>& memories = static_cast<SpeedPlantGoalWork&>(work).goals;
    for (usize index = 0; index < chains_.Size(); ++index) {
        const GoalChainBinding<SpeedPlantGoalSettings>& entry = chains_[index];
        RetargetGoal& goal = frame.goals[entry.chain->GoalIndex()];
        PlantedGoal& memory = memories[index];
        if (!goal.isEnabled) {
            memory.Forget();
            continue;
        }

        const Optional<float> speed = FindRetargetCurve(frame.curves, entry.settings.speedCurve);
        if (!speed.HasValue() && frame.missingCurve == Name{}) {
            frame.missingCurve = entry.settings.speedCurve;
        }

        if (frame.deltaSeconds > 0.0) {
            memory.Advance(settings_,
                           {.position = goal.position,
                            .rotation = goal.rotation,
                            .speed = speed.HasValue()
                                         ? Optional<double>(static_cast<double>(speed.Value()))
                                         : Optional<double>(),
                            .motion = frame.componentMotion,
                            .deltaSeconds = frame.deltaSeconds});
        }

        if (memory.IsStarted()) {
            goal.position = Lerp(goal.position, memory.Position(),
                                 memory.Weight() * static_cast<double>(settings_.alpha) *
                                     static_cast<double>(entry.settings.alpha));
        }
    }
}

const void* SpeedPlantGoalStep::MemoryKind() const noexcept {
    return NativeTypeKey<SpeedPlantGoalStep>();
}

void SpeedPlantGoalStep::CarryMemory(const RetargetGoalStep& before, RetargetStepWork& beforeWork,
                                     RetargetStepWork& work) const noexcept {
    const auto& oldChains = static_cast<const SpeedPlantGoalStep&>(before).chains_;
    const Array<PlantedGoal>& oldGoals = static_cast<const SpeedPlantGoalWork&>(beforeWork).goals;
    Array<PlantedGoal>& goals = static_cast<SpeedPlantGoalWork&>(work).goals;
    for (usize index = 0; index < chains_.Size(); ++index) {
        const Name chain = chains_[index].chain->Target().ChainName();
        for (usize old = 0; old < oldChains.Size(); ++old) {
            if (oldChains[old].chain->Target().ChainName() == chain) {
                goals[index] = oldGoals[old];
            }
        }
    }
}

} // namespace rocks
