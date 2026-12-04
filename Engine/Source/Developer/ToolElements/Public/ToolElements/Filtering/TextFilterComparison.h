#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 필터 식의 키 비교 연산이다(Docs/Design/UiToolkit 41.1절 — UE ETextFilterComparisonOperation).
// `키=값`·`키==값`·`키:값`은 Equal, `키!=값`·`키!:값`은 NotEqual, `<`, `<=`·`<:`, `>`, `>=`·`>:`는
// 크기 비교다(양쪽이 수일 때만 참일 수 있다 — TextFilterCompareValue).
enum class TextFilterComparison : uint8 {
    Equal,
    NotEqual,
    Less,
    LessOrEqual,
    Greater,
    GreaterOrEqual
};

} // namespace rocks::ui
