// 내비게이션 설정 검사와 agent 고르기(Docs/Design/Navigation 4.6절 NV2e).
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavAreaTable.h>

#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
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

bool IsEnabledAgent(uint32 enabledAgents, usize agent) noexcept {
    return agent < NavMaxSupportedAgents && ((enabledAgents >> agent) & 1u) != 0;
}

} // namespace

Result<void> NavigationSettings::Validate(const NavigationSettings& settings) noexcept {
    if (!math::IsFinite(settings.dirtyAreaWarningSizeThreshold) ||
        settings.dirtyAreaWarningSizeThreshold < 0.0) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation settings rejected: dirtyAreaWarningSizeThreshold must be finite "
                     "and not negative (0 turns the warning off)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (settings.maxSimultaneousTileJobs < 1) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation settings rejected: maxSimultaneousTileJobs must be at least 1");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (settings.maxStreamedTilesPerTick < 0) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation settings rejected: maxStreamedTilesPerTick must not be negative "
                     "(0 attaches a whole cell at once)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!math::IsFinite(settings.editorTileCollectMilliseconds) ||
        settings.editorTileCollectMilliseconds < 0.0) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation settings rejected: editorTileCollectMilliseconds must be finite "
                     "and not negative (0 sends one tile per frame)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!math::IsFinite(settings.activeTilesUpdateInterval) ||
        settings.activeTilesUpdateInterval < 0.0) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation settings rejected: activeTilesUpdateInterval must be finite and "
                     "not negative (0 updates every tick)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = settings.supportedAgents.Size();
    if (count > NavMaxSupportedAgents) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation settings rejected: {Count} supported agents exceed the limit of "
                     "{Limit}",
                     count, NavMaxSupportedAgents);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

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

    if (Result<void> crowd = NavCrowdSettings::Validate(settings.crowd); !crowd) {
        return crowd;
    }

    return NavAreaTable::ValidateProject(settings.areas.View());
}

NavAgentSelection SelectNavAgent(Span<const NavAgentConfig> agents,
                                 const NavAgentProperties& properties, bool skipHeightCheck,
                                 uint32 enabledAgents, usize defaultAgent) noexcept {
    NavAgentSelection selection;
    usize candidates = 0;
    for (usize i = 0; i < agents.Size(); ++i) {
        if (IsEnabledAgent(enabledAgents, i)) {
            selection.index = candidates == 0 ? i : selection.index;
            ++candidates;
        }
    }

    selection.none = candidates == 0;
    if (candidates <= 1) {
        return selection;
    }

    if (!properties.preferredAgent.IsNone()) {
        for (usize i = 0; i < agents.Size(); ++i) {
            if (IsEnabledAgent(enabledAgents, i) && agents[i].name == properties.preferredAgent) {
                selection.index = i;
                return selection;
            }
        }

        selection.unknownName = true;
    }

    const bool usesDefault = !properties.IsKnownSize() && properties.preferredAgent.IsNone() &&
                             defaultAgent < agents.Size() &&
                             IsEnabledAgent(enabledAgents, defaultAgent);
    if (usesDefault) {
        selection.index = defaultAgent;
        return selection;
    }

    selection.unknownSize = !properties.IsKnownSize();

    // UE는 −FLT_MAX에서 시작한다(첫 후보가 무엇이든 낫다).
    const float lowest = -NumericLimits<float>::Max();
    float bestRadius = lowest;
    float bestHeight = lowest;
    usize best = NumericLimits<usize>::Max();
    const float height = skipHeightCheck ? 0.0f : properties.height;
    for (usize i = 0; i < agents.Size(); ++i) {
        if (!IsEnabledAgent(enabledAgents, i)) {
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

    // 비유한 크기처럼 어느 것도 낫지 않으면 켜진 첫 agent다.
    selection.index = best == NumericLimits<usize>::Max() ? selection.index : best;
    return selection;
}

} // namespace rocks
