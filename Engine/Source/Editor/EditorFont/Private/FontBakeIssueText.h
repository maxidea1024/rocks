#pragma once

#include <FontTools/PrebakedFontOptionIssue.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 굽기 설정이 잘못된 까닭의 화면 문구다(Docs/Design/Font 17.6절). 옵션은 속성 격자의 이름으로
// 부른다. 잘못이 없으면 빈 문구다.
//
// 사용 예:
//   notes.Add(FontBakeIssueText(CheckPrebakedFontOptions(options)), true);
Text FontBakeIssueText(const PrebakedFontOptionIssue& issue) noexcept;

} // namespace rocks::editor
