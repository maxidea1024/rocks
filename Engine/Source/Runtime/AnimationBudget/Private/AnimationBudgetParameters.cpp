#include <AnimationBudget/AnimationBudgetParameters.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

constexpr float UnlimitedBudgetValue = NumericLimits<float>::Max();
// 압박과 견주는 설정의 상한이다. 압박은 이 값의 몇 배에서 잘리므로, 더 크면 내려오는 데 오래
// 걸린다.
constexpr float MaxBudgetPressure = 100.0f;

// 여유가 기준의 이만큼을 넘으면 되돌릴 압박이 너무 낮아 다시 돌아오지 못한다.
constexpr float MaxHysteresisShare = 0.5f;

constexpr int32 MaxBudgetRate = 255;
constexpr int32 MaxBudgetStateChangeFrames = 128;

float ClampBudgetValue(float value, float fallback, float minimum, float maximum) noexcept {
    return math::IsFinite(value) ? math::Clamp(value, minimum, maximum) : fallback;
}

} // namespace

AnimationBudgetParameters AnimationBudgetParameters::Clamped() const noexcept {
    const AnimationBudgetParameters defaults;
    AnimationBudgetParameters result = *this;
    result.budgetMs = ClampBudgetValue(budgetMs, defaults.budgetMs, 0.1f, UnlimitedBudgetValue);
    result.minQuality = ClampBudgetValue(minQuality, defaults.minQuality, 0.0f, 1.0f);
    result.maxSkipRate = math::Clamp(maxSkipRate, 1, MaxBudgetRate);
    result.workUnitSmoothingSpeed = ClampBudgetValue(
        workUnitSmoothingSpeed, defaults.workUnitSmoothingSpeed, 0.1f, UnlimitedBudgetValue);
    result.fullRateFalloff =
        ClampBudgetValue(fullRateFalloff, defaults.fullRateFalloff, 0.1f, 0.9f);
    result.interpolationFalloff =
        ClampBudgetValue(interpolationFalloff, defaults.interpolationFalloff, 0.1f, 0.9f);
    result.interpolationMaxRate = math::Clamp(interpolationMaxRate, 2, MaxBudgetRate);
    result.maxInterpolatedComponents = math::Max(maxInterpolatedComponents, 0);
    result.interpolationCost =
        ClampBudgetValue(interpolationCost, defaults.interpolationCost, 0.1f, 0.9f);
    // 비용은 나누는 값이라 0이 될 수 없다.
    result.initialWorkUnitMs = ClampBudgetValue(initialWorkUnitMs, defaults.initialWorkUnitMs,
                                                0.0001f, UnlimitedBudgetValue);
    result.maxOffScreenComponents = math::Max(maxOffScreenComponents, 1);
    result.stateChangeFrames = math::Clamp(stateChangeFrames, 1, MaxBudgetStateChangeFrames);
    result.reducedWorkPressure = ClampBudgetValue(reducedWorkPressure, defaults.reducedWorkPressure,
                                                  1.0f, MaxBudgetPressure);
    result.aggressivePressure =
        ClampBudgetValue(aggressivePressure, defaults.aggressivePressure, 1.0f, MaxBudgetPressure);
    result.emergencyPressure =
        ClampBudgetValue(emergencyPressure, defaults.emergencyPressure, 1.0f, MaxBudgetPressure);
    result.reducedWorkHysteresis = ClampBudgetValue(
        reducedWorkHysteresis, defaults.reducedWorkHysteresis, 0.0f,
        MaxHysteresisShare * math::Min(result.reducedWorkPressure, result.emergencyPressure));
    result.pressureSmoothingSpeed = ClampBudgetValue(
        pressureSmoothingSpeed, defaults.pressureSmoothingSpeed, 0.01f, UnlimitedBudgetValue);
    result.reducedWorkMinFrames = math::Clamp(reducedWorkMinFrames, 1, MaxBudgetRate);
    result.reducedWorkMaxFrames =
        math::Clamp(reducedWorkMaxFrames, result.reducedWorkMinFrames, MaxBudgetRate);
    result.reducedWorkMaxPerStep = math::Clamp(reducedWorkMaxPerStep, 1, MaxBudgetRate);
    return result;
}

} // namespace rocks
