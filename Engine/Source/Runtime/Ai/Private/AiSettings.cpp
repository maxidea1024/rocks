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
