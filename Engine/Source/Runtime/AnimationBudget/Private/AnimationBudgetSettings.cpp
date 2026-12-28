#include "AnimationBudgetSettings.h"

#include <Base/NumericLimits.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace animation_budget_settings {

inline constexpr AnimationBudgetParameters Defaults;

inline constexpr bool DefaultEnabled = true;
inline constexpr double DefaultMaxDistance = 30000.0;
inline constexpr double DefaultVisibilityMargin = 500.0;
inline constexpr double NoDistanceLimit = NumericLimits<double>::Max();

// AnimationBudgetParameters::Clamped의 범위와 같다.
inline constexpr float NoLimit = NumericLimits<float>::Max();
inline constexpr int32 NoCountLimit = NumericLimits<int32>::Max();
inline constexpr float MaxPressure = 100.0f;
inline constexpr int32 MaxRate = 255;
inline constexpr int32 MaxStateChangeFrames = 128;

constinit CVar<bool> EnabledVar =
    cvar::Var("animation_budget.enabled", DefaultEnabled)
        .Help("Lets worlds budget their skeletal mesh poses; false evaluates every pose every "
              "frame (UE a.Budget.Enabled).");

constinit CVar<double> MaxDistanceVar =
    cvar::Var("animation_budget.max_distance", DefaultMaxDistance)
        .Help("Distance to a player at which the calculated significance reaches its minimum, in "
              "centimeters.")
        .Range(1.0, NoDistanceLimit);

constinit CVar<double> VisibilityMarginVar =
    cvar::Var("animation_budget.visibility_margin", DefaultVisibilityMargin)
        .Help("How far outside of the view a mesh still counts as on screen, in centimeters.")
        .Range(0.0, NoDistanceLimit);

constinit CVar<float> BudgetMsVar = cvar::Var("animation_budget.budget_ms", Defaults.budgetMs)
                                        .Help("Time that pose evaluation may take in a frame, in "
                                              "milliseconds (UE a.Budget.BudgetMs).")
                                        .Range(0.1f, NoLimit);

constinit CVar<float> MinQualityVar =
    cvar::Var("animation_budget.min_quality", Defaults.minQuality)
        .Help("Share of the meshes that is counted as affordable even when the budget is spent.")
        .Range(0.0f, 1.0f);

constinit CVar<int32> MaxSkipRateVar =
    cvar::Var("animation_budget.max_skip_rate", Defaults.maxSkipRate)
        .Help("Longest interval between two evaluations of a pose, in frames (UE "
              "a.Budget.MaxTickRate).")
        .Range(1, MaxRate);

constinit CVar<float> WorkUnitSmoothingSpeedVar =
    cvar::Var("animation_budget.work_unit_smoothing_speed", Defaults.workUnitSmoothingSpeed)
        .Help("How fast the average cost of a pose follows the measured cost.")
        .Range(0.1f, NoLimit);

constinit CVar<float> FullRateFalloffVar =
    cvar::Var("animation_budget.full_rate_falloff", Defaults.fullRateFalloff)
        .Help("How fast the number of meshes evaluated every frame drops when over budget.")
        .Range(0.1f, 0.9f);

constinit CVar<float> InterpolationFalloffVar =
    cvar::Var("animation_budget.interpolation_falloff", Defaults.interpolationFalloff)
        .Help("How fast the number of interpolated meshes drops when over budget.")
        .Range(0.1f, 0.9f);

constinit CVar<int32> InterpolationMaxRateVar =
    cvar::Var("animation_budget.interpolation_max_rate", Defaults.interpolationMaxRate)
        .Help("Longest interval of an interpolated mesh, in frames.")
        .Range(2, MaxRate);

constinit CVar<int32> MaxInterpolatedComponentsVar =
    cvar::Var("animation_budget.max_interpolated_components", Defaults.maxInterpolatedComponents)
        .Help("Interpolated places that are kept even when the budget is spent.")
        .Range(0, NoCountLimit);

constinit CVar<float> InterpolationCostVar =
    cvar::Var("animation_budget.interpolation_cost", Defaults.interpolationCost)
        .Help("Cost of an interpolated mesh as a share of a full evaluation.")
        .Range(0.1f, 0.9f);

constinit CVar<float> InitialWorkUnitMsVar =
    cvar::Var("animation_budget.initial_work_unit_ms", Defaults.initialWorkUnitMs)
        .Help("Assumed cost of a pose that was not measured yet, in milliseconds.")
        .Range(0.0001f, NoLimit);

constinit CVar<int32> MaxOffScreenComponentsVar =
    cvar::Var("animation_budget.max_off_screen_components", Defaults.maxOffScreenComponents)
        .Help("Meshes that are evaluated while off screen.")
        .Range(1, NoCountLimit);

constinit CVar<int32> StateChangeFramesVar =
    cvar::Var("animation_budget.state_change_frames", Defaults.stateChangeFrames)
        .Help("Frames that an interval is kept before it changes again, when far over budget.")
        .Range(1, MaxStateChangeFrames);

constinit CVar<float> ReducedWorkPressureVar =
    cvar::Var("animation_budget.reduced_work_pressure", Defaults.reducedWorkPressure)
        .Help("Pressure above which meshes are asked to reduce their work.")
        .Range(1.0f, MaxPressure);

constinit CVar<float> ReducedWorkHysteresisVar =
    cvar::Var("animation_budget.reduced_work_hysteresis", Defaults.reducedWorkHysteresis)
        .Help("How far the pressure must fall below the limit before work is restored. At most "
              "half of the limits it applies to.")
        .Range(0.0f, 0.5f * MaxPressure);

constinit CVar<float> PressureSmoothingSpeedVar =
    cvar::Var("animation_budget.pressure_smoothing_speed", Defaults.pressureSmoothingSpeed)
        .Help("How fast the smoothed pressure follows the pressure of the frame.")
        .Range(0.01f, NoLimit);

constinit CVar<int32> ReducedWorkMinFramesVar =
    cvar::Var("animation_budget.reduced_work_min_frames", Defaults.reducedWorkMinFrames)
        .Help("Fewest frames between two changes of reduced work.")
        .Range(1, MaxRate);

constinit CVar<int32> ReducedWorkMaxFramesVar =
    cvar::Var("animation_budget.reduced_work_max_frames", Defaults.reducedWorkMaxFrames)
        .Help("Most frames between two changes of reduced work.")
        .Range(1, MaxRate);

constinit CVar<float> AggressivePressureVar =
    cvar::Var("animation_budget.aggressive_pressure", Defaults.aggressivePressure)
        .Help("Pressure above which work is reduced faster.")
        .Range(1.0f, MaxPressure);

constinit CVar<int32> ReducedWorkMaxPerStepVar =
    cvar::Var("animation_budget.reduced_work_max_per_step", Defaults.reducedWorkMaxPerStep)
        .Help("Most meshes that change their work at once.")
        .Range(1, MaxRate);

constinit CVar<float> EmergencyPressureVar =
    cvar::Var("animation_budget.emergency_pressure", Defaults.emergencyPressure)
        .Help("Pressure at which meshes that do not allow reduced work are reduced too.")
        .Range(1.0f, MaxPressure);

constinit CVar<bool> AllowEmergencyReductionVar =
    cvar::Var("animation_budget.allow_emergency_reduction", Defaults.allowEmergencyReduction)
        .Help("Whether the emergency pressure has an effect.");

constinit CVar<bool> DebugDrawVar =
    cvar::Var("animation_budget.debug_draw", false)
        .Help("Shows what the animation budget gives to every skeletal mesh (UE "
              "a.Budget.Debug.Enabled).");

constinit CVar<int32> DebugForceRateVar =
    cvar::Var("animation_budget.debug_force_rate", 0)
        .Help("Interval that every budgeted mesh uses instead of its own, in frames; 0 is off (UE "
              "a.Budget.Debug.ForceRate).")
        .Range(0, MaxRate)
        .Cheat();

constinit CVar<bool> DebugForceInterpolationVar =
    cvar::Var("animation_budget.debug_force_interpolation", false)
        .Help("Interpolates between the evaluations of animation_budget.debug_force_rate (UE "
              "a.Budget.Debug.ForceInterpolation).")
        .Cheat();

constinit CVar<bool> DebugForceReducedWorkVar =
    cvar::Var("animation_budget.debug_force_reduced_work", false)
        .Help("Reduces the work of every mesh while animation_budget.debug_force_rate is on (UE "
              "a.Budget.Debug.ForceReducedWork).")
        .Cheat();

// 설정을 묶지 않은 스레드(도구와 시험)는 기본값을 쓴다.
bool CanRead() noexcept {
    return config::detail::CurrentBinding().snapshot != nullptr;
}

} // namespace animation_budget_settings

Result<void> RegisterAnimationBudgetSettings(config::ConfigContext& context) noexcept {
    namespace settings = animation_budget_settings;
    if (auto region = context.RegisterConsoleRegion("animation_budget");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(
        settings::EnabledVar, settings::MaxDistanceVar, settings::VisibilityMarginVar,
        settings::BudgetMsVar, settings::MinQualityVar, settings::MaxSkipRateVar,
        settings::WorkUnitSmoothingSpeedVar, settings::FullRateFalloffVar,
        settings::InterpolationFalloffVar, settings::InterpolationMaxRateVar,
        settings::MaxInterpolatedComponentsVar, settings::InterpolationCostVar,
        settings::InitialWorkUnitMsVar, settings::MaxOffScreenComponentsVar,
        settings::StateChangeFramesVar, settings::ReducedWorkPressureVar,
        settings::ReducedWorkHysteresisVar, settings::PressureSmoothingSpeedVar,
        settings::ReducedWorkMinFramesVar, settings::ReducedWorkMaxFramesVar,
        settings::AggressivePressureVar, settings::ReducedWorkMaxPerStepVar,
        settings::EmergencyPressureVar, settings::AllowEmergencyReductionVar,
        settings::DebugDrawVar, settings::DebugForceRateVar, settings::DebugForceInterpolationVar,
        settings::DebugForceReducedWorkVar);
}

bool IsAnimationBudgetAllowed() noexcept {
    return animation_budget_settings::CanRead() ? animation_budget_settings::EnabledVar.Get()
                                                : animation_budget_settings::DefaultEnabled;
}

AnimationBudgetParameters ReadAnimationBudgetParameters() noexcept {
    namespace settings = animation_budget_settings;
    AnimationBudgetParameters parameters;
    if (!settings::CanRead()) {
        return parameters;
    }

    parameters.budgetMs = settings::BudgetMsVar.Get();
    parameters.minQuality = settings::MinQualityVar.Get();
    parameters.maxSkipRate = settings::MaxSkipRateVar.Get();
    parameters.workUnitSmoothingSpeed = settings::WorkUnitSmoothingSpeedVar.Get();
    parameters.fullRateFalloff = settings::FullRateFalloffVar.Get();
    parameters.interpolationFalloff = settings::InterpolationFalloffVar.Get();
    parameters.interpolationMaxRate = settings::InterpolationMaxRateVar.Get();
    parameters.maxInterpolatedComponents = settings::MaxInterpolatedComponentsVar.Get();
    parameters.interpolationCost = settings::InterpolationCostVar.Get();
    parameters.initialWorkUnitMs = settings::InitialWorkUnitMsVar.Get();
    parameters.maxOffScreenComponents = settings::MaxOffScreenComponentsVar.Get();
    parameters.stateChangeFrames = settings::StateChangeFramesVar.Get();
    parameters.reducedWorkPressure = settings::ReducedWorkPressureVar.Get();
    parameters.reducedWorkHysteresis = settings::ReducedWorkHysteresisVar.Get();
    parameters.pressureSmoothingSpeed = settings::PressureSmoothingSpeedVar.Get();
    parameters.reducedWorkMinFrames = settings::ReducedWorkMinFramesVar.Get();
    parameters.reducedWorkMaxFrames = settings::ReducedWorkMaxFramesVar.Get();
    parameters.aggressivePressure = settings::AggressivePressureVar.Get();
    parameters.reducedWorkMaxPerStep = settings::ReducedWorkMaxPerStepVar.Get();
    parameters.emergencyPressure = settings::EmergencyPressureVar.Get();
    parameters.allowEmergencyReduction = settings::AllowEmergencyReductionVar.Get();
    // 값끼리 묶인 범위는 CVar 하나로 지킬 수 없다.
    return parameters.Clamped();
}

double AnimationBudgetMaxDistance() noexcept {
    return animation_budget_settings::CanRead() ? animation_budget_settings::MaxDistanceVar.Get()
                                                : animation_budget_settings::DefaultMaxDistance;
}

double AnimationBudgetVisibilityMargin() noexcept {
    return animation_budget_settings::CanRead()
               ? animation_budget_settings::VisibilityMarginVar.Get()
               : animation_budget_settings::DefaultVisibilityMargin;
}

bool DrawsAnimationBudget() noexcept {
    return animation_budget_settings::CanRead() && animation_budget_settings::DebugDrawVar.Get();
}

AnimationBudgetForce ReadAnimationBudgetForce() noexcept {
    namespace settings = animation_budget_settings;
    AnimationBudgetForce force;
    if (settings::CanRead()) {
        force.rate = settings::DebugForceRateVar.Get();
        force.interpolates = settings::DebugForceInterpolationVar.Get();
        force.reducesWork = settings::DebugForceReducedWorkVar.Get();
    }

    return force;
}

} // namespace rocks
