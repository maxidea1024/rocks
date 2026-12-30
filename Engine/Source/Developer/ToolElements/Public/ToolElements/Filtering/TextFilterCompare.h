#pragma once

#include <Core/Text/StringView.h>
#include <ToolElements/Filtering/TextFilterComparison.h>
#include <ToolElements/Filtering/TextFilterTextMode.h>

namespace rocks::ui {

// 필터 식 비교 도우미다(Docs/Design/UiToolkit 41.1절 — UE TextFilterUtils). 대소문자는 ASCII만
// 접는다(Core StringView 비교와 같다).
//
// 사용 예:
//   TextFilterCompareText("SM_Rock", "rock", TextFilterTextMode::Partial)        // 참
//   TextFilterCompareValue("2048", "1024", TextFilterComparison::Greater, mode)  // 참(수 비교)

// field가 value와 mode로 맞는가다(Exact 같음, Partial 포함, StartsWith·EndsWith 앞뒤).
ROCKS_TOOLELEMENTS_API bool TextFilterCompareText(StringView field, StringView value,
                                                  TextFilterTextMode mode) noexcept;
// 양쪽이 수(부호·숫자·소수점 하나)면 수로 비교하고, 아니면 Equal·NotEqual만 글자 비교(mode)이며
// 크기 비교는 거짓이다(UE TextFilterUtils::TestComplexExpression).
ROCKS_TOOLELEMENTS_API bool TextFilterCompareValue(StringView field, StringView value,
                                                   TextFilterComparison comparison,
                                                   TextFilterTextMode mode) noexcept;

} // namespace rocks::ui
