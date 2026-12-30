// 애니메이션 예산의 CVar 시험이다(Docs/Design/AnimationBudget 3.3절).
#include "AnimationBudgetScene.h"

namespace rocks::test {
namespace animation_budget_settings_tests_file {

using namespace animation_budget_fixture;

// 변수마다 자기 필드 하나만 바꾼다. 기본값은 구조체와 같다.
TEST(AnimationBudgetSettings_EveryVariableSetsItsField) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    AnimationBudgetParameters expected;
    CHECK(ReadAnimationBudgetParameters() == expected);
    const auto assign = [&](StringView name, StringView value) noexcept {
        CHECK(scene.settings.Assign(name, value));
    };
    assign("animation_budget.budget_ms", "2.5");
    expected.budgetMs = 2.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.min_quality", "0.25");
    expected.minQuality = 0.25f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.max_skip_rate", "7");
    expected.maxSkipRate = 7;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.work_unit_smoothing_speed", "2.5");
    expected.workUnitSmoothingSpeed = 2.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.full_rate_falloff", "0.5");
    expected.fullRateFalloff = 0.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.interpolation_falloff", "0.5");
    expected.interpolationFalloff = 0.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.interpolation_max_rate", "4");
    expected.interpolationMaxRate = 4;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.max_interpolated_components", "3");
    expected.maxInterpolatedComponents = 3;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.interpolation_cost", "0.5");
    expected.interpolationCost = 0.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.initial_work_unit_ms", "0.5");
    expected.initialWorkUnitMs = 0.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.max_off_screen_components", "9");
    expected.maxOffScreenComponents = 9;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.state_change_frames", "12");
    expected.stateChangeFrames = 12;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.reduced_work_pressure", "3.5");
    expected.reducedWorkPressure = 3.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.reduced_work_hysteresis", "0.5");
    expected.reducedWorkHysteresis = 0.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.pressure_smoothing_speed", "1.5");
    expected.pressureSmoothingSpeed = 1.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.reduced_work_min_frames", "5");
    expected.reducedWorkMinFrames = 5;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.reduced_work_max_frames", "30");
    expected.reducedWorkMaxFrames = 30;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.aggressive_pressure", "4.5");
    expected.aggressivePressure = 4.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.reduced_work_max_per_step", "6");
    expected.reducedWorkMaxPerStep = 6;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.emergency_pressure", "5.5");
    expected.emergencyPressure = 5.5f;
    CHECK(ReadAnimationBudgetParameters() == expected);
    assign("animation_budget.allow_emergency_reduction", "false");
    expected.allowEmergencyReduction = false;
    CHECK(ReadAnimationBudgetParameters() == expected);
}

// 값끼리 묶인 범위도 지킨다.
TEST(AnimationBudgetSettings_RelatedLimitsAreKept) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.settings.Assign("animation_budget.reduced_work_hysteresis", "40"));
    CHECK(ReadAnimationBudgetParameters().reducedWorkHysteresis == 0.75f);
    REQUIRE(scene.settings.Assign("animation_budget.reduced_work_min_frames", "50"));
    CHECK(ReadAnimationBudgetParameters().reducedWorkMaxFrames == 50);
}

TEST(AnimationBudgetSettings_SubsystemValues) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    CHECK(IsAnimationBudgetAllowed() && AnimationBudgetMaxDistance() == 30000.0 &&
          AnimationBudgetVisibilityMargin() == 500.0);
    REQUIRE(scene.settings.Assign("animation_budget.enabled", "false") &&
            scene.settings.Assign("animation_budget.max_distance", "1000") &&
            scene.settings.Assign("animation_budget.visibility_margin", "25"));
    CHECK(!IsAnimationBudgetAllowed() && AnimationBudgetMaxDistance() == 1000.0 &&
          AnimationBudgetVisibilityMargin() == 25.0);
}

} // namespace animation_budget_settings_tests_file
} // namespace rocks::test
