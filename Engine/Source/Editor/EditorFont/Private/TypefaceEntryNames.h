#pragma once

#include "CompositeFontView.h"

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

class NamePool;

} // namespace rocks

namespace rocks::editor {

// typeface entry의 이름을 쓸 수 없는 까닭이다.
enum class TypefaceNameProblem : uint8 {
    None,
    // 비었거나 "None"이다. 둘은 저장하면 같은 이름이다.
    Empty,
    // 같은 typeface의 다른 entry가 쓴다. 대소문자는 가리지 않는다.
    Repeated,
};

// text를 family의 entry 번째 이름으로 쓸 수 있는지 본다(Docs/Design/Font 17.5절 — UE
// STypefaceEntryEditor::OnTypefaceEntryNameChanged). 자기 이름은 쓸 수 있다. 오류: 이름 표의 할당
// 실패.
//
// 사용 예:
//   auto problem = CheckTypefaceEntryName(names, family, index, text);
//   if (problem && problem.Value() != TypefaceNameProblem::None) {
//       error = Text(TypefaceNameProblemText(problem.Value()));
//   }
Result<TypefaceNameProblem> CheckTypefaceEntryName(NamePool& names, const FontFamilyView& family,
                                                   usize entry, StringView text) noexcept;

// 까닭의 화면 문구다. None이면 빈 문구다.
Text TypefaceNameProblemText(TypefaceNameProblem problem) noexcept;

} // namespace rocks::editor
