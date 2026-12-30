#pragma once

#include "AnimationBudgetForce.h"

#include <AnimationBudget/AnimationBudgetParameters.h>
#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 CVar를 등록한다(Docs/Design/AnimationBudget 3.3절의 표). 모듈의 RegisterSettings가 설정
// 파일을 읽기 전에 부른다. 오류: 등록 오류 그대로.
ROCKS_ANIMATIONBUDGET_API Result<void>
RegisterAnimationBudgetSettings(config::ConfigContext& context) noexcept;

// 예산을 쓸 수 있는지다(animation_budget.enabled).
ROCKS_ANIMATIONBUDGET_API bool IsAnimationBudgetAllowed() noexcept;

// CVar로 정한 배분 설정이다. Clamped를 거친 값이다.
ROCKS_ANIMATIONBUDGET_API AnimationBudgetParameters ReadAnimationBudgetParameters() noexcept;

// 거리로 정하는 중요도가 가장 작아지는 거리다(cm, animation_budget.max_distance).
ROCKS_ANIMATIONBUDGET_API double AnimationBudgetMaxDistance() noexcept;

// 화면에 있는지 볼 때 상자를 키우는 거리다(cm, animation_budget.visibility_margin).
ROCKS_ANIMATIONBUDGET_API double AnimationBudgetVisibilityMargin() noexcept;

// 배분의 결과를 화면에 적는지다(animation_budget.debug_draw).
ROCKS_ANIMATIONBUDGET_API bool DrawsAnimationBudget() noexcept;

// 억지로 정한 간격이다(animation_budget.debug_force_rate, debug_force_interpolation,
// debug_force_reduced_work).
ROCKS_ANIMATIONBUDGET_API AnimationBudgetForce ReadAnimationBudgetForce() noexcept;

} // namespace rocks
