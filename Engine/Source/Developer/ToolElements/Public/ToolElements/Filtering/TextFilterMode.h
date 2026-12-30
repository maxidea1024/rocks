#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 필터 식 해석 방식이다(Docs/Design/UiToolkit 41.1절 — UE ETextFilterExpressionEvaluatorMode).
// Basic은 글자·논리 연산(AND·OR·NOT·괄호)만 있고 `= : < >`는 글자다. Complex는 키 비교와 수 낱말을
// 더한다.
enum class TextFilterMode : uint8 {
    Basic,
    Complex
};

} // namespace rocks::ui
