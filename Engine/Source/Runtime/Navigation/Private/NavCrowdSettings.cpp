// crowd 설정 검사(Docs/Design/Navigation 7.4절 ND41·7.6절 NV7b1).
#include <Navigation/NavCrowdSettings.h>

#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Fatal.h>
#include <string.h>

namespace rocks {

namespace {

Result<void> RejectCrowd(const char* reason) noexcept {
    Log::Warning(navigation::LogNavigation, "Navigation settings rejected: crowd {Reason}",
                 StringView(reason, strlen(reason)));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool IsFinitePositive(float value) noexcept {
    return math::IsFinite(value) && value > 0.0f;
}

bool IsFiniteNonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool IsValidPattern(const NavCrowdSamplingPattern& pattern) noexcept {
    const usize count = pattern.angles.Size();
    if (count == 0 || count > NavCrowdMaxPatternSamples || pattern.radii.Size() != count) {
        return false;
    }

    for (usize i = 0; i < count; ++i) {
        const float radius = pattern.radii[i];
        if (!math::IsFinite(pattern.angles[i]) || !math::IsFinite(radius) || radius < 0.0f ||
            radius > 1.0f) {
            return false;
        }
    }

    return true;
}

} // namespace

bool NavCrowdSettings::IsValidAvoidanceConfig(const NavCrowdAvoidanceConfig& config,
                                              usize patternCount) noexcept {
    const float values[] = {config.velocityBias, config.desiredVelocityWeight,
                            config.currentVelocityWeight, config.sideBiasWeight,
                            config.impactTimeWeight};
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    // Detour가 부딪힘 시간 범위로 나눈다.
    if (!IsFinitePositive(config.impactTimeRange)) {
        return false;
    }

    // UE 편집 범위(ClampMin·ClampMax)를 검사로 옮긴다.
    if (!math::IsFinite(config.sideBiasThreshold) ||
        config.sideBiasThreshold < NavCrowdMinSideBiasThreshold ||
        config.sideBiasThreshold > NavCrowdMaxSideBiasThreshold ||
        !IsFiniteNonNegative(config.rightSideBias)) {
        return false;
    }

    // Detour는 범위 밖 방향·고리 수를 조용히 자르고, 깊이 0이면 표본이 없다.
    if (config.adaptiveDivisions < 1 || config.adaptiveDivisions > NavCrowdMaxAdaptiveDivisions ||
        config.adaptiveRings < 1 || config.adaptiveRings > NavCrowdMaxAdaptiveRings ||
        config.adaptiveDepth < 1) {
        return false;
    }

    return config.customPatternIndex == NavCrowdAdaptiveSampling ||
           config.customPatternIndex < patternCount;
}

Result<void> NavCrowdSettings::Validate(const NavCrowdSettings& settings) noexcept {
    if (settings.maxAgents < 1 || settings.maxAgents > NavCrowdMaxAgents) {
        return RejectCrowd("maxAgents must be from 1 to 16383");
    }

    if (!IsFinitePositive(settings.maxAgentRadius)) {
        return RejectCrowd("maxAgentRadius must be finite and positive");
    }

    // 0은 매 Tick이다(UE와 같다).
    if (!IsFiniteNonNegative(settings.navmeshCheckInterval) ||
        !IsFiniteNonNegative(settings.pathOptimizationInterval)) {
        return RejectCrowd("navmeshCheckInterval and pathOptimizationInterval must be finite and "
                           "not negative");
    }

    if (settings.maxAvoidedAgents < 0 || settings.maxAvoidedWalls < 0) {
        return RejectCrowd("maxAvoidedAgents and maxAvoidedWalls must not be negative");
    }

    if (!math::IsFinite(settings.separationDirClamp)) {
        return RejectCrowd("separationDirClamp must be finite");
    }

    if (!IsFiniteNonNegative(settings.pathOffsetRadiusMultiplier)) {
        return RejectCrowd("pathOffsetRadiusMultiplier must be finite and not negative");
    }

    const usize patternCount = settings.samplingPatterns.Size();
    if (patternCount > NavCrowdMaxSamplingPatterns) {
        return RejectCrowd("has more than 255 sampling patterns");
    }

    for (const NavCrowdSamplingPattern& pattern : settings.samplingPatterns) {
        if (!IsValidPattern(pattern)) {
            return RejectCrowd("sampling pattern needs 1 to 16 samples with matching angles and "
                               "radii, finite angles and radii from 0 to 1");
        }
    }

    if (settings.avoidanceConfigs.Size() > NavCrowdMaxAvoidanceConfigs) {
        return RejectCrowd("has more than 8 avoidance configs");
    }

    for (const NavCrowdAvoidanceConfig& config : settings.avoidanceConfigs) {
        if (!IsValidAvoidanceConfig(config, patternCount)) {
            return RejectCrowd("avoidance config needs finite weights, a positive impactTimeRange, "
                               "sideBiasThreshold from 0.001 to 1, a non-negative rightSideBias, "
                               "adaptiveDivisions 1-32, adaptiveRings 1-4, adaptiveDepth of at "
                               "least 1 and an existing customPatternIndex (or 255)");
        }
    }

    return Result<void>::Success();
}

NavCrowdAvoidanceConfig NavCrowdSettings::AvoidanceConfigAt(uint32 index) const noexcept {
    if (index >= NavCrowdMaxAvoidanceConfigs) {
        platform::Fatal("NavCrowdSettings::AvoidanceConfigAt index out of range");
    }

    return index < avoidanceConfigs.Size() ? avoidanceConfigs[index]
                                           : NavCrowdDefaultAvoidanceConfig(index);
}

} // namespace rocks
