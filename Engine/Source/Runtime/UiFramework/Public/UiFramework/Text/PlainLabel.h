#pragma once

#include <Core/Result.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 지역화 없는 평문 글자를 레이블에 셰이핑한다(Docs/Design/UiToolkit 31장 부품 공용 — 불변 Text로
// 감싸 셰이퍼에 넘긴다). 같은 글자면 다시 셰이핑하지 않는다(빈 글자는 늘 셰이핑 — 지운다).
// 할당·셰이핑 실패는 그 오류이고 레이블은 앞 글자를 둔다. UiFramework와 ToolElements 부품이
// 함께 쓴다(Docs/Design/RocksStrata 5.4절).
//
// 사용 예:
//   auto label = MakePlainLabel(allocator, *shaper, "Browse", fontSize);
//   if (label) { (void)ShapePlainLabel(allocator, *shaper, *label.Value(), "Open", fontSize); }
ROCKS_UIFRAMEWORK_API Result<void> ShapePlainLabel(Allocator& allocator, TextShaper& shaper,
                                                   TextLabel& label, StringView text,
                                                   float fontSize) noexcept;
// 새 레이블을 만들어 셰이핑한다.
ROCKS_UIFRAMEWORK_API Result<SharedPtr<TextLabel>>
MakePlainLabel(Allocator& allocator, TextShaper& shaper, StringView text, float fontSize) noexcept;

} // namespace rocks::ui
