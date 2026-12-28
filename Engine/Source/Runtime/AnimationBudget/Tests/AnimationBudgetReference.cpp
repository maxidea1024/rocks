#include "AnimationBudgetReference.h"

#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>

namespace rocks::animation_budget_test {

void ReferenceRates(Span<const ReferenceComponent> components,
                    const AnimationBudgetParameters& parameters, float deltaSeconds,
                    float externalMs, float& averageMs, Array<ReferenceRate>& rates) noexcept {
    rates.Clear();
    const int32 total = static_cast<int32>(components.Size());
    if (total == 0) {
        return;
    }

    float totalMs = 0.0f;
    int32 notSkip = 0;
    int32 notThrottle = 0;
    for (const ReferenceComponent& component : components) {
        totalMs += component.costMs;
        if (component.neverSkip) {
            notSkip++;
        } else if (component.prefersInterpolation) {
            notThrottle++;
        }
    }

    const float averageTick = totalMs / static_cast<float>(total);
    averageMs =
        math::FInterpTo(averageMs, averageTick, deltaSeconds, parameters.workUnitSmoothingSpeed);

    const float available = parameters.budgetMs - externalMs;
    const float workUnitBudget =
        math::Max(available / averageMs, static_cast<float>(total) * parameters.minQuality);
    const float excess = math::Max(0.0f, static_cast<float>(total) - workUnitBudget);
    const float inFull = math::Clamp(workUnitBudget - (excess * parameters.fullRateFalloff),
                                     static_cast<float>(notSkip), static_cast<float>(total));
    const int32 fullEnd = static_cast<int32>(inFull);

    float fullTime = 0.0f;
    for (int32 index = 0; index < fullEnd; ++index) {
        fullTime += components[static_cast<size_t>(index)].costMs;
    }

    const float fullUnits = math::Min(fullTime / averageMs, inFull);
    float remainingBudget = math::Max(0.0f, workUnitBudget - fullUnits);
    float remaining = math::Max(0.0f, static_cast<float>(total) - fullUnits);

    const float interpolate = math::Min(
        math::Max(remainingBudget - (excess * parameters.interpolationFalloff),
                  static_cast<float>(math::Min(parameters.maxInterpolatedComponents, notThrottle))),
        remaining);
    const int32 interpolationEnd =
        math::Min(static_cast<int32>(interpolate) + static_cast<int32>(inFull), total);
    const float maxInterpolationRate = static_cast<float>(parameters.interpolationMaxRate);

    remainingBudget =
        math::Max(0.0f, remainingBudget - (interpolate * parameters.interpolationCost));
    remaining = math::Max(0.0f, remaining - (interpolate * parameters.interpolationCost));

    const float rateDenominator = remainingBudget > 1.0f ? remainingBudget : 1.0f;
    const float maxThrottleRate =
        math::Min(math::Ceil(math::Max(1.0f, remaining / rateDenominator) * 2.0f),
                  static_cast<float>(parameters.maxSkipRate));
    const float throttleDenominator = remaining > 0.0f ? remaining : 1.0f;

    for (int32 index = 0; index < total; ++index) {
        ReferenceRate result;
        if (index < fullEnd) {
            result.rate = 1;
        } else if (index < interpolationEnd) {
            const float alpha =
                (static_cast<float>(index) - static_cast<float>(fullEnd)) / interpolate;
            result.rate = math::FloorToInt32(math::Lerp(2.0f, maxInterpolationRate, alpha) + 0.5f);
            result.interpolates = true;
        } else {
            const float alpha = (static_cast<float>(index) - static_cast<float>(interpolationEnd)) /
                                throttleDenominator;
            result.rate = math::FloorToInt32(math::Lerp(2.0f, maxThrottleRate, alpha) + 0.5f);
            result.rate = math::Min(result.rate, static_cast<int32>(maxThrottleRate));
        }

        result.rate = math::Min(result.rate, parameters.maxSkipRate);
        if (!rates.TryPushBack(result)) {
            return;
        }
    }
}

} // namespace rocks::animation_budget_test
