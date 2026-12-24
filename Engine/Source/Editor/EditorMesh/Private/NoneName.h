#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// text가 빈 이름(None)이 되는 글인지다(대소문자 무시). 이름 칸의 검사가 쓴다.
inline bool IsNoneName(StringView text) noexcept {
    return EqualsIgnoringAsciiCase(text, "None");
}

} // namespace rocks::editor
