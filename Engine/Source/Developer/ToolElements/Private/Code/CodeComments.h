#pragma once

#include "CodeEditPlan.h"

#include <Core/Result.h>

namespace rocks::ui {

class CodeDocument;

// 고른 줄(없으면 caret 줄)의 한 줄 주석을 켜고 끈다(Docs/Design/UiToolkit 53.13.5절 — UE
// SPCGCodeEditorTextBox::OnToggleComment). marker는 주석을 여는 글자다. 빈 줄은 건너뛰고, 하나라도
// 주석이 아니면 모두 켠다. 선택 없이 켜면 caret은 다음 줄로 간다. 오류는 할당 실패뿐이다.
Result<void> PlanCommentToggle(const CodeDocument& document, const CodeSelection& selection,
                               StringView marker, uint32 tabWidth, CodeEditPlan& plan) noexcept;

} // namespace rocks::ui
