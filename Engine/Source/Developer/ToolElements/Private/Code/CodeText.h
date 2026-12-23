#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <ToolElements/Code/LineEnding.h>

namespace rocks::ui {

// text의 CRLF·CR을 LF로 바꿔 out에 더한다.
Result<void> AppendWithLf(StringView text, String& out) noexcept;

// text를 줄로 나눠 out에 더한다(적어도 한 줄). LF·CRLF·CR을 모두 줄 끝으로 읽는다. ending이 있으면
// 처음 만난 줄 끝을 쓴다(줄바꿈이 없으면 그대로 둔다).
Result<void> AppendLines(Allocator& allocator, StringView text, Array<String>& out,
                         LineEnding* ending) noexcept;

StringView LineEndingText(LineEnding ending) noexcept;

} // namespace rocks::ui
