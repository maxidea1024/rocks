#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 꾸밈이 없는 글을 RichText 마크업에 넣는다. 마크업으로 읽히는 글자를 바꿔 쓴다(& < > " → &amp;
// &lt; &gt; &quot;). 사용자나 바깥 프로그램이 준 글은 늘 이것으로 넣는다. 실패는 할당 오류다.
//
// 사용 예:
//   StringBuilder<> markup(allocator);
//   (void)AppendRichTextEscaped(markup, name);
//   (void)label.SetText(Text::FromValue(markup.View()));
ROCKS_UIFRAMEWORK_API Result<void> AppendRichTextEscaped(StringBuilderBase& out,
                                                         StringView text) noexcept;

} // namespace rocks::ui
