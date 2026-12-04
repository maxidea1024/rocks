#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 필터 식 글자의 비교 방식이다(Docs/Design/UiToolkit 41.1절 — UE ETextFilterTextComparisonMode).
// 기본은 Partial(포함)이고, 낱말 앞 `+`는 Exact, 앞 `...`은 EndsWith, 뒤 `...`은 StartsWith다.
enum class TextFilterTextMode : uint8 {
    Exact,
    Partial,
    StartsWith,
    EndsWith
};

} // namespace rocks::ui
