#pragma once

#include <Font/FontIssue.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 검사 결과의 화면 문구다(Docs/Design/Font 17.10절). DescribeFontIssue는 로그용이다. 반환값은
// 문자열 상수다.
//
// 사용 예:
//   (void)ui::SetTextToolTip(mark, allocator, shaper, Text(FontIssueText(issue.kind)));
TextLiteral FontIssueText(FontIssue::Kind kind) noexcept;

} // namespace rocks::editor
