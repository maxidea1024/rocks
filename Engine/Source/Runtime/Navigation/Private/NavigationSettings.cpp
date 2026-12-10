// 내비게이션 설정 검사와 agent 고르기(Docs/Design/Navigation 4.6절 NV2e).
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>

#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <string.h>

namespace rocks {

namespace {

Result<void> RejectSettings(const char* reason, usize index) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navigation settings rejected: supported agent {Index} {Reason}", index,
                 StringView(reason, strlen(reason)));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// UE 비교식의 "더 나은 초과분"이다(0 → 양수 가장 작음 → 음수 가장 큼).
bool ExcessIsBetter(float excess, float best) noexcept {
    return (excess == 0.0f && best != 0.0f) || (excess > 0.0f && best < 0.0f) ||
           (excess > 0.0f && best > 0.0f && excess < best) ||
           (excess < 0.0f && best < 0.0f && excess > best);
}

} // namespace

Result<void> NavigationSettings::Validate(const NavigationSettings& settings) noexcept {
    const usize count = settings.supportedAgents.Size();
    for (usize i = 0; i < count; ++i) {
        const NavAgentConfig& config = settings.supportedAgents[i];
        if (count > 1 && config.name.IsNone()) {
            return RejectSettings("has no name", i);
        }

        for (usize j = 0; j < i; ++j) {
            if (!config.name.IsNone() && settings.supportedAgents[j].name == config.name) {
                return RejectSettings("repeats an earlier name", i);
            }
        }

        if (!NavAgentSettings::Validate(config.agent) ||
            !NavMeshGenerationSettings::Validate(config.generation)) {
            return RejectSettings("has out of range agent or generation values", i);
        }
    }

    return Result<void>::Success();
}

usize SelectNavAgent(Span<const NavAgentConfig> agents, Span<const bool> available,
                     const NavAgentProperties& properties, bool skipHeightCheck) noexcept {
    if (agents.Size() <= 1 || available.Size() != agents.Size()) {
        return 0;
    }

    if (!properties.preferredAgent.IsNone()) {
        for (usize i = 0; i < agents.Size(); ++i) {
            if (agents[i].name == properties.preferredAgent) {
                return available[i] ? i : 0;
            }
        }

        Log::Warning(navigation::LogNavigation,
                     "Navigation agent properties name an unknown supported agent; picking by "
                     "size");
    }

    if (!properties.IsKnownSize()) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation agent properties have an unknown radius or height; picking the "
                     "closest supported agent");
    }

    // UE는 −FLT_MAX에서 시작한다(첫 후보가 무엇이든 낫다).
    const float lowest = -NumericLimits<float>::Max();
    float bestRadius = lowest;
    float bestHeight = lowest;
    usize best = NumericLimits<usize>::Max();
    const float height = skipHeightCheck ? 0.0f : properties.height;
    for (usize i = 0; i < agents.Size(); ++i) {
        if (!available[i]) {
            continue;
        }

        const float excessRadius = agents[i].agent.radius - properties.radius;
        const float excessHeight = skipHeightCheck ? 0.0f : agents[i].agent.height - height;
        const bool radiusBetter = ExcessIsBetter(excessRadius, bestRadius);
        const bool heightBetter = ExcessIsBetter(excessHeight, bestHeight);
        const bool bestValid = bestRadius >= 0.0f && bestHeight >= 0.0f;
        const bool radiusEquals = excessRadius == bestRadius;
        const bool heightEquals = excessHeight == bestHeight;
        bool better = (radiusBetter || radiusEquals) && (heightBetter || heightEquals);
        if (!better && !bestValid) {
            better = radiusBetter || (radiusEquals && heightBetter);
        }

        if (better) {
            best = i;
            bestRadius = excessRadius;
            bestHeight = excessHeight;
        }
    }

    return best == NumericLimits<usize>::Max() ? 0 : best;
}

} // namespace rocks
