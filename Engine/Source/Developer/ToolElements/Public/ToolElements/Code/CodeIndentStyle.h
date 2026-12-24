#pragma once

#include <Base/Types.h>

namespace rocks::ui {

inline constexpr uint32 CodeDefaultTabWidth = 4;
inline constexpr uint32 CodeMaxTabWidth = 16;

// 들여쓰기 방법이다(Docs/Design/UiToolkit 53.13.5절).
struct CodeIndentStyle {
    // 한 단계의 칸 수이고, 문서에 든 탭 문자의 폭이다. 1–CodeMaxTabWidth다.
    uint32 width = CodeDefaultTabWidth;
    // 참이면 들여쓰기에 탭 문자를 넣는다. 거짓이면 공백이다.
    bool useTabs = false;

    constexpr bool operator==(const CodeIndentStyle&) const noexcept = default;
};

} // namespace rocks::ui
