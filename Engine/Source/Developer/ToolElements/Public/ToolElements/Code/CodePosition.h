#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 문서 안 자리다(Docs/Design/UiToolkit 53.13.3절). 줄은 0부터, column은 그 줄 안의 UTF-8 byte다.
// 화면의 줄 번호는 line + 1이다.
struct CodePosition {
    usize line = 0;
    usize column = 0;

    constexpr bool operator==(const CodePosition&) const noexcept = default;

    constexpr bool operator<(const CodePosition& other) const noexcept {
        return line != other.line ? line < other.line : column < other.column;
    }

    constexpr bool operator<=(const CodePosition& other) const noexcept {
        return !(other < *this);
    }
};

} // namespace rocks::ui
