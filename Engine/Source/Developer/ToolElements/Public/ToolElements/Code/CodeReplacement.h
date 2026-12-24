#pragma once

#include <Core/Text/StringView.h>
#include <ToolElements/Code/CodeRange.h>

namespace rocks::ui {

// range를 text로 바꾸는 편집 하나다(CodeDocument::ReplaceMany). text는 호출 동안만 빌린다.
struct CodeReplacement {
    CodeRange range{};
    StringView text{};
};

} // namespace rocks::ui
