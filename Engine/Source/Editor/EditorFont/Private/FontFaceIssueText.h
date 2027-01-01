#pragma once

#include <Font/FontFaceIssue.h>
#include <Localization/Loc.h>

namespace rocks::editor {

// 잘못된 FontFace를 화면에 알리는 글이다(Docs/Design/Font 17.10절). 로그의 영어 문장은
// DescribeFontFaceIssue다.
TextLiteral FontFaceIssueText(FontFaceIssue issue) noexcept;

} // namespace rocks::editor
