// RVO 회피 설정 검사·찾기다(Docs/Design/AiRuntime 10.7절).
#include <World/Navigation/AvoidanceSettings.generated.h>
#include <World/Navigation/AvoidanceSettings.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

Result<void> AvoidanceSettings::Validate(const AvoidanceSettings& settings) noexcept {
    const float values[] = {settings.defaultTimeToLive,         settings.lockTimeAfterAvoid,
                            settings.lockTimeAfterClean,        settings.deltaTimeToPredict,
                            settings.artificialRadiusExpansion, settings.heightCheckMargin};
    for (const float value : values) {
        if (!math::IsFinite(value) || value < 0.0f) {
            Log::Warning(LogWorld,
                         "Avoidance settings rejected: every value must be finite and not "
                         "negative");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

const AvoidanceSettings* AvoidanceSettings::Find(const World& world) noexcept {
    const config::ConfigContext* context = world.Settings();
    if (context == nullptr) {
        return nullptr;
    }

    return static_cast<const AvoidanceSettings*>(
        context->FindSettings(GeneratedType<AvoidanceSettings>::Id()));
}

} // namespace rocks
