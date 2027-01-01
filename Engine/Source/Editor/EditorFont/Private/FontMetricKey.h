#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// metric 표시의 색이 무엇인지 알리는 한 줄이다(Docs/Design/Font 17.8절 — UE 글꼴 편집기의 key).
// 글자색은 부모의 전경색이다. 누름을 받지 않는다. 오류: 할당 실패, 셰이핑의 오류.
//
// 사용 예:
//   auto key = MakeFontMetricKey(allocator, shaper);
//   if (key) { key.Value()->SetVisibility(ui::Visibility::Collapsed); }
Result<SharedPtr<ui::Element>> MakeFontMetricKey(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper) noexcept;

} // namespace rocks::editor
