#pragma once

namespace rocks::ui {

// 찾는 방식이다(Docs/Design/UiToolkit 53.13.6절).
struct CodeSearchOptions {
    // 끄면 ASCII 대소문자를 같게 본다.
    bool matchCase = false;
    // 이름의 일부는 찾지 않는다.
    bool wholeWord = false;

    constexpr bool operator==(const CodeSearchOptions&) const noexcept = default;
};

} // namespace rocks::ui
