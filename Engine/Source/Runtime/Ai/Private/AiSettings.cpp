#include <Ai/AiSettings.generated.h>
#include <Ai/AiSettings.h>
#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>

#include "AiLog.h"

// AI 설정 검사·읽기다(Docs/Design/AiRuntime 8.11절).
namespace rocks {

Result<void> AiSettings::Validate(const AiSettings& settings) noexcept {
    if (!math::IsFinite(settings.acceptanceRadius) || settings.acceptanceRadius < 0.0) {
        Log::Warning(LogBehaviorTree,
                     "AI settings rejected: acceptanceRadius must be finite and not negative");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // perception 값(9.7절).
    const bool finite = math::IsFinite(settings.perceptionAgingRate) &&
                        math::IsFinite(settings.hearingSpeedOfSoundSq) &&
                        math::IsFinite(settings.sightMaxTimeSlicePerTick) &&
                        math::IsFinite(settings.sightHighImportanceQueryDistanceThreshold) &&
                        math::IsFinite(settings.sightMaxQueryImportance) &&
                        math::IsFinite(settings.sightLimitQueryImportance);
    const bool negative = settings.perceptionAgingRate < 0.0f ||
                          settings.hearingSpeedOfSoundSq < 0.0f ||
                          settings.sightMaxTimeSlicePerTick < 0.0 ||
                          settings.sightHighImportanceQueryDistanceThreshold < 0.0f ||
                          settings.sightLimitQueryImportance < 0.0f;
    if (!finite || negative || settings.sightMaxQueryImportance <= 0.0f ||
        settings.sightMaxTracesPerTick < 1 || settings.sightMinQueriesPerTimeSliceCheck < 1) {
        Log::Warning(LogAiPerception,
                     "AI settings rejected: perception values must be finite, not negative and "
                     "trace and query counts at least one");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // EQS 값(11.9절).
    const double eqsSeconds[] = {
        settings.eqsMaxAllowedTestingTime, settings.eqsQueryCountWarningInterval,
        settings.eqsExecutionTimeWarningSeconds, settings.eqsHandlingResultTimeWarningSeconds,
        settings.eqsGenerationTimeWarningSeconds};
    for (const double seconds : eqsSeconds) {
        if (!math::IsFinite(seconds) || seconds < 0.0) {
            Log::Warning(LogEqs, "AI settings rejected: EQS times must be finite and not negative");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (settings.eqsQueryCountWarningThreshold < 0) {
        Log::Warning(
            LogEqs, "AI settings rejected: EQS query count warning threshold must not be negative");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

const AiSettings* AiSettings::Find(const World& world) noexcept {
    const config::ConfigContext* context = world.Settings();
    if (context == nullptr) {
        return nullptr;
    }

    return static_cast<const AiSettings*>(context->FindSettings(GeneratedType<AiSettings>::Id()));
}

} // namespace rocks
