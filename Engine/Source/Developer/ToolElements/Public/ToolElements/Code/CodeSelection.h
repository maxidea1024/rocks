#pragma once

#include <ToolElements/Code/CodeRange.h>

namespace rocks::ui {

// 선택이다(Docs/Design/UiToolkit 53.13.3절). anchor는 고르기 시작한 자리, caret은 지금 자리다. 둘이
// 같으면 고른 글이 없다.
struct CodeSelection {
    CodePosition anchor{};
    CodePosition caret{};

    static constexpr CodeSelection At(CodePosition position) noexcept {
        return {position, position};
    }

    constexpr bool operator==(const CodeSelection&) const noexcept = default;

    constexpr bool IsEmpty() const noexcept {
        return anchor == caret;
    }

    // 앞뒤를 맞춘 구간이다.
    constexpr CodeRange Range() const noexcept {
        return caret < anchor ? CodeRange{caret, anchor} : CodeRange{anchor, caret};
    }
};

} // namespace rocks::ui
