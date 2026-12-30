#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <UiWidget/Text/RichTextStyle.h>

namespace rocks::ui {

// 스타일 목록을 검사하며 out 끝에 복사한다(위젯 스타일과 시트가 같은 규칙을 쓴다). 오류는
// RichTextStyleSheetData::TryCreate와 같고, 실패하면 out은 쓰지 않는다(그때까지 더한 것이 남는다).
Result<void> CopyRichTextStyles(Span<const RichTextStyle> styles, Allocator& allocator,
                                Array<RichTextStyle>& out) noexcept;

} // namespace rocks::ui
